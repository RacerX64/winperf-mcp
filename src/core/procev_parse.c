/*
 * procev_parse.c - the Kernel-Process event parser (procev_parse.h). Pure.
 * Tests: tests/test_procev_parse.c (real payloads, masked: tests/fixtures/procev_fixtures.h),
 * tests/fuzz/fuzz_procev.c.
 *
 * Layouts measured on the owner's PC with TDH (COLLECTOR_NOTES 20), byte offsets in UserData,
 * all integers little-endian:
 *
 *   ProcessStart v4        offset size           ProcessStop v2        offset size
 *   ProcessID                  0   4             ProcessID                 0   4
 *   ProcessSequenceNumber      4   8             ProcessSequenceNumber     4   8
 *   CreateTime                12   8 FILETIME    CreateTime               12   8 FILETIME
 *   ParentProcessID           20   4             ExitTime                 20   8 FILETIME
 *   ParentProcessSequenceNo.  24   8             ExitCode                 28   4
 *   SessionID                 32   4             (8 more counters)     32-83
 *   Flags, TokenElevationType,                   ImageName                84   8-bit, zero-ended
 *     TokenIsElevated      36-47                   (the kernel's 14-character short name)
 *   MandatoryLabel            48   a SID: 8 + 4 x its sub-authority count (12 on this PC)
 *   ImageName      after the SID   UTF-16, zero-ended (a full \Device\... path)
 *   (then a checksum, a time stamp, two UTF-16 package strings and one more number: not read)
 *
 * Because the start's image name follows a SID, its offset is computed from the SID's own
 * sub-authority count, never assumed to be 60.
 *
 * A note on C: `const uint8_t *p` is a pointer to bytes we may read but not change. Every
 * read below first checks that the bytes exist (`fits`); reading past the end of a buffer is
 * the classic C memory bug, and here the bytes come from the kernel via another component.
 */
#include "core/procev_parse.h"

#include <stdio.h>  /* snprintf */
#include <string.h>

#define START_ID 1u
#define STOP_ID 2u
#define LOST_FIRST 32u            /* RTLostEvent */
#define LOST_LAST 34u             /* RTLostFile */
#define SID_MAX_SUB 15u           /* SID_MAX_SUB_AUTHORITIES */
#define NAME_MAX_BYTES (PROCEV_NAME_CAP - 1u)

typedef struct start_layout {
    uint8_t version;
    size_t pid, seq, create, parent_pid, parent_seq, session, sid;
} start_layout;

typedef struct stop_layout {
    uint8_t version;
    size_t pid, seq, create, exit, exit_code, name;
} stop_layout;

static const start_layout start_layouts[] = {{4u, 0u, 4u, 12u, 20u, 24u, 32u, 48u}};
static const stop_layout stop_layouts[] = {{2u, 0u, 4u, 12u, 20u, 28u, 84u}};

/* true if `n` bytes at `off` lie inside `len` bytes; written so that it cannot overflow */
static bool fits(size_t len, size_t off, size_t n)
{
    return off <= len && n <= len - off;
}

static uint32_t u32_at(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t u64_at(const uint8_t *p)
{
    return (uint64_t)u32_at(p) | (uint64_t)u32_at(p + 4) << 32;
}

/* Append one code point as UTF-8 if it fits whole in the name; false (and `*cut`) if not. */
static bool put_utf8(char *dst, size_t *n, uint32_t cp, bool *cut)
{
    char b[4];
    size_t k, i;
    if (cp < 0x80u) {
        b[0] = (char)cp;
        k = 1;
    } else if (cp < 0x800u) {
        b[0] = (char)(0xC0u | cp >> 6);
        b[1] = (char)(0x80u | (cp & 0x3Fu));
        k = 2;
    } else if (cp < 0x10000u) {
        b[0] = (char)(0xE0u | cp >> 12);
        b[1] = (char)(0x80u | (cp >> 6 & 0x3Fu));
        b[2] = (char)(0x80u | (cp & 0x3Fu));
        k = 3;
    } else {
        b[0] = (char)(0xF0u | cp >> 18);
        b[1] = (char)(0x80u | (cp >> 12 & 0x3Fu));
        b[2] = (char)(0x80u | (cp >> 6 & 0x3Fu));
        b[3] = (char)(0x80u | (cp & 0x3Fu));
        k = 4;
    }
    if (*n + k > NAME_MAX_BYTES) {
        *cut = true;
        return false;
    }
    for (i = 0; i < k; i++) {
        dst[(*n)++] = b[i];
    }
    return true;
}

/*
 * The UTF-16 string at `off`, up to its zero (which must lie inside `len`): its file name
 * (after the last backslash) into `out` as UTF-8. Unpaired surrogates become U+FFFD.
 * Returns false if there is no zero before the end of the data.
 */
static bool utf16_file_name(const uint8_t *d, size_t len, size_t off, procev_event *out)
{
    size_t end = off, start, i, n = 0;
    bool cut = false;
    for (;;) {
        if (!fits(len, end, 2u)) {
            return false; /* no terminator inside the data */
        }
        if (d[end] == 0 && d[end + 1u] == 0) {
            break;
        }
        end += 2u;
    }
    start = off;
    for (i = off; i < end; i += 2u) {
        uint16_t u = (uint16_t)(d[i] | d[i + 1u] << 8);
        if (u == '\\' || u == '/') {
            start = i + 2u;
        }
    }
    for (i = start; i < end && !cut; i += 2u) {
        uint32_t cp = (uint32_t)(d[i] | d[i + 1u] << 8);
        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 2u < end) {
            uint32_t lo = (uint32_t)(d[i + 2u] | d[i + 3u] << 8);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                i += 2u;
            } else {
                cp = 0xFFFDu;
            }
        } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        (void)put_utf8(out->name, &n, cp, &cut);
    }
    out->name[n] = '\0';
    out->name_cut = cut;
    return true;
}

/* The 8-bit string at `off`, up to its zero inside `len`: bytes above 0x7F (an unknown code
 * page) become '?'. Its file name part only, as for the start. */
static bool ansi_file_name(const uint8_t *d, size_t len, size_t off, procev_event *out)
{
    size_t end = off, start, i, n = 0;
    while (fits(len, end, 1u) && d[end] != 0) {
        end++;
    }
    if (!fits(len, end, 1u)) {
        return false;
    }
    start = off;
    for (i = off; i < end; i++) {
        if (d[i] == '\\' || d[i] == '/') {
            start = i + 1u;
        }
    }
    out->name_cut = false;
    for (i = start; i < end; i++) {
        if (n == NAME_MAX_BYTES) {
            out->name_cut = true;
            break;
        }
        out->name[n++] = d[i] < 0x80u ? (char)d[i] : '?';
    }
    out->name[n] = '\0';
    return true;
}

static procev_result parse_start(const start_layout *t, const uint8_t *d, size_t len, procev_event *out)
{
    size_t sid_len, name_off;
    if (!fits(len, 0u, t->sid + 8u)) {
        return PROCEV_MALFORMED; /* the fixed fields and the SID's 8-byte header */
    }
    if (d[t->sid] != 1u || d[t->sid + 1u] > SID_MAX_SUB) {
        return PROCEV_MALFORMED; /* SID revision 1, at most 15 sub-authorities */
    }
    sid_len = 8u + 4u * (size_t)d[t->sid + 1u];
    name_off = t->sid + sid_len;
    out->pid = u32_at(d + t->pid);
    out->seq = u64_at(d + t->seq);
    out->create_100ns = u64_at(d + t->create);
    out->parent_pid = u32_at(d + t->parent_pid);
    out->parent_seq = u64_at(d + t->parent_seq);
    out->session_id = u32_at(d + t->session);
    if (!fits(len, name_off, 0u) || !utf16_file_name(d, len, name_off, out)) {
        return PROCEV_MALFORMED;
    }
    return PROCEV_PARSED;
}

static procev_result parse_stop(const stop_layout *t, const uint8_t *d, size_t len, procev_event *out)
{
    if (!fits(len, 0u, t->name)) {
        return PROCEV_MALFORMED;
    }
    out->pid = u32_at(d + t->pid);
    out->seq = u64_at(d + t->seq);
    out->create_100ns = u64_at(d + t->create);
    out->exit_100ns = u64_at(d + t->exit);
    out->exit_code = u32_at(d + t->exit_code);
    if (!ansi_file_name(d, len, t->name, out)) {
        return PROCEV_MALFORMED;
    }
    return PROCEV_PARSED;
}

procev_result procev_parse(const procev_raw *raw, procev_event *out)
{
    size_t i;
    procev_result r;
    memset(out, 0, sizeof *out);
    if (raw->source == PROCEV_SRC_LOST_EVENT) {
        if (raw->opcode >= LOST_FIRST && raw->opcode <= LOST_LAST) {
            out->lost_opcode = raw->opcode;
            return PROCEV_LOST_MARKER;
        }
        return PROCEV_IGNORED;
    }
    if (raw->source != PROCEV_SRC_KERNEL_PROCESS || (raw->id != START_ID && raw->id != STOP_ID)) {
        return PROCEV_IGNORED;
    }
    out->kind = raw->id == START_ID ? PROCEV_KIND_START : PROCEV_KIND_STOP;
    if (raw->data == NULL && raw->len != 0) {
        return PROCEV_MALFORMED;
    }
    r = PROCEV_UNSUPPORTED;
    if (raw->id == START_ID) {
        for (i = 0; i < sizeof start_layouts / sizeof start_layouts[0]; i++) {
            if (start_layouts[i].version == raw->version) {
                r = parse_start(&start_layouts[i], raw->data, raw->len, out);
                break;
            }
        }
    } else {
        for (i = 0; i < sizeof stop_layouts / sizeof stop_layouts[0]; i++) {
            if (stop_layouts[i].version == raw->version) {
                r = parse_stop(&stop_layouts[i], raw->data, raw->len, out);
                break;
            }
        }
    }
    if (r != PROCEV_PARSED) {
        uint8_t kind = out->kind; /* keep what it was, drop anything half-read */
        memset(out, 0, sizeof *out);
        out->kind = kind;
    }
    return r;
}

size_t procev_unread_text(char *buf, size_t cap, uint16_t id, uint8_t version)
{
    int n;
    if (buf == NULL || cap == 0u) {
        return 0u;
    }
    if (id == START_ID || id == STOP_ID) {
        n = snprintf(buf, cap, "%s (id %u) version %u: not read", id == START_ID ? "start" : "stop",
                     (unsigned)id, (unsigned)version);
    } else {
        n = snprintf(buf, cap, "event id %u version %u: not read", (unsigned)id, (unsigned)version);
    }
    if (n < 0) {
        buf[0] = '\0';
        return 0u;
    }
    return (size_t)n < cap ? (size_t)n : cap - 1u; /* snprintf says how long it WOULD be */
}

bool procev_unread_note(procev_unread_set *set, uint16_t id, uint8_t version, bool *overflow)
{
    uint32_t i;
    *overflow = false;
    for (i = 0; i < set->n; i++) {
        if (set->seen[i].id == id && set->seen[i].version == version) {
            return false;
        }
    }
    if (set->n < PROCEV_UNREAD_KEPT) {
        set->seen[set->n].id = id;
        set->seen[set->n].version = version;
        set->n++;
        return true;
    }
    if (set->overflowed) {
        return false;
    }
    set->overflowed = true;
    *overflow = true;
    return true;
}
