/*
 * test_procev_parse.c - the Kernel-Process event parser (src/core/procev_parse.h) on real
 * payloads from the owner's PC, masked at the same length (tests/fixtures/procev_fixtures.h),
 * and on hand-made ones for what the PC did not produce.
 *
 * Each payload is copied into a heap block of exactly its length before parsing, so under the
 * asan preset any read past the end is caught (a read past the end of a static array that
 * happens to stay inside the program's data would not be).
 */
#include <stdlib.h>
#include <string.h>

#include "core/procev_parse.h"
#include "fixtures/procev_fixtures.h"
#include "support/check.h"

/* Parse `len` bytes of `src` from an exact-size heap copy. */
static procev_result parse_copy(uint8_t source, uint16_t id, uint8_t version, uint8_t opcode, const uint8_t *src,
                                size_t len, procev_event *out)
{
    uint8_t *copy = len > 0 ? malloc(len) : NULL;
    procev_raw raw;
    procev_result r;
    if (len > 0 && copy == NULL) {
        CHECK(false);
        return PROCEV_MALFORMED;
    }
    if (len > 0) memcpy(copy, src, len);
    raw.source = source;
    raw.id = id;
    raw.version = version;
    raw.opcode = opcode;
    raw.data = copy;
    raw.len = len;
    r = procev_parse(&raw, out);
    free(copy);
    return r;
}

static bool name_ok(const procev_event *e)
{
    return memchr(e->name, '\0', sizeof e->name) != NULL && strlen(e->name) <= PROCEV_NAME_CAP - 1u;
}

/* Every fixture parses to the values the generator decoded on its own. */
static void test_fixtures(void)
{
    size_t i;
    for (i = 0; i < PROCEV_FIXTURE_COUNT; i++) {
        const procev_fixture *f = &procev_fixtures[i];
        procev_event e;
        procev_result r = parse_copy(PROCEV_SRC_KERNEL_PROCESS, f->id, f->version, (uint8_t)f->id, f->data, f->len, &e);
        if (r != PROCEV_PARSED) (void)fprintf(stderr, "  fixture %s: result %d\n", f->label, (int)r);
        CHECK(r == PROCEV_PARSED);
        CHECK_EQ_INT(e.kind, f->kind);
        CHECK(e.pid == f->pid && e.seq == f->seq && e.create_100ns == f->create_100ns);
        CHECK(e.parent_pid == f->parent_pid && e.parent_seq == f->parent_seq && e.session_id == f->session_id);
        CHECK(e.exit_100ns == f->exit_100ns && e.exit_code == f->exit_code);
        CHECK(strcmp(e.name, f->name) == 0 && e.name_cut == f->name_cut);
        if (strcmp(e.name, f->name) != 0) (void)fprintf(stderr, "  fixture %s: name '%s'\n", f->label, e.name);
    }
}

/* Every shorter length of every fixture: never a read past the end (asan), never a crash; a
 * prefix parses only if it still holds the name's terminator, and then gives the same values. */
static void test_prefixes(void)
{
    size_t i, n;
    for (i = 0; i < PROCEV_FIXTURE_COUNT; i++) {
        const procev_fixture *f = &procev_fixtures[i];
        for (n = 0; n < f->len; n++) {
            procev_event e;
            procev_result r = parse_copy(PROCEV_SRC_KERNEL_PROCESS, f->id, f->version, 0, f->data, n, &e);
            CHECK(r == PROCEV_PARSED || r == PROCEV_MALFORMED);
            CHECK(name_ok(&e));
            if (r == PROCEV_PARSED) {
                CHECK(e.pid == f->pid && e.seq == f->seq && strcmp(e.name, f->name) == 0);
                CHECK(f->kind == PROCEV_KIND_START); /* a stop's name ends at its last byte */
            } else {
                CHECK(e.pid == 0 && e.name[0] == '\0' && e.kind == f->kind); /* nothing half-read */
            }
        }
    }
}

/* Versions without a table are never read; they say which event they were. */
static void test_unsupported_versions(void)
{
    const procev_fixture *start = &procev_fixtures[0], *stop = &procev_fixtures[PROCEV_FIXTURE_COUNT - 1u];
    static const uint8_t other_versions[] = {0, 1, 2, 3, 5, 6, 255};
    size_t i;
    procev_event e;
    for (i = 0; i < sizeof other_versions; i++) {
        CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, other_versions[i], 1, start->data, start->len, &e) ==
              PROCEV_UNSUPPORTED);
        CHECK(e.kind == PROCEV_KIND_START && e.pid == 0 && e.name[0] == '\0');
    }
    for (i = 0; i < sizeof other_versions; i++) {
        uint8_t v = other_versions[i] == 2u ? 4u : other_versions[i]; /* v2 is the stop's own */
        CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 2, v, 2, stop->data, stop->len, &e) == PROCEV_UNSUPPORTED);
        CHECK(e.kind == PROCEV_KIND_STOP && e.pid == 0);
    }
}

/* Other providers and other Kernel-Process events are ignored; ETW's loss notices are markers. */
static void test_sources(void)
{
    const procev_fixture *start = &procev_fixtures[0];
    procev_event e;
    uint8_t op;
    CHECK(parse_copy(PROCEV_SRC_OTHER, 1, 4, 1, start->data, start->len, &e) == PROCEV_IGNORED);
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 3, 4, 1, start->data, start->len, &e) == PROCEV_IGNORED);
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 0, 0, 0, NULL, 0, &e) == PROCEV_IGNORED);
    for (op = 32; op <= 34; op++) {
        CHECK(parse_copy(PROCEV_SRC_LOST_EVENT, 0, 0, op, NULL, 0, &e) == PROCEV_LOST_MARKER);
        CHECK(e.lost_opcode == op && e.kind == PROCEV_KIND_NONE);
    }
    CHECK(parse_copy(PROCEV_SRC_LOST_EVENT, 0, 0, 31, NULL, 0, &e) == PROCEV_IGNORED);
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, NULL, 0, &e) == PROCEV_MALFORMED);
}

/* A start v4 payload built by hand: 48 fixed bytes, a SID, then the UTF-16 name. */
static size_t make_start(uint8_t *buf, size_t cap, uint8_t sid_rev, uint8_t sid_count, const uint16_t *name, size_t units,
                         bool terminate)
{
    size_t n = 0, i;
    memset(buf, 0, cap);
    buf[0] = 0x39; /* pid 0x1239 */
    buf[1] = 0x12;
    n = 48;
    buf[n] = sid_rev;
    buf[n + 1] = sid_count;
    buf[n + 7] = 16; /* identifier authority 16: a mandatory label */
    n += 8u + 4u * (size_t)sid_count;
    for (i = 0; i < units; i++) {
        buf[n++] = (uint8_t)(name[i] & 0xFFu);
        buf[n++] = (uint8_t)(name[i] >> 8);
    }
    if (terminate) {
        buf[n++] = 0;
        buf[n++] = 0;
    }
    return n;
}

static void test_sid_and_names(void)
{
    static uint8_t buf[600];
    /* \a\é𝄞 then an unpaired high surrogate, then 'z' */
    static const uint16_t mixed[] = {'\\', 'a', '\\', 0x00E9, 0xD834, 0xDD1E, 0xD800, 'z'};
    static const uint16_t no_dir[] = {'S', 'y', 's', 't', 'e', 'm'};
    static const uint16_t trailing[] = {'\\', 'd', '\\'};
    uint16_t long_name[40];
    procev_event e;
    size_t n, i;

    n = make_start(buf, sizeof buf, 1, 1, mixed, sizeof mixed / sizeof mixed[0], true);
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_PARSED);
    CHECK(e.pid == 0x1239u);
    CHECK(strcmp(e.name, "\xC3\xA9\xF0\x9D\x84\x9E\xEF\xBF\xBDz") == 0 && !e.name_cut);

    n = make_start(buf, sizeof buf, 1, 3, no_dir, 6, true); /* a SID of 20 bytes moves the name */
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_PARSED && strcmp(e.name, "System") == 0);

    n = make_start(buf, sizeof buf, 1, 0, trailing, 3, true); /* a path ending in a backslash */
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_PARSED && e.name[0] == '\0');

    n = make_start(buf, sizeof buf, 1, 16, no_dir, 6, true); /* 16 sub-authorities: not a SID */
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_MALFORMED);
    n = make_start(buf, sizeof buf, 2, 1, no_dir, 6, true); /* revision 2 */
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_MALFORMED);
    n = make_start(buf, sizeof buf, 1, 1, no_dir, 6, false); /* no terminator */
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_MALFORMED);

    /* 20 x é (40 bytes) then 3-byte characters: the cut keeps 46 bytes, never half a character */
    for (i = 0; i < 20; i++) long_name[i] = 0x00E9;
    for (i = 20; i < 40; i++) long_name[i] = 0x20AC;
    n = make_start(buf, sizeof buf, 1, 1, long_name, 40, true);
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 1, 4, 1, buf, n, &e) == PROCEV_PARSED);
    CHECK(e.name_cut && strlen(e.name) == 46u);
    CHECK((unsigned char)e.name[43] == 0xE2u && (unsigned char)e.name[45] == 0xACu); /* the last € whole */
}

/* The stop's 8-bit name: bytes above 0x7F become '?', a path is cut to its file name. */
static void test_stop_names(void)
{
    static uint8_t buf[120];
    procev_event e;
    static const char text[] = "dir\\na\xEFve.exe";
    memset(buf, 0, sizeof buf);
    buf[0] = 7;
    buf[28] = 0x05; /* exit code 0xC0000005 */
    buf[31] = 0xC0;
    memcpy(buf + 84, text, sizeof text); /* with its zero */
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 2, 2, 2, buf, 84 + sizeof text, &e) == PROCEV_PARSED);
    CHECK(e.pid == 7u && e.exit_code == 0xC0000005u && strcmp(e.name, "na?ve.exe") == 0);
    CHECK(parse_copy(PROCEV_SRC_KERNEL_PROCESS, 2, 2, 2, buf, 84, &e) == PROCEV_MALFORMED); /* no name byte */
}

/* The words for an unread event (log, server_info, history), cut safely to the buffer. */
static void test_unread_text(void)
{
    char b[64];
    CHECK(procev_unread_text(b, sizeof b, 1u, 5u) == strlen("start (id 1) version 5: not read") &&
          strcmp(b, "start (id 1) version 5: not read") == 0);
    CHECK(procev_unread_text(b, sizeof b, 2u, 255u) > 0u && strcmp(b, "stop (id 2) version 255: not read") == 0);
    CHECK(procev_unread_text(b, sizeof b, 9u, 0u) > 0u && strcmp(b, "event id 9 version 0: not read") == 0);
    CHECK(procev_unread_text(b, 6u, 1u, 5u) == 5u && strcmp(b, "start") == 0); /* cut, terminated */
    CHECK(procev_unread_text(b, 1u, 1u, 5u) == 0u && b[0] == '\0');
    CHECK(procev_unread_text(NULL, 0u, 1u, 5u) == 0u);
}

/* Each (id, version) is reported once; version 0 is a version like any other; a full table
 * reports "more" once, then nothing. */
static void test_unread_set(void)
{
    procev_unread_set set;
    bool more;
    unsigned v, reported = 0;
    memset(&set, 0, sizeof set);
    CHECK(procev_unread_note(&set, 1u, 5u, &more) && !more);
    CHECK(!procev_unread_note(&set, 1u, 5u, &more) && !more); /* again, e.g. after a session restart */
    CHECK(procev_unread_note(&set, 2u, 5u, &more));            /* the same version of the other event */
    CHECK(procev_unread_note(&set, 1u, 0u, &more));
    for (v = 10; v < 30; v++) {
        if (procev_unread_note(&set, 1u, (uint8_t)v, &more)) reported++;
    }
    CHECK(reported == PROCEV_UNREAD_KEPT - 3u + 1u); /* fills the table, then one "more" */
    CHECK(set.n == PROCEV_UNREAD_KEPT && set.overflowed);
    CHECK(!procev_unread_note(&set, 2u, 99u, &more) && !more);
    CHECK(!procev_unread_note(&set, 1u, 5u, &more)); /* still known */
}

int main(void)
{
    test_fixtures();
    test_prefixes();
    test_unsupported_versions();
    test_sources();
    test_sid_and_names();
    test_stop_names();
    test_unread_text();
    test_unread_set();
    return CHECK_DONE();
}
