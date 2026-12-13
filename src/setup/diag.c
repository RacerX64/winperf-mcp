/*
 * diag.c - the text of the diagnostics file (diag.h). Pure: no Windows call here; the facts
 * arrive as text or as a tool's answer, and every line leaves through diag_add.
 */
#include "setup/diag.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- the two masks of this file's own (steps 3 and 4 in diag.h) ------------------------------ */

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

/* A character that belongs to a word: a letter or digit, or any byte of a non-ASCII character
 * (so "Zoë" is one word and a name is never found inside another word). */
static bool is_word(char c)
{
    unsigned char u = (unsigned char)c;
    return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || u >= 0x80u;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

/* Replaces each whole-word occurrence of `w` (any letter case) in s[0..len) with '*'. */
static size_t mask_one_word(char *s, size_t len, const char *w)
{
    size_t wl = strlen(w), i = 0, k;
    if (wl == 0) return len;
    while (i + wl <= len) {
        bool same = (i == 0 || !is_word(s[i - 1]) || !is_word(w[0])) &&
                    (i + wl == len || !is_word(s[i + wl]) || !is_word(w[wl - 1]));
        for (k = 0; same && k < wl; k++) same = lower(s[i + k]) == lower(w[k]);
        if (!same) {
            i++;
            continue;
        }
        s[i] = '*';
        memmove(s + i + 1, s + i + wl, len - (i + wl)); /* memmove: the two ranges overlap */
        len -= wl - 1;
        i++;
    }
    return len;
}

size_t diag_mask_words(char *s, size_t len, const diag_names *names)
{
    size_t i;
    if (names == NULL) return len;
    for (i = 0; i < DIAG_WORDS; i++) len = mask_one_word(s, len, names->word[i]);
    for (i = 0; i < EV_NAME_COUNT; i++) len = mask_one_word(s, len, names->pc.name[i]);
    return len;
}

/* The length of an IPv4 address starting at s[i], or 0: four groups of one to three digits,
 * each at most 255, with no digit glued to either end. More dotted groups may follow
 * ("10.0.0.5.3389", an address and a port): the first four are still an address. */
static size_t ipv4_at(const char *s, size_t len, size_t i)
{
    size_t p = i;
    int group;
    if (i > 0 && is_digit(s[i - 1])) return 0;
    for (group = 0; group < 4; group++) {
        unsigned value = 0;
        size_t digits = 0;
        while (p < len && is_digit(s[p]) && digits < 4) {
            value = value * 10u + (unsigned)(s[p] - '0');
            p++;
            digits++;
        }
        if (digits == 0 || digits > 3 || value > 255u) return 0;
        if (group < 3) {
            if (p >= len || s[p] != '.') return 0;
            p++;
        }
    }
    if (p < len && is_digit(s[p])) return 0;
    return p - i;
}

size_t diag_mask_ipv4(char *s, size_t len)
{
    static const char star[] = "*.*.*.*"; /* 7 bytes: the shortest address, 1.1.1.1, is 7 too */
    size_t i = 0;
    while (i < len) {
        size_t n = ipv4_at(s, len, i);
        if (n == 0) {
            i++;
            continue;
        }
        memcpy(s + i, star, sizeof star - 1);
        memmove(s + i + sizeof star - 1, s + i + n, len - (i + n));
        len -= n - (sizeof star - 1);
        i += sizeof star - 1;
    }
    return len;
}

/* ---- the file -------------------------------------------------------------------------------- */

void diag_begin(diag_out *d, char *buf, size_t cap, const diag_names *names)
{
    size_t first = sizeof DIAG_FIRST_LINE - 1;
    d->buf = buf;
    d->cap = cap > DIAG_CAP ? DIAG_CAP : cap;
    d->len = 0;
    d->cut = false;
    d->left_out = 0;
    d->names = names;
    if (d->cap < first + 1 + DIAG_END_ROOM) { /* no room for the first line: an empty file */
        d->cap = 0;
        d->cut = true;
        return;
    }
    /* The first line is fixed text, written as it is: it must read the same on every PC. */
    memcpy(d->buf, DIAG_FIRST_LINE, first);
    d->len = first;
    d->buf[d->len++] = '\n';
}

void diag_add(diag_out *d, unsigned flags, const char *text)
{
    char line[DIAG_LINE_MAX + 1];
    size_t n = 0, i;
    if (d->cut) {
        d->left_out++;
        return;
    }
    while (n < DIAG_LINE_MAX && text[n] != '\0') n++;
    if (text[n] != '\0') { /* cut: not in the middle of a UTF-8 character */
        while (n > 0 && ((unsigned char)text[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(line, text, n);
    line[n] = '\0';
    n = ev_mask_text(line, n, d->names != NULL ? &d->names->pc : NULL, NULL);
    n = diag_mask_words(line, n, d->names);
    if ((flags & DIAG_KEEP_DOTTED) == 0) {
        n = diag_mask_ipv4(line, n);
        /* again: "alice10.0.0.1" was one word until the address became "*.*.*.*" (found by
         * tests/fuzz/fuzz_diag.c) */
        n = diag_mask_words(line, n, d->names);
    }
    for (i = 0; i < n; i++) { /* after the masks: a tab is still a separator to them */
        unsigned char c = (unsigned char)line[i];
        if (c < 0x20u || c == 0x7Fu) line[i] = '?';
    }
    if (d->len + n + 1 + DIAG_END_ROOM > d->cap) {
        d->cut = true;
        d->left_out++;
        return;
    }
    memcpy(d->buf + d->len, line, n);
    d->len += n;
    d->buf[d->len++] = '\n';
}

void diag_addf(diag_out *d, unsigned flags, WP_FORMAT_STRING const char *fmt, ...)
{
    char text[DIAG_LINE_MAX + 1];
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(text, sizeof text, fmt, args); /* never writes past the size given */
    va_end(args);
    diag_add(d, flags, text);
}

size_t diag_end(diag_out *d)
{
    if (d->cut && d->cap - d->len >= DIAG_END_ROOM) {
        int n = snprintf(d->buf + d->len, DIAG_END_ROOM, "[cut here: this file is limited to %u KiB; %u later line(s) were left out]\n",
                         (unsigned)(DIAG_CAP / 1024u), d->left_out);
        if (n > 0 && (size_t)n < DIAG_END_ROOM) d->len += (size_t)n;
    }
    return d->len;
}

/* ---- facts from a tool's answer ---------------------------------------------------------------- */

/* The text of obj[key], or `other` when it is absent or not text. */
static const char *text_of(yyjson_mut_val *obj, const char *key, const char *other)
{
    yyjson_mut_val *v = yyjson_mut_is_obj(obj) ? yyjson_mut_obj_get(obj, key) : NULL;
    return yyjson_mut_is_str(v) ? yyjson_mut_get_str(v) : other;
}

static bool flag_of(yyjson_mut_val *obj, const char *key)
{
    yyjson_mut_val *v = yyjson_mut_is_obj(obj) ? yyjson_mut_obj_get(obj, key) : NULL;
    return yyjson_mut_is_bool(v) && yyjson_mut_get_bool(v);
}

static unsigned long long number_of(yyjson_mut_val *obj, const char *key)
{
    yyjson_mut_val *v = yyjson_mut_is_obj(obj) ? yyjson_mut_obj_get(obj, key) : NULL;
    return yyjson_mut_is_uint(v) ? (unsigned long long)yyjson_mut_get_uint(v) : 0u;
}

void diag_server_facts(diag_out *d, yyjson_mut_val *data)
{
    yyjson_mut_val *server = yyjson_mut_is_obj(data) ? yyjson_mut_obj_get(data, "server") : NULL;
    yyjson_mut_val *process = yyjson_mut_is_obj(data) ? yyjson_mut_obj_get(data, "process") : NULL;
    yyjson_mut_val *service = yyjson_mut_is_obj(data) ? yyjson_mut_obj_get(data, "service") : NULL;
    yyjson_mut_val *pev = yyjson_mut_is_obj(service) ? yyjson_mut_obj_get(service, "process_events") : NULL;
    const char *mine = text_of(server, "build_id", "");
    const char *theirs = text_of(service, "build_id", "");
    const char *state = text_of(service, "state", "not reported");

    diag_add(d, 0, "");
    diag_add(d, 0, "This program");
    if (!yyjson_mut_is_obj(server)) {
        diag_add(d, 0, "  not reported (server_info gave no answer)");
        return;
    }
    diag_addf(d, DIAG_KEEP_DOTTED, "  version %s, build id %s, %s build, %s, %s%s", text_of(server, "version", "?"),
              mine[0] != '\0' ? mine : "?", text_of(server, "build", "?"), text_of(server, "compiler", "?"),
              text_of(server, "arch", "?"), flag_of(server, "asan") ? ", AddressSanitizer" : "");
    diag_addf(d, 0, "  this command ran %s", flag_of(process, "elevated") ? "elevated (as administrator)" : "not elevated");

    diag_add(d, 0, "");
    diag_add(d, 0, "The background service");
    diag_addf(d, 0, "  state: %s", state);
    if (!yyjson_mut_is_obj(service)) return;
    if (theirs[0] != '\0') {
        bool same = strcmp(mine, theirs) == 0;
        diag_addf(d, DIAG_KEEP_DOTTED, "  version %s, build id %s: %s", text_of(service, "version", "?"), theirs,
                  same ? "the same build as this program"
                       : "NOT the same build as this program, so calls run in this program and history is unavailable");
    }
    if (number_of(service, "win_error") != 0u) diag_addf(d, 0, "  Windows error %llu", number_of(service, "win_error"));
    {
        yyjson_mut_val *wr = yyjson_mut_obj_get(service, "token_write_restricted"); /* D14, as the service found it */
        diag_addf(d, 0, "  token write-restricted: %s", !yyjson_mut_is_bool(wr) ? "not reported" : yyjson_mut_get_bool(wr) ? "yes" : "NO");
    }
    if (yyjson_mut_is_obj(pev)) {
        diag_addf(d, 0, "  process events: %s", text_of(pev, "state", "not reported"));
        if (text_of(pev, "failed_step", "")[0] != '\0') {
            diag_addf(d, 0, "  process events failed at: %s (Windows error %llu)", text_of(pev, "failed_step", ""),
                      number_of(pev, "win_error"));
        }
    } else {
        diag_add(d, 0, "  process events: not reported");
    }
}

#define DIAG_REASONS_MAX 12u

void diag_tool(diag_out *d, const char *name, bool handled, bool is_error, const char *error_text, yyjson_mut_val *result,
               uint64_t wall_ms)
{
    yyjson_mut_val *degraded, *row;
    size_t idx, max, count;
    if (!handled) {
        diag_addf(d, 0, "  %s: did not run: %s", name, error_text != NULL ? error_text : "an internal error");
        return;
    }
    if (is_error || !yyjson_mut_is_obj(result)) {
        diag_addf(d, 0, "  %s: failed after %llu ms: %s", name, (unsigned long long)wall_ms,
                  error_text != NULL && error_text[0] != '\0' ? error_text : "no answer");
        return;
    }
    degraded = yyjson_mut_obj_get(result, "degraded");
    count = yyjson_mut_is_arr(degraded) ? yyjson_mut_arr_size(degraded) : 0;
    diag_addf(d, 0, "  %s: ran in %llu ms, %s, %u degraded reason(s)%s", name, (unsigned long long)wall_ms,
              flag_of(result, "via_service") ? "answered by the service" : "answered by this program", (unsigned)count,
              flag_of(result, "truncated") ? ", answer truncated" : "");
    if (count == 0) return;
    yyjson_mut_arr_foreach(degraded, idx, max, row) {
        yyjson_mut_val *fields = yyjson_mut_is_obj(row) ? yyjson_mut_obj_get(row, "fields") : NULL;
        if (idx >= DIAG_REASONS_MAX) {
            diag_addf(d, 0, "      (%u more reason(s) not listed)", (unsigned)(count - idx));
            break;
        }
        diag_addf(d, 0, "      degraded: %s (%u field(s))", text_of(row, "reason", "no reason given"),
                  (unsigned)(yyjson_mut_is_arr(fields) ? yyjson_mut_arr_size(fields) : 0));
    }
}

/* ---- registrations ---------------------------------------------------------------------------- */

void diag_clients(diag_out *d, const reg_record *r)
{
    int i;
    diag_add(d, 0, "");
    diag_add(d, 0, "AI apps this program registered itself with (names only)");
    for (i = 0; i < REG_CLIENT_COUNT; i++) {
        /* Only "present" is read: the record's paths and command never reach this file. */
        diag_addf(d, 0, "  %s: %s", reg_client_of((reg_client_id)i)->shown,
                  r != NULL && r->e[i].present ? "registered" : "not registered by this program");
    }
    if (r == NULL) diag_add(d, 0, "  (this program's record could not be read)");
}
