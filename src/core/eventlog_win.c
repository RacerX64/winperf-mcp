/*
 * eventlog_win.c - read recent events with the Windows Event Log API (wevtapi).
 * Sources and rules: docs/COLLECTOR_NOTES.md section 5.
 */
#include "core/eventlog.h"

#include <windows.h>
#include <winevt.h>

#include <stdio.h>
#include <string.h>

#include "core/eventlog_page.h"
#include "core/text.h"

#define BATCH 64u
#define MSG_CACHE 32u    /* publisher metadata handles kept open during one read */

/* The values we need, named by path (the documented way: one value per path, in this
 * order). EventRecordID since Phase 12 item 1: a page continues below a record. */
enum { V_PROVIDER, V_EVENT_ID, V_LEVEL, V_TIME, V_RECORD, V_COUNT };
static const wchar_t *const value_paths[V_COUNT] = {
    L"Event/System/Provider/@Name",
    L"Event/System/EventID",
    L"Event/System/Level",
    L"Event/System/TimeCreated/@SystemTime",
    L"Event/System/EventRecordID",
};

/* Microseconds on the steady clock, to time message formatting for the developer dump (M2). */
static uint64_t steady_us(void)
{
    LARGE_INTEGER f, c;
    if (!QueryPerformanceFrequency(&f) || !QueryPerformanceCounter(&c) || f.QuadPart <= 0) return 0;
    return (uint64_t)(c.QuadPart / f.QuadPart) * 1000000u +
           (uint64_t)(c.QuadPart % f.QuadPart) * 1000000u / (uint64_t)f.QuadPart;
}

static const wchar_t *const log_paths[EV_LOG_COUNT] = {L"System", L"Application", L"Setup"};

/* Publisher metadata is needed to format a message and is slow to open, so the handles
 * for recently seen providers are kept for the duration of one ev_read call. */
typedef struct pub_cache {
    wchar_t name[MSG_CACHE][EV_PROVIDER_MAX];
    EVT_HANDLE handle[MSG_CACHE];   /* NULL: opening failed (remembered, not retried) */
    size_t count;
} pub_cache;

/* An integer of any width out of a variant; false if it is not an integer. */
static bool variant_uint(const EVT_VARIANT *v, uint64_t *out)
{
    switch (v->Type) {
    case EvtVarTypeByte: *out = v->ByteVal; return true;
    case EvtVarTypeUInt16: *out = v->UInt16Val; return true;
    case EvtVarTypeUInt32: *out = v->UInt32Val; return true;
    case EvtVarTypeUInt64: *out = v->UInt64Val; return true;
    default: return false;
    }
}

/* Append to buf at *used (never past cap; _TRUNCATE cuts, and the caller's buffer is sized). */
static void put(wchar_t *buf, size_t cap, size_t *used, const wchar_t *fmt, unsigned long long v)
{
    int n;
    if (*used >= cap) return;
    n = _snwprintf_s(buf + *used, cap - *used, _TRUNCATE, fmt, v);
    if (n > 0) *used += (size_t)n;
}

static void put_text(wchar_t *buf, size_t cap, size_t *used, const wchar_t *text)
{
    int n;
    if (*used >= cap) return;
    n = _snwprintf_s(buf + *used, cap - *used, _TRUNCATE, L"%ls", text);
    if (n > 0) *used += (size_t)n;
}

/*
 * The XPath filter: a page's record bound (Phase 12 item 1), event ids (Phase 10 item 6c),
 * severity and age, built from numbers only (no caller text: DESIGN.md section 7; the cursor is
 * parsed into numbers first, eventlog_page.c). Uses the forms "EventRecordID < n",
 * "(EventID=19 or EventID=20)", "(Level=1 or Level=2 ...)" and
 * "TimeCreated[timediff(@SystemTime) <= ms]".
 */
static void build_xpath(wchar_t *buf, size_t cap, const ev_query *q)
{
    unsigned long long ms = (unsigned long long)q->minutes_back * 60000ull;
    size_t used = 0, i;
    unsigned level;
    buf[0] = L'\0';
    put_text(buf, cap, &used, L"*[System[");
    if (q->page != NULL && q->page->before_record != 0u) {
        put(buf, cap, &used, L"EventRecordID < %llu and ", q->page->before_record);
    }
    for (i = 0; i < q->event_id_count && i < EV_MAX_EVENT_IDS; i++) {
        put(buf, cap, &used, i == 0 ? L"(EventID=%llu" : L" or EventID=%llu", q->event_ids[i]);
    }
    if (i > 0) put_text(buf, cap, &used, L") and ");
    if (q->severity < EV_INFO) { /* info and worse: every level, no condition */
        for (level = 1; level <= (unsigned)q->severity; level++) {
            put(buf, cap, &used, level == 1 ? L"(Level=%llu" : L" or Level=%llu", level);
        }
        put_text(buf, cap, &used, L") and ");
    }
    put(buf, cap, &used, L"TimeCreated[timediff(@SystemTime) <= %llu]]]", ms);
}

/* *kept: the handle belongs to the cache (closed at the end of ev_read), or to the caller, who
 * closes it after one use. Phase 12 item 3 fix: this used to be judged from the cache's fill
 * before the lookup, so with the cache full a cached provider's handle was closed after one use
 * (and again at the end), and later messages of that provider could not be formatted. Found by
 * --dump masks, which formats every event of 30 days. */
static EVT_HANDLE publisher(pub_cache *c, const wchar_t *name, bool *kept)
{
    size_t i;
    *kept = true;
    for (i = 0; i < c->count; i++) {
        if (wcscmp(c->name[i], name) == 0) {
            return c->handle[i];
        }
    }
    if (c->count >= MSG_CACHE) {
        *kept = false;
        return EvtOpenPublisherMetadata(NULL, name, NULL, 0, 0); /* caller closes */
    }
    (void)wcsncpy_s(c->name[c->count], EV_PROVIDER_MAX, name, _TRUNCATE);
    c->handle[c->count] = EvtOpenPublisherMetadata(NULL, name, NULL, 0, 0);
    return c->handle[c->count++];
}

/* The event's message as UTF-8 (in `scratch`), *len its bytes; NULL when it cannot be formatted. */
static char *format_message(EVT_HANDLE event, const wchar_t *provider, pub_cache *cache, arena *scratch, size_t *len)
{
    bool cached = true;
    EVT_HANDLE meta = publisher(cache, provider, &cached);
    DWORD used = 0;
    wchar_t *wbuf = NULL;
    char *utf8 = NULL, *out = NULL;
    int n = 0;

    if (meta != NULL &&
        !EvtFormatMessage(meta, event, 0, 0, NULL, EvtFormatMessageEvent, 0, NULL, &used) &&
        GetLastError() == ERROR_INSUFFICIENT_BUFFER && used > 0 && used < 1u << 20) {
        /* `used` is in characters (documented for EvtFormatMessage). */
        wbuf = arena_alloc(scratch, (size_t)used * sizeof(wchar_t));
        if (wbuf != NULL &&
            EvtFormatMessage(meta, event, 0, 0, NULL, EvtFormatMessageEvent, used, wbuf, &used)) {
            n = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, NULL, 0, NULL, NULL);
            utf8 = n > 0 ? arena_alloc(scratch, (size_t)n) : NULL;
            if (utf8 != NULL && WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, utf8, n, NULL, NULL) == n) {
                out = utf8;
                *len = (size_t)n - 1u;
            }
        }
    }
    if (!cached && meta != NULL) {
        (void)EvtClose(meta);
    }
    return out;
}

/* Format the event's message and give it to the grouper. Failures leave it NULL. */
static wp_status attach_message(ev_grouper *g, size_t group, EVT_HANDLE event,
                                const wchar_t *provider, pub_cache *cache, arena *scratch)
{
    size_t len = 0;
    char *utf8 = format_message(event, provider, cache, scratch, &len);
    g->groups[group].message_attempted = true;
    return utf8 != NULL ? ev_grouper_set_message(g, group, utf8, len) : WP_OK;
}

/* The oldest event a log holds (Phase 10 item 6c, log_reach): one event, read forward. */
static void read_reach(ev_log log, EVT_HANDLE ctx, ev_log_result *res)
{
    EVT_HANDLE results = EvtQuery(NULL, log_paths[log], L"*", EvtQueryChannelPath | EvtQueryForwardDirection);
    EVT_HANDLE ev = NULL;
    ULONGLONG values[256];
    DWORD got = 0, used = 0, props = 0;
    if (results == NULL) {
        res->reach_error = GetLastError();
        return;
    }
    if (!EvtNext(results, 1, &ev, 5000, 0, &got)) {
        DWORD err = GetLastError();
        if (err == ERROR_NO_MORE_ITEMS) res->reach_read = true; /* an empty log */
        else res->reach_error = err;
    } else {
        const EVT_VARIANT *v = (const EVT_VARIANT *)values;
        if (EvtRender(ctx, ev, EvtRenderEventValues, sizeof values, values, &used, &props) && props == V_COUNT &&
            v[V_TIME].Type == EvtVarTypeFileTime) {
            res->reach_read = true;
            res->oldest_filetime = v[V_TIME].FileTimeVal;
        } else {
            res->reach_error = GetLastError();
        }
        (void)EvtClose(ev);
    }
    (void)EvtClose(results);
}

static wp_status read_one_log(ev_log log, const ev_query *q, ev_grouper *g, ev_log_result *res,
                              EVT_HANDLE ctx, pub_cache *cache, arena *each_scratch)
{
    wchar_t xpath[512];
    EVT_HANDLE results;
    /* EVT_VARIANTs plus the provider string they point to. ULONGLONG elements, because an
     * EVT_VARIANT must be 8-byte aligned and a plain byte array need not be. */
    ULONGLONG values[256];
    wp_status st = WP_OK;

    build_xpath(xpath, sizeof xpath / sizeof xpath[0], q);
    res->queried = true;
    results = EvtQuery(NULL, log_paths[log], xpath, EvtQueryChannelPath | EvtQueryReverseDirection);
    if (results == NULL) {
        res->error = GetLastError();
        return WP_OK; /* reported per log (degraded[]), not a failure of the whole read */
    }
    res->ok = true;
    for (;;) {
        EVT_HANDLE batch[BATCH];
        DWORD got = 0;
        DWORD i;
        if (!EvtNext(results, BATCH, batch, 5000, 0, &got)) {
            DWORD err = GetLastError();
            if (err != ERROR_NO_MORE_ITEMS) {
                res->ok = false;
                res->error = err;
            }
            break;
        }
        for (i = 0; i < got; i++) {
            const EVT_VARIANT *v = (const EVT_VARIANT *)values;
            DWORD used = 0, props = 0;
            uint64_t id = 0, level = 0, record = 0;
            ev_record r;
            long gi = -1;
            bool is_new = false;

            if (st != WP_OK) {
                /* an earlier failure: just close the remaining handles */
            } else if (res->scanned >= q->max_events_per_log) {
                res->hit_limit = true;
            } else if (EvtRender(ctx, batch[i], EvtRenderEventValues, sizeof values, values, &used, &props) &&
                props == V_COUNT && v[V_PROVIDER].Type == EvtVarTypeString &&
                v[V_TIME].Type == EvtVarTypeFileTime && variant_uint(&v[V_EVENT_ID], &id) &&
                variant_uint(&v[V_LEVEL], &level)) {
                char name[EV_PROVIDER_MAX * 3];
                int nb = WideCharToMultiByte(CP_UTF8, 0, v[V_PROVIDER].StringVal, -1, name,
                                             (int)sizeof name, NULL, NULL);
                memset(&r, 0, sizeof r);
                r.log = log;
                (void)text_sanitize(r.provider, sizeof r.provider, name, nb > 0 ? (size_t)nb - 1u : 0u,
                                    sizeof r.provider - 1u);
                r.event_id = (uint32_t)(id & 0xFFFFu);
                r.level_raw = (uint8_t)(level > 255u ? 255u : level);
                r.time_filetime = v[V_TIME].FileTimeVal;
                r.record_id = variant_uint(&v[V_RECORD], &record) ? record : 0u; /* 0: unknown */
                res->scanned++;
                st = ev_grouper_add(g, &r, &gi, &is_new);
                if (st == WP_OK && is_new && gi >= 0) {
                    st = attach_message(g, (size_t)gi, batch[i], v[V_PROVIDER].StringVal, cache, g->arena);
                }
                if (st == WP_OK && gi >= 0 && q->page != NULL &&
                    ev_page_take(q->page, r.record_id, r.time_filetime)) { /* Phase 12: one page */
                    size_t len = 0;
                    uint64_t t0 = steady_us();
                    char *utf8 = format_message(batch[i], v[V_PROVIDER].StringVal, cache,
                                                ev_page_scratch(q->page), &len); /* emptied each event */
                    q->page->format_us += steady_us() - t0;
                    st = ev_page_add(q->page, r.record_id, r.time_filetime, r.level_raw, utf8, len);
                }
                if (st == WP_OK && q->each != NULL) { /* Phase 12 item 3: the dump's oracle */
                    size_t len = 0;
                    char *utf8;
                    arena_free(each_scratch); /* the previous event's text */
                    utf8 = format_message(batch[i], v[V_PROVIDER].StringVal, cache, each_scratch, &len);
                    q->each(q->each_ctx, &r, g->names, utf8, len);
                }
            } else {
                res->unreadable++; /* could not be rendered: counted, never guessed at */
            }
            (void)EvtClose(batch[i]);
        }
        if (st != WP_OK || res->hit_limit) {
            break;
        }
    }
    (void)EvtClose(results);
    return st;
}

/* This PC's NetBIOS name, DNS host name and fully qualified name, for the account mask (Phase 12
 * item 3, A1) and the name mask (Phase 12a item 1, A5). A "wide string" (wchar_t, UTF-16) is how
 * Windows hands back text; names that are not plain ASCII are left empty rather than converted,
 * since the masks compare bytes. Reading a name is a local call: nothing is sent. */
void ev_this_pc_names(ev_names *out)
{
    static const COMPUTER_NAME_FORMAT kinds[EV_NAME_COUNT] = {ComputerNameNetBIOS, ComputerNameDnsHostname,
                                                              ComputerNameDnsFullyQualified};
    size_t k, i;
    memset(out, 0, sizeof *out);
    for (k = 0; k < EV_NAME_COUNT; k++) {
        wchar_t w[EV_NAME_MAX];
        DWORD n = EV_NAME_MAX;
        if (!GetComputerNameExW(kinds[k], w, &n) || n == 0u || n >= EV_NAME_MAX) continue;
        for (i = 0; i < n && w[i] > 0x20 && w[i] < 0x7f; i++) out->name[k][i] = (char)w[i];
        if (i < n) memset(out->name[k], 0, EV_NAME_MAX);
    }
    /* The fully qualified name equals the host name on a PC with no DNS suffix: kept once. */
    for (i = 0; i < EV_NAME_MAX; i++) {
        char a = out->name[1][i], b = out->name[2][i];
        if ((a | 0x20) != (b | 0x20) && a != b) break;
        if (a == '\0') {
            memset(out->name[2], 0, EV_NAME_MAX);
            break;
        }
    }
}

wp_status ev_read(const ev_query *q, ev_grouper *g, ev_log_result results[EV_LOG_COUNT],
                  uint64_t *query_filetime)
{
    EVT_HANDLE ctx = EvtCreateRenderContext(V_COUNT, (LPCWSTR *)value_paths, EvtRenderContextValues);
    pub_cache cache;
    FILETIME now;
    arena each_scratch;
    ev_names names; /* lives until ev_read returns: the grouper and page point at it only meanwhile */
    wp_status st = WP_OK;
    size_t i;

    memset(results, 0, EV_LOG_COUNT * sizeof results[0]);
    GetSystemTimePreciseAsFileTime(&now);
    *query_filetime = ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
    if (ctx == NULL) {
        return WP_ERR_IO;
    }
    memset(&cache, 0, sizeof cache);
    ev_this_pc_names(&names);
    arena_init(&each_scratch, 8u * 1024u * 1024u); /* takes no memory unless q->each is set */
    g->names = &names;
    if (q->page != NULL) q->page->names = &names;
    for (i = 0; i < EV_LOG_COUNT && st == WP_OK; i++) {
        if (q->logs[i]) {
            st = read_one_log((ev_log)i, q, g, &results[i], ctx, &cache, &each_scratch);
            read_reach((ev_log)i, ctx, &results[i]);
        }
    }
    for (i = 0; i < cache.count; i++) {
        if (cache.handle[i] != NULL) {
            (void)EvtClose(cache.handle[i]);
        }
    }
    (void)EvtClose(ctx);
    arena_free(&each_scratch);
    g->names = NULL;
    if (q->page != NULL) q->page->names = NULL;
    return st;
}
