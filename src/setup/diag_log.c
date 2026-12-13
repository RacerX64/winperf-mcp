/*
 * diag_log.c - the log section of the diagnostics file (diag.h, diag_log_tail): which lines of
 * one of this program's logs are shown, by allow-list (DESIGN.md D23). Pure.
 *
 * diag_logkinds.h lists every message this program logs, as its log_msg format, with a kind.
 * A line is shown only when it matches a listed format whose kind shows it; what a caller
 * supplied inside it is replaced by a note; anything shaped like a pointer is masked. Every
 * line shown then leaves through diag_add, like every other line of the file.
 */
#include "setup/diag.h"

#include <stdio.h>
#include <string.h>

#include "setup/diag_logkinds.h"

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

#define LOG_BUF 2304u       /* a log line is at most LOG_LINE_MAX (2048) bytes */
#define LOG_MATCH_STEPS 200000u

/* One log line against one format (diag_logkinds.h says how a format matches). The format is
 * pat[]; m1 and m2 are where its `drop` piece begins and ends, and at1 and at2 come back as the
 * places in the line where those were reached. */
typedef struct log_match_state {
    const char *pat;
    size_t m1, m2;
    const char *text;
    size_t len;
    size_t at1, at2;
    unsigned steps; /* a bound on the work: a line that needs more is not matched */
} log_match_state;

static bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static bool is_name(char c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

/* C note: this function calls itself (recursion) where a %s could end in more than one place:
 * it tries one ending and, if the rest of the format then fails, the next. */
static bool log_match(log_match_state *m, size_t pi, size_t ti)
{
    for (;;) {
        size_t q, next, k, run;
        bool star = false;
        char c, type;
        if (++m->steps > LOG_MATCH_STEPS) return false;
        if (pi == m->m1) m->at1 = ti;
        if (pi == m->m2) m->at2 = ti;
        c = m->pat[pi];
        if (c == '\0') return ti == m->len;
        if (c != '%') {
            if (ti >= m->len || m->text[ti] != c) return false;
            pi++;
            ti++;
            continue;
        }
        q = pi + 1;
        if (m->pat[q] == '%') { /* "%%": a percent sign */
            if (ti >= m->len || m->text[ti] != '%') return false;
            pi = q + 1;
            ti++;
            continue;
        }
        while (m->pat[q] == '-' || m->pat[q] == '+' || m->pat[q] == ' ' || m->pat[q] == '#' || m->pat[q] == '0') q++;
        while (is_digit(m->pat[q])) q++;
        if (m->pat[q] == '.') {
            q++;
            if (m->pat[q] == '*') {
                star = true;
                q++;
            }
            while (is_digit(m->pat[q])) q++;
        }
        while (m->pat[q] == 'l' || m->pat[q] == 'z' || m->pat[q] == 'h') q++; /* %lu, %zu; %ls is text like %s */
        type = m->pat[q];
        if (type == '\0') return false; /* not a format this program writes */
        next = q + 1;
        run = 0;
        switch (type) {
        case 'd':
        case 'i':
        case 'u':
            if (ti < m->len && (m->text[ti] == '-' || m->text[ti] == '+')) run = 1;
            k = run;
            while (ti + run < m->len && is_digit(m->text[ti + run])) run++;
            if (run == k) return false; /* no digit */
            break;
        case 'x':
        case 'X':
            while (ti + run < m->len && is_hex(m->text[ti + run])) run++;
            if (run == 0) return false;
            break;
        case 'f':
            if (ti < m->len && (m->text[ti] == '-' || m->text[ti] == '+')) run = 1;
            k = run;
            while (ti + run < m->len && (is_digit(m->text[ti + run]) || m->text[ti + run] == '.')) run++;
            if (run == k) return false;
            break;
        case 's':
            if (star) { /* %.*s: a tool's name */
                while (ti + run < m->len && is_name(m->text[ti + run])) run++;
                break;
            }
            if (pi == 0) { /* at the very start: one word (the program's name) */
                while (ti + run < m->len && (is_name(m->text[ti + run]) || m->text[ti + run] == '-' || m->text[ti + run] == '.')) {
                    run++;
                }
                if (run == 0) return false;
                break;
            }
            if (m->pat[next] == '\0') { /* the last thing in the format: the rest of the line */
                pi = next;
                ti = m->len;
                continue;
            }
            if (next == m->m2 && m->m2 > m->m1) {
                /* The end of the dropped piece: it takes as much as it can, so what is shown
                 * after it is the shortest ending the program itself could have written. */
                for (k = m->len - ti;; k--) {
                    if (log_match(m, next, ti + k)) return true;
                    if (k == 0) return false;
                }
            }
            if (m->pat[next] == '%' && m->pat[next + 1] != '%') {
                /* directly before another conversion: a name first, then shorter */
                while (ti + run < m->len && is_name(m->text[ti + run])) run++;
                for (k = run;; k--) {
                    if (log_match(m, next, ti + k)) return true;
                    if (k == 0) return false;
                }
            }
            for (k = 0; ti + k <= m->len; k++) { /* before text: up to where that text first fits */
                if (log_match(m, next, ti + k)) return true;
            }
            return false;
        default:
            return false; /* a conversion this matcher does not know: the line is not shown */
        }
        pi = next;
        ti += run;
    }
}

/* The entry a log message is a line of, or NULL. *at1 and *at2: where the dropped text begins
 * and ends in msg (equal when the entry drops nothing). */
static const diag_log_entry *log_kind_of(const char *msg, size_t len, size_t *index, size_t *at1, size_t *at2)
{
    size_t i;
    for (i = 0; i < DIAG_LOG_ENTRY_COUNT; i++) {
        const diag_log_entry *e = &DIAG_LOG_ENTRIES[i];
        char pat[1024];
        size_t h = strlen(e->head), d = strlen(e->drop), r = strlen(e->rest);
        log_match_state m;
        if (h + d + r >= sizeof pat) continue;
        /* a quick no: the text before the first conversion must be there */
        if (e->head[0] != '%' && (len == 0 || msg[0] != e->head[0])) continue;
        memcpy(pat, e->head, h);
        memcpy(pat + h, e->drop, d);
        memcpy(pat + h + d, e->rest, r + 1);
        m.pat = pat;
        m.m1 = h;
        m.m2 = h + d;
        m.text = msg;
        m.len = len;
        m.at1 = m.at2 = 0;
        m.steps = 0;
        if (log_match(&m, 0, 0)) {
            *index = i;
            *at1 = m.at1;
            *at2 = m.at2;
            return e;
        }
    }
    return NULL;
}

/* Where the message begins in a log line "<time> <pid> <LEVEL> <message>" (the pid is absent in
 * lines of early versions), or 0 when the line is not of that shape. */
static size_t log_message_start(const char *line, size_t len)
{
    static const char *const levels[] = {"ERROR ", "WARN  ", "INFO  ", "DEBUG "};
    size_t i = 0, k;
    while (i < len && line[i] != ' ') i++; /* the time */
    if (i == 0 || i >= len) return 0;
    i++;
    k = i;
    while (k < len && is_digit(line[k])) k++;
    if (k > i && k < len && line[k] == ' ') i = k + 1; /* the pid */
    for (k = 0; k < sizeof levels / sizeof levels[0]; k++) {
        if (len - i >= 6 && memcmp(line + i, levels[k], 6) == 0) return i + 6;
    }
    return 0;
}

/* "0x" and nine or more hex digits -> "0x*": nothing shaped like a pointer stays in a log line.
 * Nine, not eight: a Windows error code (0x80070005, 0xC0000005) and an access mask
 * (0x0012008B) have eight hex digits and a bug report needs them, while an address in a 64-bit
 * program has more (the design reviewer's ruling, 2026-12-08). In place, never longer. */
size_t diag_mask_pointers(char *s, size_t len)
{
    size_t i = 0;
    while (i + 2 < len) {
        size_t n = 0;
        if (s[i] != '0' || (s[i + 1] != 'x' && s[i + 1] != 'X')) {
            i++;
            continue;
        }
        while (i + 2 + n < len && is_hex(s[i + 2 + n])) n++;
        if (n < 9) {
            i += 2;
            continue;
        }
        s[i + 2] = '*';
        memmove(s + i + 3, s + i + 2 + n, len - (i + 2 + n));
        len -= n - 1;
        i += 3;
    }
    return len;
}

typedef enum log_fate { LOG_SHOWN, LOG_NAMES_PROGRAM, LOG_NOT_LISTED } log_fate;

/* Decides one raw line text[0..n). For a line to show, `shown` gets its text (at most cap - 1
 * bytes) and *index its entry. */
static log_fate log_line_fate(const char *raw, size_t n, char *shown, size_t cap, size_t *index)
{
    static const char note[] = " (caller's text left out)";
    char line[LOG_BUF];
    const diag_log_entry *e;
    size_t start, at1 = 0, at2 = 0, k, len;
    int written;
    if (n > 0 && raw[n - 1] == '\r') n--;
    /* A line as long as the logger allows may have been cut, and a cut line cannot be told
     * from another kind: not shown. */
    if (n == 0 || n >= LOG_LINE_MAX - 8u) return LOG_NOT_LISTED;
    memcpy(line, raw, n);
    for (k = 0; k < n; k++) {
        if (line[k] == '\0') line[k] = '?'; /* a NUL would end the line early for the checks below */
    }
    line[n] = '\0';
    start = log_message_start(line, n);
    if (start == 0) return LOG_NOT_LISTED;
    e = log_kind_of(line + start, n - start, index, &at1, &at2);
    if (e == NULL) return LOG_NOT_LISTED;
    if (e->kind == DIAG_LOG_OUT) return LOG_NAMES_PROGRAM;
    written = snprintf(shown, cap, "%.*s%s%s", (int)(start + at1), line, at2 > at1 ? note : "", line + start + at2);
    if (written < 0 || (size_t)written >= cap) return LOG_NOT_LISTED; /* cannot happen: cap is larger than a line */
    len = diag_mask_pointers(shown, (size_t)written);
    shown[len] = '\0'; /* the mask never makes the text longer */
    return LOG_SHOWN;
}

void diag_log_tail(diag_out *d, const char *title, const char *text, size_t len, bool from_start)
{
    static unsigned of_kind[DIAG_LOG_ENTRY_COUNT]; /* lines of each DIAG_LOG_LAST2 kind */
    char shown[LOG_BUF + 64];
    size_t start = 0, i, line_start, index = 0;
    unsigned kept = 0, emitted = 0, older = 0, earlier = 0, named = 0, unlisted = 0, pass;
    diag_add(d, 0, "");
    diag_add(d, 0, title);
    if (!from_start) { /* the first line is the end of a longer one: dropped */
        while (start < len && text[start] != '\n') start++;
        if (start < len) start++;
    }
    if (start >= len) {
        diag_add(d, 0, "  (no lines)");
        return;
    }
    /* Twice over the lines: first to count, so the second can show the last DIAG_LOG_LINES of
     * the lines that are kept, and only the last two of a kind marked DIAG_LOG_LAST2. */
    for (pass = 0; pass < 2; pass++) {
        unsigned rank = 0;
        static unsigned seen[DIAG_LOG_ENTRY_COUNT];
        memset(seen, 0, sizeof seen);
        if (pass == 0) memset(of_kind, 0, sizeof of_kind);
        line_start = start;
        for (i = start; i <= len; i++) {
            log_fate fate;
            if (i < len && text[i] != '\n') continue;
            if (i == len && line_start == len) break; /* the text ended with its newline */
            fate = log_line_fate(text + line_start, i - line_start, shown, sizeof shown, &index);
            line_start = i + 1;
            if (fate == LOG_SHOWN && index >= DIAG_LOG_ENTRY_COUNT) fate = LOG_NOT_LISTED; /* never: index is an entry's */
            if (fate != LOG_SHOWN) {
                if (pass == 0) {
                    if (fate == LOG_NAMES_PROGRAM) named++;
                    else unlisted++;
                }
                continue;
            }
            if (DIAG_LOG_ENTRIES[index].kind == DIAG_LOG_LAST2) {
                if (pass == 0) {
                    of_kind[index]++;
                    continue; /* counted into `kept` below, at most two of them */
                }
                seen[index]++;
                if (seen[index] + 2u <= of_kind[index]) continue; /* not one of the last two */
            } else if (pass == 0) {
                kept++;
                continue;
            }
            rank++;
            if (rank + DIAG_LOG_LINES <= kept) continue; /* older than the last DIAG_LOG_LINES kept lines */
            diag_addf(d, 0, "  %s", shown);
            emitted++;
        }
        if (pass == 0) {
            for (i = 0; i < DIAG_LOG_ENTRY_COUNT; i++) {
                kept += of_kind[i] > 2u ? 2u : of_kind[i];
                earlier += of_kind[i] > 2u ? of_kind[i] - 2u : 0u;
            }
            older = kept > DIAG_LOG_LINES ? kept - DIAG_LOG_LINES : 0u;
        }
    }
    diag_addf(d, 0, "  (%u line(s) shown. Left out: %u older line(s); %u earlier line(s) of a kind shown only twice; "
                    "%u line(s) that name a program; %u line(s) of no listed kind)", emitted, older, earlier, named, unlisted);
}
