/*
 * dump_procevents.c - `--dump procevents` (Phase 7 Step 0, build\p7-design.md section 4).
 *
 * Runs the Kernel-Process real-time session for `seconds`, under its own name
 * (winperf-mcp-procevents-dump-<pid>, so it never touches the service's session, design 2.1),
 * and reports:
 *   - the session: every Win32 code, the buffers Windows actually gave it;
 *   - each (event id, version) seen, with the layout TDH reports (dump_procevents_agg.c);
 *   - events lost, read every 10 s and at stop;
 *   - the delivery delay (event timestamp to callback);
 *   - the consumer thread's cost per event: with TDH parsing of every property (ceiling) and
 *     without it (floor); the offset parser of design 2.2 will lie between the two;
 *   - the resolution of the FILETIME properties (CreateTime, ExitTime).
 * Needs an elevated terminal. If the session cannot start, the output says where and why.
 *
 * Ctrl+C, Ctrl+Break or closing the window ends the run early and still stops the session
 * (`interrupted: true` in the output). Before 2026-11-30 a dump stopped that way left its session
 * running until reboot (one was found: winperf-mcp-procevents-dump-34100).
 *
 * Arguments:
 *   seconds      600  10-3600   how long to listen
 *   buffer_kb    8    1-1024    BufferSize
 *   min_buffers  0    0-1024    MinimumBuffers (0: two per logical processor)
 *   max_buffers  0    0-2048    MaximumBuffers (0: min_buffers + 16)
 *   shared       0    0-1       EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING
 *   tdh          1    0-1       parse every property with TDH (the cost ceiling)
 *   independent  1    0-1       EVENT_TRACE_INDEPENDENT_SESSION_MODE: another session's failure to
 *                               take an event does not drop it from ours. Default on since
 *                               2026-11-30: without it, 91-94 % were lost under a build, with it 0
 *                               (COLLECTOR_NOTES 20); 0 repeats the old behaviour for comparison
 *   priority     0    0-3       the consumer thread: 0 normal, 1 above normal, 2 highest,
 *                               3 time critical (all within the normal priority class)
 *   query_s      10   1-60      how often the session's counters are read; each reading is kept
 *                               (`series`), so losses can be lined up with the load
 */
#include "cli/dump_procevents.h"

#include <string.h>

#include "cli/dump.h"
#include "core/cost_stats.h"
#include "core/platform.h"
#include "core/sampler_sys.h"

const char *const procevents_keys[] = {"seconds", "buffer_kb", "min_buffers", "max_buffers", "shared", "tdh", "query_s",
                                       "priority", "independent"};
const size_t procevents_key_count = sizeof procevents_keys / sizeof procevents_keys[0];

#define PER_EVENT_CAP 262144u /* about 11 events/s for an hour; more are counted, not kept */
#define SERIES_CAP 3600u

/*
 * Ctrl+C: Windows calls the handler on a new thread and passes no context, so the one thing it
 * shares with the run is this event, set by the handler and waited on by `listen` (a file-level
 * variable for that reason only; the service's `the_runtime` is the same pattern). Returning
 * TRUE tells Windows the signal is handled, so the process is not ended before the session is
 * stopped. For a closed window Windows allows a few seconds (Learn, HandlerRoutine), enough to
 * stop the session; the output may then not be written.
 */
static HANDLE stop_requested;

static BOOL WINAPI on_console_signal(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (stop_requested != NULL) {
            (void)SetEvent(stop_requested);
            if (type == CTRL_CLOSE_EVENT) {
                Sleep(3000); /* the window is closing: give `listen` time to stop the session */
            }
            return TRUE;
        }
    }
    return FALSE;
}
#define STOP_WAIT_MS 10000u
#define CALIBRATE_US 200000u
#define TIMER_PAIRS 10000u

/* Cycles counted per microsecond of a busy loop on this thread (as dump_sampler.c). */
static double calibrate(void)
{
    uint64_t s = platform_steady_us();
    uint64_t c = sampler_thread_cycles();
    uint64_t e;
    do {
        e = platform_steady_us();
    } while (e - s < CALIBRATE_US);
    return (double)(sampler_thread_cycles() - c) / (double)(e - s);
}

/* What one sampler_thread_cycles() call costs, in cycles: the TDH section pays two. */
static double timer_cycles(void)
{
    uint64_t c0 = sampler_thread_cycles();
    uint32_t i;
    for (i = 0; i < TIMER_PAIRS; i++) {
        (void)sampler_thread_cycles();
    }
    return (double)(sampler_thread_cycles() - c0) / (double)(TIMER_PAIRS + 1u);
}

/* "winperf-mcp-procevents-dump-" followed by this process's id, in decimal. */
static void dump_session_name(wchar_t *out, size_t cap)
{
    wchar_t digits[16];
    size_t n = 0, len = wcslen(PROCEV_NAME_DUMP_PREFIX);
    uint32_t pid = platform_pid();
    do {
        digits[n++] = (wchar_t)(L'0' + pid % 10u);
        pid /= 10u;
    } while (pid != 0 && n < 15u);
    memcpy(out, PROCEV_NAME_DUMP_PREFIX, len * sizeof(wchar_t));
    while (n > 0 && len + 1u < cap) {
        out[len++] = digits[--n];
    }
    out[len] = L'\0';
}

/* One reading of the session's counters, and the events delivered by then. */
typedef struct sample {
    uint32_t t_s;
    uint64_t delivered;
    procev_counts c;
} sample;

/* What the queries saw while the session ran. */
typedef struct watch {
    bool interrupted;         /* Ctrl+C ended the run early */
    uint32_t query_ms;
    sample *series;           /* every reading, at most SERIES_CAP */
    uint32_t series_n;
    uint32_t queries, failed;
    procev_counts max;        /* the largest of each counter */
    uint32_t free_min;
    uint32_t first_loss_s;    /* seconds into the run when a loss was first seen (0: never) */
} watch;

static void watch_note(watch *w, const procev_counts *c, uint32_t at_s)
{
#define KEEP_MAX(f) if (c->f > w->max.f) w->max.f = c->f
    KEEP_MAX(number_of_buffers);
    KEEP_MAX(events_lost);
    KEEP_MAX(realtime_buffers_lost);
    KEEP_MAX(log_buffers_lost);
    KEEP_MAX(buffers_written);
#undef KEEP_MAX
    if (w->queries == 0 || c->free_buffers < w->free_min) {
        w->free_min = c->free_buffers;
    }
    if (w->first_loss_s == 0 && (c->events_lost != 0 || c->realtime_buffers_lost != 0)) {
        w->first_loss_s = at_s;
    }
    w->max.buffer_kb = c->buffer_kb;
    w->max.minimum_buffers = c->minimum_buffers;
    w->max.maximum_buffers = c->maximum_buffers;
}

static void listen(procev_session *s, pev_agg *a, uint32_t seconds, watch *w)
{
    uint64_t start = platform_steady_us(), end = start + (uint64_t)seconds * 1000000u;
    for (;;) {
        uint64_t now = platform_steady_us();
        procev_counts c;
        if (now >= end) {
            return;
        }
        if (WaitForSingleObject(stop_requested, (DWORD)((end - now) / 1000u < w->query_ms ? (end - now) / 1000u : w->query_ms)) ==
            WAIT_OBJECT_0) {
            w->interrupted = true;
            return;
        }
        memset(&c, 0, sizeof c);
        if (procev_query(s, &c)) {
            uint32_t t_s = (uint32_t)((platform_steady_us() - start) / 1000000u);
            watch_note(w, &c, t_s);
            w->queries++;
            if (w->series_n < SERIES_CAP) {
                sample *x = &w->series[w->series_n++];
                x->t_s = t_s;
                x->delivered = (uint64_t)InterlockedCompareExchange64(&a->delivered, 0, 0); /* an atomic read */
                x->c = c;
            }
        } else {
            w->failed++;
        }
    }
}

/* ---- JSON ------------------------------------------------------------------------------ */

static yyjson_mut_val *counts_json(dump_ctx *ctx, const procev_counts *c)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "buffer_kb", c->buffer_kb) ||
        !yyjson_mut_obj_add_uint(doc, o, "minimum_buffers", c->minimum_buffers) ||
        !yyjson_mut_obj_add_uint(doc, o, "maximum_buffers", c->maximum_buffers) ||
        !yyjson_mut_obj_add_uint(doc, o, "number_of_buffers", c->number_of_buffers) ||
        !yyjson_mut_obj_add_uint(doc, o, "free_buffers", c->free_buffers) ||
        !yyjson_mut_obj_add_uint(doc, o, "events_lost", c->events_lost) ||
        !yyjson_mut_obj_add_uint(doc, o, "buffers_written", c->buffers_written) ||
        !yyjson_mut_obj_add_uint(doc, o, "log_buffers_lost", c->log_buffers_lost) ||
        !yyjson_mut_obj_add_uint(doc, o, "realtime_buffers_lost", c->realtime_buffers_lost)) {
        return NULL;
    }
    return o;
}

/* A Win32 code, or null when the step was never reached. */
static bool add_code(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint32_t code)
{
    return code == PROCEV_NOT_REACHED ? yyjson_mut_obj_add_null(doc, o, key) : yyjson_mut_obj_add_uint(doc, o, key, code);
}

/* The readings as rows of [t_s, delivered, events_lost, realtime_buffers_lost, number_of_buffers,
 * free_buffers, buffers_written]: compact, one row per reading. */
static bool add_series(dump_ctx *ctx, const watch *w)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *rows = yyjson_mut_arr(doc);
    uint32_t i;
    if (rows == NULL) {
        return false;
    }
    for (i = 0; i < w->series_n; i++) {
        const sample *x = &w->series[i];
        yyjson_mut_val *r = yyjson_mut_arr(doc);
        if (r == NULL || !yyjson_mut_arr_add_uint(doc, r, x->t_s) || !yyjson_mut_arr_add_uint(doc, r, x->delivered) ||
            !yyjson_mut_arr_add_uint(doc, r, x->c.events_lost) || !yyjson_mut_arr_add_uint(doc, r, x->c.realtime_buffers_lost) ||
            !yyjson_mut_arr_add_uint(doc, r, x->c.number_of_buffers) || !yyjson_mut_arr_add_uint(doc, r, x->c.free_buffers) ||
            !yyjson_mut_arr_add_uint(doc, r, x->c.buffers_written) || !yyjson_mut_arr_append(rows, r)) {
            return false;
        }
    }
    return yyjson_mut_obj_add_str(doc, ctx->root, "series_columns",
                                  "t_s delivered events_lost realtime_buffers_lost number_of_buffers free_buffers buffers_written") &&
           yyjson_mut_obj_add_val(doc, ctx->root, "series", rows);
}

static bool add_session(dump_ctx *ctx, const procev_session *s, const procev_config *cfg, const watch *w)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *codes = yyjson_mut_obj(doc), *req = yyjson_mut_obj(doc);
    char name[PROCEV_NAME_MAX * 3u];
    const GUID *g = &procev_provider_guid;
    char guid[40];
    static const char hex[] = "0123456789abcdef";
    size_t i, n = 0;
    uint8_t b[16];

    /* The GUID as text, from its parts (no sprintf: DESIGN.md section 9). */
    b[0] = (uint8_t)(g->Data1 >> 24); b[1] = (uint8_t)(g->Data1 >> 16);
    b[2] = (uint8_t)(g->Data1 >> 8); b[3] = (uint8_t)g->Data1;
    b[4] = (uint8_t)(g->Data2 >> 8); b[5] = (uint8_t)g->Data2;
    b[6] = (uint8_t)(g->Data3 >> 8); b[7] = (uint8_t)g->Data3;
    memcpy(b + 8, g->Data4, 8);
    for (i = 0; i < 16u; i++) {
        if (i == 4u || i == 6u || i == 8u || i == 10u) guid[n++] = '-';
        guid[n++] = hex[b[i] >> 4];
        guid[n++] = hex[b[i] & 15u];
    }
    guid[n] = '\0';
    if (WideCharToMultiByte(CP_UTF8, 0, s->name, -1, name, (int)sizeof name, NULL, NULL) <= 0) name[0] = '\0';

    return o != NULL && codes != NULL && req != NULL &&
           yyjson_mut_obj_add_strcpy(doc, o, "name", name) &&
           yyjson_mut_obj_add_strcpy(doc, o, "provider_guid", guid) &&
           yyjson_mut_obj_add_uint(doc, o, "keyword", PROCEV_KEYWORD_PROCESS) &&
           yyjson_mut_obj_add_uint(doc, o, "level", PROCEV_LEVEL) &&
           yyjson_mut_obj_add_uint(doc, req, "buffer_kb", cfg->buffer_kb) &&
           yyjson_mut_obj_add_uint(doc, req, "min_buffers", cfg->min_buffers) &&
           yyjson_mut_obj_add_uint(doc, req, "max_buffers", cfg->max_buffers) &&
           yyjson_mut_obj_add_uint(doc, req, "flush_s", cfg->flush_s) &&
           yyjson_mut_obj_add_bool(doc, req, "shared_buffers", cfg->shared_buffers) &&
           yyjson_mut_obj_add_int(doc, req, "thread_priority", cfg->thread_priority) &&
           yyjson_mut_obj_add_bool(doc, req, "independent_session", cfg->independent) &&
           yyjson_mut_obj_add_val(doc, o, "requested", req) &&
           add_code(doc, codes, "start", s->codes.start) &&
           yyjson_mut_obj_add_bool(doc, codes, "leftover_found", s->codes.leftover_found) &&
           add_code(doc, codes, "leftover_stop", s->codes.leftover_stop) &&
           add_code(doc, codes, "enable", s->codes.enable) &&
           add_code(doc, codes, "open", s->codes.open) &&
           add_code(doc, codes, "thread", s->codes.thread) &&
           add_code(doc, codes, "priority", s->codes.priority) &&
           add_code(doc, codes, "process_trace", s->codes.process_trace) &&
           add_code(doc, codes, "query", s->codes.query) &&
           add_code(doc, codes, "stop", s->codes.stop) &&
           add_code(doc, codes, "close", s->codes.close) &&
           yyjson_mut_obj_add_bool(doc, codes, "thread_timed_out", s->codes.thread_timed_out) &&
           yyjson_mut_obj_add_val(doc, o, "codes", codes) &&
           yyjson_mut_obj_add_bool(doc, o, "interrupted", w->interrupted) &&
           yyjson_mut_obj_add_uint(doc, o, "queries", w->queries) &&
           yyjson_mut_obj_add_uint(doc, o, "queries_failed", w->failed) &&
           yyjson_mut_obj_add_uint(doc, o, "free_buffers_min", w->free_min) &&
           yyjson_mut_obj_add_uint(doc, o, "first_loss_after_s", w->first_loss_s) &&
           yyjson_mut_obj_add_val(doc, o, "during_run_max", counts_json(ctx, &w->max)) &&
           yyjson_mut_obj_add_val(doc, o, "at_stop", counts_json(ctx, &s->final_counts)) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "session", o);
}

wp_status dump_procevents(dump_ctx *ctx)
{
    static const int priorities[] = {THREAD_PRIORITY_NORMAL, THREAD_PRIORITY_ABOVE_NORMAL, THREAD_PRIORITY_HIGHEST,
                                     THREAD_PRIORITY_TIME_CRITICAL};
    uint32_t seconds, buffer_kb, min_buffers, max_buffers, shared, tdh, query_s, priority, independent;
    wchar_t name[PROCEV_NAME_MAX];
    procev_config cfg;
    procev_session *s;
    pev_agg *a;
    watch w;
    double per_us0, per_us1, timer_cyc;
    uint64_t cpu0, cpu1;
    wp_status st;

    if ((st = dump_arg_uint(ctx, "seconds", 600, 10, 3600, &seconds)) != WP_OK ||
        (st = dump_arg_uint(ctx, "buffer_kb", 8, 1, 1024, &buffer_kb)) != WP_OK ||
        (st = dump_arg_uint(ctx, "min_buffers", 0, 0, 1024, &min_buffers)) != WP_OK ||
        (st = dump_arg_uint(ctx, "max_buffers", 0, 0, 2048, &max_buffers)) != WP_OK ||
        (st = dump_arg_uint(ctx, "shared", 0, 0, 1, &shared)) != WP_OK ||
        (st = dump_arg_uint(ctx, "tdh", 1, 0, 1, &tdh)) != WP_OK ||
        (st = dump_arg_uint(ctx, "query_s", 10, 1, 60, &query_s)) != WP_OK ||
        (st = dump_arg_uint(ctx, "priority", 0, 0, 3, &priority)) != WP_OK ||
        (st = dump_arg_uint(ctx, "independent", 1, 0, 1, &independent)) != WP_OK) {
        return st;
    }
    if (min_buffers == 0) {
        min_buffers = 2u * GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    }
    if (max_buffers == 0 || max_buffers < min_buffers) {
        max_buffers = min_buffers + 16u;
    }
    s = arena_alloc(ctx->arena, sizeof *s);
    a = arena_alloc(ctx->arena, sizeof *a);
    if (s == NULL || a == NULL) {
        return WP_ERR_NOMEM;
    }
    a->tdh = tdh != 0;
    {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f); /* Learn: always succeeds on Windows XP and later */
        a->qpc_frequency = (uint64_t)f.QuadPart;
    }
    a->delay_cap = a->tdh_cap = PER_EVENT_CAP;
    a->delay_us = arena_alloc(ctx->arena, PER_EVENT_CAP * sizeof a->delay_us[0]);
    a->tdh_cycles = arena_alloc(ctx->arena, PER_EVENT_CAP * sizeof a->tdh_cycles[0]);
    if (a->delay_us == NULL || a->tdh_cycles == NULL) {
        return WP_ERR_NOMEM;
    }

    dump_session_name(name, PROCEV_NAME_MAX);
    memset(&cfg, 0, sizeof cfg);
    cfg.name = name;
    cfg.buffer_kb = buffer_kb;
    cfg.min_buffers = min_buffers;
    cfg.max_buffers = max_buffers;
    cfg.flush_s = 1u;
    cfg.shared_buffers = shared != 0;
    cfg.stop_leftover = true; /* only this exact name, which carries our own pid */
    cfg.thread_priority = priorities[priority];
    cfg.independent = independent != 0;
    memset(&w, 0, sizeof w);
    w.query_ms = query_s * 1000u;
    w.series = arena_alloc(ctx->arena, SERIES_CAP * sizeof w.series[0]);
    if (w.series == NULL) {
        return WP_ERR_NOMEM;
    }

    stop_requested = CreateEventW(NULL, TRUE, FALSE, NULL); /* manual reset: stays set */
    if (stop_requested == NULL || !SetConsoleCtrlHandler(on_console_signal, TRUE)) {
        return WP_ERR_IO;
    }
    timer_cyc = timer_cycles();
    per_us0 = calibrate();
    cpu0 = platform_process_cpu_us();
    if (procev_start(s, &cfg, pev_on_event, a) == WP_OK) {
        listen(s, a, seconds, &w);
        procev_stop(s, STOP_WAIT_MS);
    }
    (void)SetConsoleCtrlHandler(on_console_signal, FALSE);
    CloseHandle(stop_requested);
    stop_requested = NULL;
    cpu1 = platform_process_cpu_us();
    per_us1 = calibrate();
    if (per_us0 <= 0.0 || per_us1 <= 0.0) {
        return WP_ERR_IO; /* QueryThreadCycleTime gave nothing */
    }
    if (!add_session(ctx, s, &cfg, &w) || !add_series(ctx, &w) ||
        !yyjson_mut_obj_add_uint(ctx->doc, ctx->root, "process_cpu_us", cpu1 - cpu0) ||
        !pev_add_results(ctx, a, seconds, (per_us0 + per_us1) / 2.0, timer_cyc, s->final_consumer_cycles)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
