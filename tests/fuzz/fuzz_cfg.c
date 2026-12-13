/*
 * fuzz_cfg.c - the fuzz target for the client-configuration editor (src/setup/cfg_json.c,
 * cfg_edit.c; Phase 13, decision 5): the text of another program's settings file, which may
 * hold other servers' keys and tokens, with one entry added and taken out again.
 *
 * The input is the file's text, copied into a heap block of exactly its length; the results
 * go into heap blocks of exactly the room allowed (under AddressSanitizer a read or write past
 * either stops the run). It aborts when a rule breaks (the owner's conditions, 2026-12-07):
 *   - a refusal returns nothing: the length is 0, so there is no longer or truncated file to
 *     write;
 *   - an accepted add is the input with one run of bytes inserted and nothing else moved;
 *   - the result is accepted by the strict reader, and holds the entry as written;
 *   - taking the entry out again gives back the input, byte for byte: so the file reads the
 *     same outside our entry, to the last space;
 *   - a remove from the input itself (which may already hold an entry of our name) is the
 *     input with one run of bytes taken out, is accepted by the strict reader, and no longer
 *     holds the entry;
 *   - the same input gives the same answer twice.
 * Each input is tried twice: as the file itself, and as a list of choices from which a
 * well-formed file is built (make_file), since random bytes alone would only ever be refused.
 * Seeds: the shapes of tests/test_cfg_edit.c, with invented servers and made-up secrets.
 */
#include <stdlib.h>
#include <string.h>

#include "fuzz/fuzz_target.h"
#include "setup/cfg_edit.h"

#define NAME "winperf"
#define EXE "C:\\Program Files\\winperf-mcp\\winperf-mcp.exe"
#define EXE_J "C:\\\\Program Files\\\\winperf-mcp\\\\winperf-mcp.exe"
#define EXE_NEW "C:\\Users\\alice\\AppData\\Local\\Programs\\winperf-mcp\\winperf-mcp.exe" /* the other copy, for a move */
#define ENTRY "\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\"]}"

static cfg_work W;

/* `big` is `small` with one run of bytes inserted somewhere. */
static int one_run_apart(const char *small, size_t ns, const char *big, size_t nb)
{
    size_t p = 0, q = 0;
    if (nb < ns) return 0;
    while (p < ns && small[p] == big[p]) p++;
    while (q < ns - p && small[ns - 1 - q] == big[nb - 1 - q]) q++;
    return p + q == ns;
}

/* `b` is `a` with one run of bytes replaced by another (either may be empty). Always true for
 * some run; what it pins down is that the common start and end overlap nothing odd: the bytes
 * before and after the run are identical in both. */
static int one_run_replaced(const char *a, size_t na, const char *b, size_t nb)
{
    size_t p = 0, q = 0, least = na < nb ? na : nb;
    while (p < least && a[p] == b[p]) p++;
    while (q < least - p && a[na - 1 - q] == b[nb - 1 - q]) q++;
    /* the run must lie inside one JSON string: it starts after a quote and ends before one */
    return p > 0 && q > 0 && memchr(a + p, '\n', na - p - q) == NULL && memchr(b + p, '\n', nb - p - q) == NULL;
}

static void check_one(const uint8_t *data, size_t size)
{
    char *in, *out, *back, *again;
    size_t n = 7, m = 7, k = 7, cap;
    bool created = true, created2 = true, more = true;
    cfg_status st, st2;
    cfg_layout lay;
    if (size > CFG_MAX_BYTES + 16u) return;
    cap = size + CFG_ADD_ROOM;
    in = malloc(size > 0 ? size : 1);
    out = malloc(cap);
    back = malloc(cap);
    again = malloc(cap);
    if (in == NULL || out == NULL || back == NULL || again == NULL) abort();
    if (size > 0) memcpy(in, data, size);

    st = cfg_add(in, size, NAME, EXE, &W, out, cap, &n, &created);
    if (st != CFG_OK) {
        if (n != 0 || created) abort(); /* a refusal returns nothing */
    } else {
        if (n <= size || n > cap || !one_run_apart(in, size, out, n)) abort();
        if (cfg_scan(out, n, NAME, &W, &lay) != CFG_OK || !lay.ours.present) abort();
        if (cfg_check(out, n, NAME, EXE, &W, &more) != CFG_OK || more) abort();
        if (cfg_remove(out, n, NAME, EXE, created, &W, back, cap, &m, &more) != CFG_OK || more) abort();
        if (m != size || memcmp(back, in, size) != 0) abort(); /* the original, byte for byte */
    }
    st2 = cfg_add(in, size, NAME, EXE, &W, again, cap, &k, &created2);
    if (st2 != st || k != n || created2 != created || (st == CFG_OK && memcmp(again, out, n) != 0)) abort();

    /* the input may itself hold an entry of our name */
    m = 7;
    st = cfg_remove(in, size, NAME, EXE, false, &W, back, cap, &m, NULL);
    if (st != CFG_OK) {
        if (m != 0) abort();
    } else {
        if (m >= size || !one_run_apart(back, m, in, size)) abort();
        if (cfg_scan(back, m, NAME, &W, &lay) != CFG_OK || lay.ours.present) abort();
    }
    m = 7;
    st = cfg_remove(in, size, NAME, EXE, true, &W, back, cap, &m, NULL);
    if (st != CFG_OK ? m != 0 : (m >= size || !one_run_apart(back, m, in, size))) abort();

    /* D22, moving an entry: a refusal returns nothing; a result differs from the input in one
     * run of bytes, is still accepted with our entry in it, now names the new copy, has
     * changed no other member anywhere (cfg_set_command's own second reader), and moving it
     * back and forth again is stable */
    m = 7;
    st = cfg_set_command(in, size, NAME, EXE, EXE_NEW, &W, back, cap, &m);
    if (st != CFG_OK) {
        if (m != 0) abort();
    } else {
        if (m > cap || !one_run_replaced(in, size, back, m)) abort();
        if (cfg_scan(back, m, NAME, &W, &lay) != CFG_OK || !lay.ours.present) abort();
        if (cfg_check(back, m, NAME, EXE_NEW, &W, NULL) != CFG_OK || cfg_check(back, m, NAME, EXE, &W, NULL) != CFG_CHANGED) abort();
        if (cfg_set_command(back, m, NAME, EXE_NEW, EXE, &W, again, cap, &k) != CFG_OK) abort();
        if (cfg_set_command(again, k, NAME, EXE, EXE_NEW, &W, out, cap, &n) != CFG_OK) abort();
        if (n != m || memcmp(out, back, m) != 0) abort();
    }

    free(in);
    free(out);
    free(back);
    free(again);
}

/* ---- a configuration file made from the input ------------------------------------------------
 * Random bytes are almost never JSON, so on their own they test only the refusals. Here the
 * input's bytes are read as a list of choices that build a well-formed file: a top-level
 * object in some layout, with or without mcpServers, other servers, and our entry present,
 * absent, moved or changed. The checks above then run on a file the editor accepts. */

typedef struct gen {
    const uint8_t *d;
    size_t n, i;  /* the choices, and how many are used */
    char *o;
    size_t cap, len;
} gen;

static unsigned pick(gen *g, unsigned of) { return g->i < g->n ? (unsigned)g->d[g->i++] % of : 0u; }

static void emit(gen *g, const char *s)
{
    size_t k = strlen(s);
    if (g->cap - g->len >= k) {
        memcpy(g->o + g->len, s, k);
        g->len += k;
    }
}

static void ws(gen *g)
{
    static const char *const W_[] = {"", "", " ", "\n  ", "\n\t", "\r\n    ", "  "};
    emit(g, W_[pick(g, 7)]);
}

static void value(gen *g, int depth)
{
    static const char *const LEAF[] = {
        "true", "false", "null", "0", "-0", "17", "1.5e3", "12345678901234567890", "1E-2", "\"\"", "\"npx\"",
        "\"sk-made-up-123\"", "\"C:\\\\tools\\\\x.exe\"", "\"\\u00e9\\ud83d\\ude00\\/\"", "\"\xD0\xB6 \\\" q\"", "\"--stdio\"",
    };
    char key[8];
    unsigned kind = depth >= 5 ? 9u : pick(g, 10), count, k;
    if (kind == 0 || kind == 1) { /* an object with distinct keys */
        emit(g, "{");
        count = pick(g, 4);
        for (k = 0; k < count; k++) {
            if (k > 0) emit(g, ",");
            ws(g);
            key[0] = '"'; key[1] = (char)('a' + (char)k); key[2] = (char)('0' + (char)pick(g, 3)); key[3] = '"'; key[4] = '\0';
            emit(g, key);
            ws(g);
            emit(g, ":");
            ws(g);
            value(g, depth + 1);
        }
        ws(g);
        emit(g, "}");
    } else if (kind == 2) {
        emit(g, "[");
        count = pick(g, 4);
        for (k = 0; k < count; k++) {
            if (k > 0) emit(g, ",");
            ws(g);
            value(g, depth + 1);
        }
        ws(g);
        emit(g, "]");
    } else {
        emit(g, LEAF[pick(g, 16)]);
    }
}

static void our_entry(gen *g)
{
    static const char *const OURS[] = {
        ENTRY,                                                                                       /* as written */
        "\"winperf\": {\"args\": [\"--stdio\"], \"disabled\": false, \"command\": \"" EXE_J "\"}", /* moved about, a key added */
        "\"winperf\":{\"command\":\"" EXE_J "\",\"args\":[\"--stdio\"]}",
        "\"winperf\": {\"command\": \"D:\\\\dev\\\\winperf-mcp.exe\", \"args\": [\"--stdio\"]}",       /* changed */
        "\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\", \"--enable-ping\"]}",
        /* D22: ours in another spelling, with the person's options and keys around the command */
        "\"winperf\": {\"env\": {\"command\": \"x\", \"k\": [\"}\", \"\\\"\"]}, \"command\" :\t\"c:/PROGRAM FILES//winperf-mcp/winperf-mcp.exe \", \"args\": []}",
        "\"winperf\": {\"command\": \"C:\\u005cProgram Files\\\\winperf-mcp\\\\winperf-mcp.ex\\u0065\", \"args\": [\"--stdio\", \"--no-log-file\"], \"z\": null}",
        "\"winperf\": {\"comm\\u0061nd\": \"" EXE_J "\"}", /* the key written with an escape: never moved */
        "\"winperf\": {\"command\": \"cmd.exe\", \"args\": [\"/c\", \"" EXE_J "\"]}",    /* a wrapper: not ours */
        "\"winp\\u0065rf\": 7",
    };
    emit(g, OURS[pick(g, 10)]);
}

static size_t make_file(const uint8_t *data, size_t size, char *o, size_t cap)
{
    gen g;
    char key[8];
    unsigned members, servers_at, servers, ours_at, k, j;
    g.d = data; g.n = size; g.i = 0; g.o = o; g.cap = cap; g.len = 0;
    if (pick(&g, 9) == 0) emit(&g, "\xEF\xBB\xBF");
    ws(&g);
    emit(&g, "{");
    members = pick(&g, 5);
    servers_at = pick(&g, 6); /* past the end: no mcpServers */
    for (k = 0; k < members; k++) {
        if (k > 0) emit(&g, ",");
        ws(&g);
        if (k == servers_at) {
            emit(&g, "\"mcpServers\"");
            ws(&g);
            emit(&g, ":");
            ws(&g);
            emit(&g, "{");
            servers = pick(&g, 5);
            ours_at = pick(&g, 7); /* past the end: our entry is not there */
            for (j = 0; j < servers; j++) {
                if (j > 0) emit(&g, ",");
                ws(&g);
                if (j == ours_at) {
                    our_entry(&g);
                } else {
                    key[0] = '"'; key[1] = 's'; key[2] = (char)('0' + (char)j); key[3] = '"'; key[4] = '\0';
                    emit(&g, key);
                    ws(&g);
                    emit(&g, ":");
                    ws(&g);
                    value(&g, 2);
                }
            }
            ws(&g);
            emit(&g, "}");
        } else {
            key[0] = '"'; key[1] = 'k'; key[2] = (char)('0' + (char)k); key[3] = '"'; key[4] = '\0';
            emit(&g, key);
            ws(&g);
            emit(&g, ":");
            ws(&g);
            value(&g, 1);
        }
    }
    ws(&g);
    emit(&g, "}");
    ws(&g);
    /* now and then, one byte of it is spoiled: a file that is nearly right */
    if (g.len > 0 && pick(&g, 6) == 0) g.o[pick(&g, 251) % g.len] = (char)pick(&g, 256);
    return g.len;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static char made[8192];
    size_t n;
    check_one(data, size); /* the bytes as they come: nearly always a refusal */
    n = make_file(data, size, made, sizeof made);
    check_one((const uint8_t *)made, n);
    return 0;
}

static const char *const SEEDS[] = {
    "{}",
    "{\"mcpServers\": {}}",
    "{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\", \"args\": [\"-y\", \"pkg\"], \"env\": {\"API_KEY\": \"sk-made-up-123\"}}\n  },\n"
    "  \"preferences\": {\"theme\": \"dark\", \"n\": 1.5e3}\n}\n",
    "{\r\n\t\"mcpServers\": {\r\n\t\t\"a\": {},\r\n\t\t\"b\": {\"disabled\": true}\r\n\t}\r\n}\r\n",
    "{\"mcpServers\": {" ENTRY "}}",
    "{\"mcpServers\": {\"a\": {}, " ENTRY ", \"z\": {}}, \"p\": [1, 2, {\"q\": null}]}",
    "{\"mcpServers\": {\"winperf\": {\"args\": [\"--stdio\"], \"command\": \"" EXE_J "\", \"disabled\": false}}}",
    "{\"p\": 1, \"mcpServers\": {" ENTRY "}}",
    "\xEF\xBB\xBF{\"mcpServers\":{\"s\":\"\\u00e9\\ud83d\\ude00\"}}",
    "{\"mcpServers\": {\"a\": {}, \"\\u0061\": {}}}",
    "// c\n{\"mcpServers\": {},}",
    "{\"mcpServers\": []}",
    "[[[[[[[[{\"a\": \"\xD0\xB6\"}]]]]]]]]",
};
const size_t fuzz_seed_count = sizeof SEEDS / sizeof SEEDS[0];

size_t fuzz_seed(size_t i, const unsigned char **data)
{
    *data = (const unsigned char *)SEEDS[i];
    return strlen(SEEDS[i]);
}
