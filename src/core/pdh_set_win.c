/*
 * pdh_set_win.c - pdh_set.h on top of pdh.dll (docs/COLLECTOR_NOTES.md section 4).
 */
#include "core/pdh_set.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <string.h>

#include "core/pdh_status.h"
#include "core/text.h"

/* The pure table in pdh_status.h must use the SDK's values (pdhmsg.h). PDH_STATUS is a
 * LONG, so each value is cast to the same unsigned type before comparing. */
#define WP_SAME(ours, sdk) _Static_assert((ours) == (uint32_t)(sdk), #sdk)
WP_SAME(WP_PDH_CSTATUS_VALID_DATA, PDH_CSTATUS_VALID_DATA);
WP_SAME(WP_PDH_CSTATUS_NEW_DATA, PDH_CSTATUS_NEW_DATA);
WP_SAME(WP_PDH_CSTATUS_NO_MACHINE, PDH_CSTATUS_NO_MACHINE);
WP_SAME(WP_PDH_CSTATUS_NO_INSTANCE, PDH_CSTATUS_NO_INSTANCE);
WP_SAME(WP_PDH_CSTATUS_ITEM_NOT_VALIDATED, PDH_CSTATUS_ITEM_NOT_VALIDATED);
WP_SAME(WP_PDH_NO_DATA, PDH_NO_DATA);
WP_SAME(WP_PDH_CALC_NEGATIVE_DENOMINATOR, PDH_CALC_NEGATIVE_DENOMINATOR);
WP_SAME(WP_PDH_CALC_NEGATIVE_TIMEBASE, PDH_CALC_NEGATIVE_TIMEBASE);
WP_SAME(WP_PDH_CALC_NEGATIVE_VALUE, PDH_CALC_NEGATIVE_VALUE);
WP_SAME(WP_PDH_CSTATUS_NO_OBJECT, PDH_CSTATUS_NO_OBJECT);
WP_SAME(WP_PDH_CSTATUS_NO_COUNTER, PDH_CSTATUS_NO_COUNTER);
WP_SAME(WP_PDH_CSTATUS_INVALID_DATA, PDH_CSTATUS_INVALID_DATA);
WP_SAME(WP_PDH_CSTATUS_NO_COUNTERNAME, PDH_CSTATUS_NO_COUNTERNAME);
WP_SAME(WP_PDH_CSTATUS_BAD_COUNTERNAME, PDH_CSTATUS_BAD_COUNTERNAME);
#undef WP_SAME

#define PDH_SET_MAX 32u

/* PDH_FMT_NOCAP100: without it PDH clamps values above 100 to 100, and some percentages
 * (processor performance under turbo boost) are legitimately higher. */
#define WP_PDH_FORMAT (PDH_FMT_DOUBLE | PDH_FMT_NOCAP100)

struct pdh_set {
    PDH_HQUERY query;
    size_t count;
    const char *const *paths;
    PDH_HCOUNTER counters[PDH_SET_MAX];
    PDH_STATUS add_status[PDH_SET_MAX];
    bool is_array[PDH_SET_MAX];
};

static bool value_ok(PDH_STATUS cstatus)
{
    return cstatus == PDH_CSTATUS_VALID_DATA || cstatus == PDH_CSTATUS_NEW_DATA;
}

/* UTF-8 path -> UTF-16 in arena memory. */
static wchar_t *to_wide(arena *a, const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w;
    if (n <= 0) {
        return NULL;
    }
    w = arena_alloc(a, (size_t)n * sizeof(wchar_t));
    if (w == NULL || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) != n) {
        return NULL;
    }
    return w;
}

/* Copy an instance name, cut to the item's size. Returns true if it was cut.
 *
 * At most PDH_INSTANCE_MAX - 1 UTF-16 units are converted (with an explicit length, so
 * WideCharToMultiByte writes no terminating zero). One UTF-16 unit becomes at most 3
 * bytes of UTF-8 (a surrogate pair, 2 units, becomes 4), so the buffer always fits and the
 * call cannot fail for lack of room, which is what used to turn a long name into "". A pair
 * split by the cut becomes U+FFFD. */
static bool copy_instance(char *dst, size_t cap, const wchar_t *name)
{
    char utf8[PDH_INSTANCE_MAX * 3];
    size_t wlen = name != NULL ? wcslen(name) : 0;
    bool cut = wlen > PDH_INSTANCE_MAX - 1u;
    int n = 0;
    if (cut) {
        wlen = PDH_INSTANCE_MAX - 1u;
    }
    if (wlen > 0) {
        n = WideCharToMultiByte(CP_UTF8, 0, name, (int)wlen, utf8, (int)sizeof utf8, NULL, NULL);
    }
    return text_sanitize(dst, cap, utf8, n > 0 ? (size_t)n : 0u, cap - 1u) || cut;
}

wp_status pdh_set_open(arena *a, const char *const *paths, size_t count, pdh_set **out)
{
    pdh_set *s;
    size_t i;

    *out = NULL;
    if (count == 0 || count > PDH_SET_MAX) {
        return WP_ERR_INVALID;
    }
    s = arena_alloc(a, sizeof *s);
    if (s == NULL) {
        return WP_ERR_NOMEM;
    }
    if (PdhOpenQueryW(NULL, 0, &s->query) != ERROR_SUCCESS) {
        return WP_ERR_IO;
    }
    s->count = count;
    s->paths = paths;
    for (i = 0; i < count; i++) {
        wchar_t *w = to_wide(a, paths[i]);
        s->is_array[i] = strstr(paths[i], "(*)") != NULL;
        s->add_status[i] = w != NULL ? PdhAddEnglishCounterW(s->query, w, 0, &s->counters[i])
                                     : (PDH_STATUS)PDH_INVALID_ARGUMENT;
    }
    *out = s;
    return WP_OK;
}

wp_status pdh_set_collect(pdh_set *s, uint64_t *qpc, uint64_t *filetime)
{
    LARGE_INTEGER q0, q1;
    FILETIME now;
    PDH_STATUS st;

    GetSystemTimePreciseAsFileTime(&now);
    QueryPerformanceCounter(&q0);
    st = PdhCollectQueryData(s->query);
    QueryPerformanceCounter(&q1);
    if (qpc != NULL) {
        *qpc = (uint64_t)q0.QuadPart + (uint64_t)(q1.QuadPart - q0.QuadPart) / 2u;
    }
    if (filetime != NULL) {
        *filetime = ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
    }
    /* PDH_NO_DATA: the query has no counter that could be added. Not fatal: every
     * counter will then report its own add status. */
    return st == ERROR_SUCCESS || st == (PDH_STATUS)PDH_NO_DATA ? WP_OK : WP_ERR_IO;
}

/* Read a counter with "(*)": one item per instance. */
static PDH_STATUS read_array(PDH_HCOUNTER c, arena *a, pdh_result *r)
{
    DWORD size = 0;
    DWORD n = 0;
    PDH_FMT_COUNTERVALUE_ITEM_W *buf;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(c, WP_PDH_FORMAT, &size, &n, NULL);
    DWORD i;

    if (st != (PDH_STATUS)PDH_MORE_DATA) {
        return st == ERROR_SUCCESS ? (PDH_STATUS)PDH_NO_DATA : st; /* no instances at all */
    }
    buf = arena_alloc(a, size);
    if (buf == NULL) {
        return (PDH_STATUS)PDH_MEMORY_ALLOCATION_FAILURE;
    }
    st = PdhGetFormattedCounterArrayW(c, WP_PDH_FORMAT, &size, &n, buf);
    if (st != ERROR_SUCCESS) {
        return st;
    }
    r->items = arena_alloc(a, (n > 0 ? n : 1u) * sizeof r->items[0]);
    if (r->items == NULL) {
        return (PDH_STATUS)PDH_MEMORY_ALLOCATION_FAILURE;
    }
    for (i = 0; i < n; i++) {
        r->items[i].instance_cut = copy_instance(r->items[i].instance, sizeof r->items[i].instance, buf[i].szName);
        r->items[i].valid = value_ok(buf[i].FmtValue.CStatus);
        r->items[i].cstatus = (uint32_t)buf[i].FmtValue.CStatus;
        r->items[i].value = r->items[i].valid ? buf[i].FmtValue.doubleValue : 0.0;
    }
    r->count = n;
    return ERROR_SUCCESS;
}

/* Read a counter without instances: one item, instance "". */
static PDH_STATUS read_single(PDH_HCOUNTER c, arena *a, pdh_result *r)
{
    PDH_FMT_COUNTERVALUE v;
    DWORD type = 0;
    PDH_STATUS st = PdhGetFormattedCounterValue(c, WP_PDH_FORMAT, &type, &v);
    if (st != ERROR_SUCCESS) {
        return st;
    }
    r->items = arena_alloc(a, sizeof r->items[0]);
    if (r->items == NULL) {
        return (PDH_STATUS)PDH_MEMORY_ALLOCATION_FAILURE;
    }
    r->items[0].valid = value_ok(v.CStatus);
    r->items[0].cstatus = (uint32_t)v.CStatus;
    r->items[0].value = r->items[0].valid ? v.doubleValue : 0.0;
    r->count = 1;
    return ERROR_SUCCESS;
}

wp_status pdh_set_read(pdh_set *s, arena *a, pdh_result *results)
{
    size_t i;
    for (i = 0; i < s->count; i++) {
        pdh_result *r = &results[i];
        PDH_STATUS st;
        memset(r, 0, sizeof *r);
        r->path = s->paths[i];
        if (s->add_status[i] != ERROR_SUCCESS) {
            r->pdh_status = (uint32_t)s->add_status[i];
            continue;
        }
        st = s->is_array[i] ? read_array(s->counters[i], a, r) : read_single(s->counters[i], a, r);
        if (st == (PDH_STATUS)PDH_MEMORY_ALLOCATION_FAILURE) {
            return WP_ERR_NOMEM;
        }
        r->ok = st == ERROR_SUCCESS;
        r->pdh_status = (uint32_t)st;
    }
    return WP_OK;
}

void pdh_set_close(pdh_set *s)
{
    if (s != NULL) {
        (void)PdhCloseQuery(s->query);
    }
}
