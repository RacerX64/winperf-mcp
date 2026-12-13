/*
 * powerlog_win.c - read the System log's power events with the Windows Event Log API (powerlog.h;
 * Phase 12 item 2). The same API and rights as eventlog_win.c: the System log is read unelevated
 * and in the service already (recent_events), so nothing new is asked of Windows.
 */
#include "core/powerlog.h"

#include <windows.h>
#include <winevt.h>

#include <string.h>

#define BATCH 16u /* events asked of Windows at a time: it scans the log until it has them (M4) */
#define SCAN_MAX 20000u /* events returned by the query (ids match) before the read stops */

/* The values rendered from each event, named by path (EvtCreateRenderContext, the documented way).
 * A field the event does not have comes back as EvtVarTypeNull. */
enum { V_PROVIDER, V_EVENT_ID, V_TIME, V_RECORD, V_START, V_WAKE, V_TARGET, V_EFFECTIVE, V_COUNT };
static const wchar_t *const value_paths[V_COUNT] = {
    L"Event/System/Provider/@Name",
    L"Event/System/EventID",
    L"Event/System/TimeCreated/@SystemTime",
    L"Event/System/EventRecordID",
    L"Event/EventData/Data[@Name='StartTime']",
    L"Event/EventData/Data[@Name='WakeTime']",
    L"Event/EventData/Data[@Name='TargetState']",
    L"Event/EventData/Data[@Name='EffectiveState']",
};

static bool variant_uint(const EVT_VARIANT *v, uint64_t *out)
{
    switch (v->Type) {
    case EvtVarTypeByte: *out = v->ByteVal; return true;
    case EvtVarTypeUInt16: *out = v->UInt16Val; return true;
    case EvtVarTypeUInt32: *out = v->UInt32Val; return true;
    case EvtVarTypeHexInt32: *out = v->UInt32Val; return true;
    case EvtVarTypeUInt64: *out = v->UInt64Val; return true;
    case EvtVarTypeHexInt64: *out = v->UInt64Val; return true;
    default: return false;
    }
}

/* A time value as FILETIME; 0 when the field is absent or of another type. */
static uint64_t variant_ft(const EVT_VARIANT *v)
{
    if (v->Type == EvtVarTypeFileTime) return v->FileTimeVal;
    if (v->Type == EvtVarTypeSysTime && v->SysTimeVal != NULL) {
        FILETIME ft;
        if (SystemTimeToFileTime(v->SysTimeVal, &ft)) return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    }
    return 0;
}

static int32_t variant_state(const EVT_VARIANT *v)
{
    uint64_t x = 0;
    return variant_uint(v, &x) && x <= 7u ? (int32_t)x : -1; /* SYSTEM_POWER_STATE is 0-7 */
}

/* Which of the three events this is; 0 for any other provider using the same id. */
static pl_source source_of(const wchar_t *provider, uint64_t id)
{
    if (id == 12u && wcscmp(provider, L"Microsoft-Windows-Kernel-General") == 0) return PL_OS_STARTED;
    if (id == 42u && wcscmp(provider, L"Microsoft-Windows-Kernel-Power") == 0) return PL_POWER_ENTRY;
    if (id == 1u && wcscmp(provider, L"Microsoft-Windows-Power-Troubleshooter") == 0) return PL_WAKE;
    return (pl_source)0;
}

/* The log's oldest event (as eventlog_win.c's read_reach). 0 for an empty log or a failure. */
static uint64_t oldest_time(EVT_HANDLE ctx)
{
    EVT_HANDLE results = EvtQuery(NULL, L"System", L"*", EvtQueryChannelPath | EvtQueryForwardDirection);
    EVT_HANDLE ev = NULL;
    ULONGLONG values[512];
    DWORD got = 0, used = 0, props = 0;
    uint64_t t = 0;
    if (results == NULL) return 0;
    if (EvtNext(results, 1, &ev, 5000, 0, &got) && got == 1u) {
        const EVT_VARIANT *v = (const EVT_VARIANT *)values;
        if (EvtRender(ctx, ev, EvtRenderEventValues, sizeof values, values, &used, &props) && props == V_COUNT) {
            t = variant_ft(&v[V_TIME]);
        }
        (void)EvtClose(ev);
    }
    (void)EvtClose(results);
    return t;
}

/* Microseconds on the steady clock, for the measured fields (M4). */
static uint64_t us_now(void)
{
    LARGE_INTEGER f, c;
    if (!QueryPerformanceFrequency(&f) || !QueryPerformanceCounter(&c) || f.QuadPart <= 0) return 0;
    return (uint64_t)(c.QuadPart / f.QuadPart) * 1000000u + (uint64_t)(c.QuadPart % f.QuadPart) * 1000000u / (uint64_t)f.QuadPart;
}

wp_status pl_read(uint64_t ms_back, uint64_t stop_at_start_ft, pl_event *out, size_t cap, pl_read_result *res)
{
    uint64_t t_ctx = us_now();
    EVT_HANDLE ctx = EvtCreateRenderContext(V_COUNT, (LPCWSTR *)value_paths, EvtRenderContextValues);
    uint64_t t_mark;
    bool first_next = true;
    EVT_HANDLE results;
    wchar_t xpath[256];
    /* EVT_VARIANTs plus the strings they point to; ULONGLONG so the variants are 8-byte aligned. */
    ULONGLONG values[512];
    size_t i;
    bool stop = false;

    memset(res, 0, sizeof *res);
    res->context_us = us_now() - t_ctx;
    if (ctx == NULL) {
        res->error = GetLastError();
        return WP_ERR_IO;
    }
    t_mark = us_now();
    res->log_oldest_ft = oldest_time(ctx);
    res->oldest_us = us_now() - t_mark;
    (void)_snwprintf_s(xpath, sizeof xpath / sizeof xpath[0], _TRUNCATE, pl_xpath_format, (unsigned long long)ms_back);
    t_mark = us_now();
    results = EvtQuery(NULL, L"System", xpath, EvtQueryChannelPath | EvtQueryReverseDirection);
    res->query_us = us_now() - t_mark;
    if (results == NULL) {
        res->error = GetLastError();
        (void)EvtClose(ctx);
        return WP_OK; /* reported by the caller (degraded[]), not a failure of the whole call */
    }
    while (!stop) {
        EVT_HANDLE batch[BATCH];
        DWORD got = 0, k;
        BOOL next_ok;
        DWORD next_err;
        t_mark = us_now();
        next_ok = EvtNext(results, BATCH, batch, 5000, 0, &got);
        next_err = next_ok ? 0u : GetLastError(); /* read before anything else can change it */
        res->next_us += us_now() - t_mark;
        if (first_next) {
            res->first_next_us = us_now() - t_mark;
            first_next = false;
        }
        if (!next_ok) {
            if (next_err != ERROR_NO_MORE_ITEMS) res->error = next_err;
            break;
        }
        for (k = 0; k < got; k++) {
            const EVT_VARIANT *v = (const EVT_VARIANT *)values;
            DWORD used = 0, props = 0;
            uint64_t id = 0, record = 0;
            pl_source src;
            BOOL rendered = FALSE;
            if (!stop) {
                t_mark = us_now();
                rendered = EvtRender(ctx, batch[k], EvtRenderEventValues, sizeof values, values, &used, &props);
                res->render_us += us_now() - t_mark;
            }
            if (rendered && props == V_COUNT && v[V_PROVIDER].Type == EvtVarTypeString && variant_uint(&v[V_EVENT_ID], &id) &&
                variant_uint(&v[V_RECORD], &record)) {
                res->scanned++;
                src = source_of(v[V_PROVIDER].StringVal, id);
                if (src != (pl_source)0) {
                    if (res->count >= cap) {
                        res->hit_cap = true;
                        stop = true;
                    } else {
                        pl_event *e = &out[res->count++];
                        memset(e, 0, sizeof *e);
                        e->source = src;
                        e->record_id = record;
                        e->time_ft = variant_ft(&v[V_TIME]);
                        /* StartTime for a start, WakeTime for a wake; a power entry has neither */
                        e->data_time_ft = src == PL_OS_STARTED ? variant_ft(&v[V_START])
                                          : src == PL_WAKE     ? variant_ft(&v[V_WAKE])
                                                               : 0u;
                        e->target = src == PL_OS_STARTED ? -1 : variant_state(&v[V_TARGET]);
                        e->effective = src == PL_OS_STARTED ? -1 : variant_state(&v[V_EFFECTIVE]);
                        if (stop_at_start_ft != 0u && src == PL_OS_STARTED && e->data_time_ft != 0u &&
                            e->data_time_ft <= stop_at_start_ft + PL_START_SLACK_100NS) {
                            stop = true; /* the session's own start: nothing older is needed */
                        }
                    }
                }
                if (res->scanned >= SCAN_MAX) {
                    res->hit_cap = true;
                    stop = true;
                }
            }
            t_mark = us_now();
            (void)EvtClose(batch[k]);
            res->close_us += us_now() - t_mark;
        }
    }
    t_mark = us_now();
    (void)EvtClose(results);
    res->close_us += us_now() - t_mark;
    (void)EvtClose(ctx);
    for (i = 0; i < res->count / 2u; i++) { /* read newest first; the rule wants oldest first */
        pl_event t = out[i];
        out[i] = out[res->count - 1u - i];
        out[res->count - 1u - i] = t;
    }
    return WP_OK;
}

void pl_clocks(uint64_t *tick_ms, uint64_t *unbiased_100ns, uint64_t *now_ft)
{
    ULONGLONG u = 0;
    FILETIME ft;
    *tick_ms = GetTickCount64();
    *unbiased_100ns = QueryUnbiasedInterruptTime(&u) ? u : 0u;
    GetSystemTimePreciseAsFileTime(&ft);
    *now_ft = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}
