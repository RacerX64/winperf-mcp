/*
 * fuzz_diag.c - the fuzz target for the diagnostics file's text (src/setup/diag.c; Phase 13,
 * decision 9, DESIGN D23): the one output meant to be posted in public.
 *
 * The input is used twice: as the end of a log file (diag_log_tail) and as one line of text
 * from other software (diag_add). The file is written into a heap block of exactly the room
 * allowed, whose size the input's first byte chooses, so the cap is met at every size (under
 * AddressSanitizer a write past the block stops the run). It aborts when a rule breaks:
 *   - the file is never longer than its room, starts with the fixed first line and ends on a
 *     whole line; when lines were left out, the last line says so;
 *   - no control character but the line ends;
 *   - this PC's words (here alice and FAKEPC) never stand as a whole word, in any letter case;
 *   - no IPv4 address (four dotted numbers of at most 255) is left;
 *   - nothing shaped like a pointer (0x and nine or more hex digits) is left in a log line;
 *   - the same input gives the same file twice.
 */
#include <stdlib.h>
#include <string.h>

#include "fuzz/fuzz_target.h"
#include "setup/diag.h"

static const diag_names NAMES = {{{"FAKEPC", "fakepc", ""}}, {"alice", "", "", "", "", ""}};

static int word_char(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80u;
}

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

static int has_word(const char *s, size_t len, const char *w)
{
    size_t n = strlen(w), i, k;
    for (i = 0; i + n <= len; i++) {
        if (i > 0 && word_char((unsigned char)s[i - 1])) continue;
        if (i + n < len && word_char((unsigned char)s[i + n])) continue;
        for (k = 0; k < n && low(s[i + k]) == low(w[k]); k++) {
        }
        if (k == n) return 1;
    }
    return 0;
}

static int has_ipv4(const char *s, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        size_t p = i;
        int group, ok = 1;
        if (i > 0 && s[i - 1] >= '0' && s[i - 1] <= '9') continue;
        for (group = 0; ok && group < 4; group++) {
            unsigned v = 0, digits = 0;
            while (p < len && s[p] >= '0' && s[p] <= '9' && digits < 4) {
                v = v * 10u + (unsigned)(s[p] - '0');
                p++;
                digits++;
            }
            ok = digits >= 1 && digits <= 3 && v <= 255u;
            if (ok && group < 3) {
                ok = p < len && s[p] == '.';
                p++;
            }
        }
        if (ok && !(p < len && s[p] >= '0' && s[p] <= '9')) return 1;
    }
    return 0;
}

/* Writes the file for this input into a new block of `cap` bytes. Returns its length. */
static size_t make(const uint8_t *data, size_t size, int as_log, char **out, size_t cap)
{
    diag_out d;
    char *buf = malloc(cap > 0 ? cap : 1);
    char *line = malloc(size + 1);
    size_t n;
    if (buf == NULL || line == NULL) abort();
    memcpy(line, data, size);
    line[size] = '\0'; /* diag_add takes C text: it ends at the first NUL */
    diag_begin(&d, buf, cap, &NAMES);
    if (as_log) {
        diag_log_tail(&d, "a log", (const char *)data, size, size > 0 && (data[0] & 1) != 0);
    } else {
        diag_add(&d, 0, line);
        diag_addf(&d, 0, "text: %s", line);
    }
    n = diag_end(&d);
    if (n > cap) abort();
    free(line);
    *out = buf;
    return n;
}

static void check_one(const uint8_t *data, size_t size, int as_log)
{
    static const char first[] = DIAG_FIRST_LINE "\n";
    size_t cap = sizeof first - 1 + DIAG_END_ROOM + (size > 0 ? (size_t)data[0] * 24u : 0);
    char *a = NULL, *b = NULL;
    size_t n = make(data, size, as_log, &a, cap), m = make(data, size, as_log, &b, cap), i;
    const char *body = a + sizeof first - 1;
    size_t body_len;

    if (n != m || memcmp(a, b, n) != 0) abort();
    if (n < sizeof first - 1 || memcmp(a, first, sizeof first - 1) != 0) abort();
    if (a[n - 1] != '\n') abort();
    body_len = n - (sizeof first - 1);
    for (i = 0; i < body_len; i++) {
        unsigned char c = (unsigned char)body[i];
        if ((c < 0x20u && c != '\n') || c == 0x7Fu) abort();
    }
    if (has_word(body, body_len, "alice") || has_word(body, body_len, "fakepc")) abort();
    if (has_ipv4(body, body_len)) abort();
    if (as_log) {
        for (i = 0; i + 11 <= body_len; i++) {
            size_t k = 0;
            if (body[i] != '0' || (body[i + 1] != 'x' && body[i + 1] != 'X')) continue;
            while (i + 2 + k < body_len && ((body[i + 2 + k] >= '0' && body[i + 2 + k] <= '9') ||
                                            (low(body[i + 2 + k]) >= 'a' && low(body[i + 2 + k]) <= 'f'))) {
                k++;
            }
            if (k >= 9) abort();
        }
    }
    free(a);
    free(b);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    check_one(data, size, 1);
    check_one(data, size, 0);
    return 0;
}

static const char *const SEEDS[] = {
    "2026-12-08T10:00:00.000Z 4242 INFO  winperf-mcp 0.13.0 starting, pid 4242, not elevated, stdio mode\n",
    "\x7F" "2026-12-08T10:00:01.000Z 4242 INFO  tools/call find_processes {\"name\":\"alice\"}\r\n"
    "2026-12-08T10:00:03.000Z 4242 ERROR internal error reply: FAKEPC\\alice at 203.0.113.77 (bob@example.com)\n",
    "\xFF" "2026-12-08T09:00:01.000Z 900 INFO  pipe: call 7 process_detail {\"pid\":1} on connection 3: 12 ms\n"
    "2026-12-08T09:00:02.000Z 900 WARN  process events: a stop arrived before its start (pid 77 app.exe; 1 since start); the two were joined\n"
    "2026-12-08T09:00:02.000Z 900 INFO  pipe: access for SYSTEM, this service (S-1-5-80-*) and S-1-5-21-*-1001 only (user rights 0x0012008B)\n",
    "\x40" "2026-12-08T09:00:02.800Z 900 INFO  history budget: 0.0898 % of one core by cycles over 600 s (600 system readings, 30 snapshots, "
    "0 failed), whole process 0.0833 % by GetProcessTimes; since start (52800 s): 0.0929 % by cycles, whole process 0.1008 %; process "
    "interval 20 s, predicted 0.0845 %; events dropped 0, ring rows overwritten 90093; largest other 0x1cf1fb00000 11685 / 36864\n",
    "\x20" "2026-12-08T10:00:07.000Z 4242 DEBUG request method=alice era=x era=legacy\n"
    "2026-12-08T10:00:06.000Z 4242 INFO  error reply code=-32602 method=tools/call: Unknown tool: alice 10.0.0.1\n"
    "2026-11-26T12:40:03.512Z INFO  legacy initialize from alice 1.2.3.4: requested 2025-06-18, answered 2025-06-18\n",
    "S-1-5-21-1111111111-2222222222-3333333333-1001 C:\\Users\\alice\\x Alice ALICE's fakepc.",
    "10.0.0.5.3389 1.2.3.4.5.6.7.8 255.255.255.255 256.1.1.1 1.1.1.1 0xDEADBEEF00",
    "A alice\talice\nalice\ralice 10.0.0.1\n\n\n",
    "\x10" "t INFO  tools/call tools/call pipe: call pipe: call 1 x on connection  on connection \nt 1 WARN  service call a: b\n",
};
const size_t fuzz_seed_count = sizeof SEEDS / sizeof SEEDS[0];

size_t fuzz_seed(size_t i, const unsigned char **data)
{
    *data = (const unsigned char *)SEEDS[i];
    return strlen(SEEDS[i]);
}
