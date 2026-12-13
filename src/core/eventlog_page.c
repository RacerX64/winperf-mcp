/*
 * eventlog_page.c - one page of an event group's messages, folded, and its cursor
 * (eventlog_page.h; Phase 12 item 1). Pure: no Windows calls, tests/test_eventlog_page.c.
 *
 * Messages come from other software: each is masked (SIDs, then device instance IDs) and cleaned
 * before anything else sees it, as eventlog_msgs.c did until Phase 12. The fold key is the whole cleaned text
 * before the 1 000-character cut (batch 1, F5): two messages that differ only after the cut stay
 * apart.
 */
#include "core/eventlog_page.h"

#include <stdio.h>
#include <string.h>

/* A cursor is stale when the first event below its record is newer than the record was, by more
 * than this. Records only rise, so that happens when the log was cleared (numbering starts again)
 * between pages. M2 (build\p12-batch2.md) saw no time rise while records fell, in 10 groups and
 * about 6 900 events; 60 s allows for an event written a little late without hiding a clear. */
#define EV_CURSOR_SLACK_S 60u

#define FILETIME_PER_S 10000000u

size_t ev_message_row_chars(const char *text) /* moved from eventlog_msgs.c (Phase 10 item 6b) */
{
    size_t n = EV_MSG_ROW_OVERHEAD;
    if (text == NULL) return n;
    for (; *text != '\0'; text++) n += (*text == '"' || *text == '\\') ? 2u : 1u;
    return n;
}

static uint64_t fnv64(const char *s)
{
    uint64_t h = 14695981039346656037ull;
    for (; *s != '\0'; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ull;
    }
    return h;
}

uint32_t ev_provider_hash(const char *provider)
{
    uint32_t h = 2166136261u;
    for (; *provider != '\0'; provider++) {
        unsigned char c = (unsigned char)*provider;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32u);
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

static size_t digits(uint64_t v)
{
    size_t n = 1;
    while (v >= 10u) {
        v /= 10u;
        n++;
    }
    return n;
}

void ev_page_init(ev_page *p, arena *a, bool fold, uint32_t max_rows, uint32_t max_format)
{
    memset(p, 0, sizeof *p);
    p->arena = a;
    p->fold = fold;
    p->max_rows = max_rows < 1u ? 1u : max_rows > EV_PAGE_MAX_ROWS ? EV_PAGE_MAX_ROWS : max_rows;
    p->max_format = max_format;
    arena_init(&p->scratch, EV_PAGE_SCRATCH_CAP);
}

void ev_page_close(ev_page *p)
{
    arena_free(&p->scratch);
}

arena *ev_page_scratch(ev_page *p)
{
    arena_free(&p->scratch); /* the previous event's buffers; the arena is empty and reusable */
    return &p->scratch;
}

void ev_page_continue(ev_page *p, uint64_t before_record, uint64_t seen_before, uint64_t cursor_time_s)
{
    p->before_record = before_record;
    p->seen_before = seen_before;
    p->cursor_time_s = cursor_time_s;
}

size_t ev_page_row_chars(const ev_page_row *r)
{
    return ev_message_row_chars(r->text) + EV_PAGE_COUNT_CHARS + digits(r->count) +
           (r->count > 1u ? EV_PAGE_FIRST_UTC_CHARS : 0u);
}

bool ev_page_has_next(const ev_page *p)
{
    return p->more && !p->stale && p->covered > 0u;
}

static void end_page(ev_page *p)
{
    p->done = true;
    p->more = true; /* the event that ended it is still to be read */
}

bool ev_page_take(ev_page *p, uint64_t record_id, uint64_t time_filetime)
{
    if (p->last_record != 0u) { /* measured for M2: the order the reader relies on */
        if (record_id >= p->last_record) p->order_breaks++;
        if (time_filetime > p->last_time) {
            p->time_rises++;
            if (time_filetime - p->last_time > p->max_time_rise_100ns) {
                p->max_time_rise_100ns = time_filetime - p->last_time;
            }
        }
    }
    p->last_record = record_id;
    p->last_time = time_filetime;
    p->total++;
    if (p->total == 1u) p->first_record = record_id;
    if (p->done) {
        p->more = true;
        return false;
    }
    if (p->total == 1u && p->before_record != 0u &&
        time_filetime / FILETIME_PER_S > p->cursor_time_s + EV_CURSOR_SLACK_S) {
        p->stale = true; /* newer than the cursor's own record: the log was cleared */
        p->done = true;
        return false;
    }
    if (p->max_format != 0u && p->formatted >= p->max_format) {
        end_page(p); /* the cap (P5); the first event is always taken, as max_format >= 1 */
        return false;
    }
    p->formatted++;
    return true;
}

static bool same_text(const char *a, const char *b)
{
    if (a == NULL || b == NULL) return a == b;
    return strcmp(a, b) == 0;
}

/* Fold the event into row r, or end the page when the row's growth does not fit. */
static void fold_into(ev_page *p, ev_page_row *r, uint64_t record_id, uint64_t time_filetime)
{
    size_t grow = digits((uint64_t)r->count + 1u) - digits(r->count) +
                  (r->count == 1u ? EV_PAGE_FIRST_UTC_CHARS : 0u);
    if (p->used_chars + grow > EV_MSG_BUDGET_CHARS) {
        end_page(p);
        return;
    }
    r->count++;
    if (time_filetime < r->first_filetime) r->first_filetime = time_filetime;
    if (time_filetime > r->time_filetime) r->time_filetime = time_filetime;
    p->used_chars += grow;
    p->covered++;
    p->oldest_record = record_id;
    p->oldest_time = time_filetime;
}

wp_status ev_page_add(ev_page *p, uint64_t record_id, uint64_t time_filetime, uint8_t level_raw,
                      const char *utf8, size_t len)
{
    ev_severity sev = ev_severity_of(level_raw);
    char cut_buf[EV_MSG_MAX_BYTES];           /* about 4 KiB: copied to the call's arena only for a new row */
    char *cut = NULL;
    bool truncated = false;
    uint64_t hash = 0;
    ev_page_row *r;
    size_t i, chars;

    if (p->done) return WP_OK;
    if (utf8 != NULL) {
        char *masked = arena_alloc(&p->scratch, len + 1u);
        char *full;
        size_t n;
        if (masked == NULL) return WP_ERR_NOMEM;
        memcpy(masked, utf8, len);
        masked[len] = '\0';
        n = ev_mask_message(masked, len, p->names, p->mask_stats);
        /* Cleaning never lengthens text, so n + 1 bytes hold the whole of it (no cut). */
        full = arena_alloc(&p->scratch, n + 1u);
        if (full == NULL) return WP_ERR_NOMEM;
        cut = cut_buf;
        (void)ev_message_clean(full, n + 1u, masked, n, SIZE_MAX);
        hash = fnv64(full);
        truncated = ev_message_clean(cut, EV_MSG_MAX_BYTES, full, strlen(full), EV_MSG_MAX_CHARS);
    }
    if (p->fold) {
        for (i = 0; i < p->shown; i++) {
            r = &p->rows[i];
            if (r->severity == sev && r->hash == hash && r->truncated == truncated && same_text(r->text, cut)) {
                fold_into(p, r, record_id, time_filetime);
                return WP_OK;
            }
        }
    }
    if (p->shown >= p->max_rows || p->shown >= EV_PAGE_MAX_ROWS) {
        end_page(p);
        return WP_OK;
    }
    r = &p->rows[p->shown];
    memset(r, 0, sizeof *r);
    r->time_filetime = r->first_filetime = time_filetime;
    r->count = 1;
    r->severity = sev;
    r->text = cut; /* still the scratch copy: measured first, kept only if it fits */
    r->truncated = truncated;
    r->hash = hash;
    chars = ev_page_row_chars(r);
    if (p->shown > 0u && p->used_chars + chars > EV_MSG_BUDGET_CHARS) {
        memset(r, 0, sizeof *r);
        end_page(p); /* not kept; the first row always is (progress) */
        return WP_OK;
    }
    if (cut != NULL) { /* the row keeps its text: from the scratch buffer into the call's arena */
        size_t n = strlen(cut) + 1u;
        char *kept = arena_alloc(p->arena, n);
        if (kept == NULL) return WP_ERR_NOMEM;
        memcpy(kept, cut, n);
        r->text = kept;
    }
    p->shown++;
    p->used_chars += chars;
    p->covered++;
    p->oldest_record = record_id;
    p->oldest_time = time_filetime;
    return WP_OK;
}

/* ---- the cursor -------------------------------------------------------------------------- */

bool ev_cursor_format(char *buf, size_t cap, const ev_cursor *c)
{
    int n = snprintf(buf, cap, "v1.%u.%u.%08x.%llu.%llu.%llu", (unsigned)c->log, (unsigned)c->event_id,
                     (unsigned)c->provider_hash, (unsigned long long)c->record, (unsigned long long)c->seen,
                     (unsigned long long)c->time_s);
    return n > 0 && (size_t)n < cap;
}

/* A decimal number at s[*i] up to the next '.' or the end: digits only, no leading zero
 * (except "0" itself), at most 19 digits, value <= max. */
static bool parse_dec(const char *s, size_t len, size_t *i, uint64_t max, uint64_t *out)
{
    size_t start = *i;
    uint64_t v = 0;
    while (*i < len && s[*i] != '.') {
        char ch = s[*i];
        if (ch < '0' || ch > '9' || *i - start >= 19u) return false;
        v = v * 10u + (uint64_t)(ch - '0');
        (*i)++;
    }
    if (*i == start || (s[start] == '0' && *i - start > 1u) || v > max) return false;
    *out = v;
    return true;
}

static bool parse_dot(const char *s, size_t len, size_t *i)
{
    if (*i >= len || s[*i] != '.') return false;
    (*i)++;
    return true;
}

bool ev_cursor_parse(const char *s, size_t len, ev_cursor *out)
{
    const uint64_t big = 9223372036854775807ull; /* 2^63 - 1 */
    ev_cursor c;
    uint64_t log = 0, id = 0, hash = 0;
    size_t i = 3, k;

    if (s == NULL || len < 3u || len >= EV_CURSOR_MAX || memcmp(s, "v1.", 3) != 0) return false;
    if (!parse_dec(s, len, &i, EV_LOG_COUNT - 1u, &log) || !parse_dot(s, len, &i) ||
        !parse_dec(s, len, &i, 65535u, &id) || !parse_dot(s, len, &i)) {
        return false;
    }
    for (k = 0; k < 8u; k++, i++) { /* exactly eight lower-case hex digits */
        char ch = i < len ? s[i] : '\0';
        if (ch >= '0' && ch <= '9') hash = hash * 16u + (uint64_t)(ch - '0');
        else if (ch >= 'a' && ch <= 'f') hash = hash * 16u + (uint64_t)(ch - 'a' + 10);
        else return false;
    }
    memset(&c, 0, sizeof c);
    if (!parse_dot(s, len, &i) || !parse_dec(s, len, &i, big, &c.record) || !parse_dot(s, len, &i) ||
        !parse_dec(s, len, &i, big, &c.seen) || !parse_dot(s, len, &i) ||
        !parse_dec(s, len, &i, big, &c.time_s) || i != len || c.record == 0u || c.seen == 0u) {
        return false;
    }
    c.log = (ev_log)log;
    c.event_id = (uint32_t)id;
    c.provider_hash = (uint32_t)hash;
    *out = c;
    return true;
}
