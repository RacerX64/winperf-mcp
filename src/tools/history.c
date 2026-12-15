/*
 * history.c - the `history` tool (docs/TOOLS.md section 12; design 9; decisions B1, B2): the
 * last hour, from the service's ring. Answers "what was the top CPU user three minutes ago".
 *
 * Only in the service (route SERVICE_ONLY, svc_policy.c): the ring lives there. Anywhere else
 * ctx->history is NULL and the call is a tool error that says so.
 *
 * No sampling window: the data is already there, so window_ms_actual is 0 and
 * captured_at_utc is the query time. Times: every ring row has a QPC value; its UTC time comes
 * from the nearest system reading's wall clock (schema 5, C1; core/hist_time.h).
 * Pure: Windows is reached only through ctx->history->now; tests/test_history_tool.c fakes it.
 */
#include <stdio.h>
#include <string.h>

#include "core/hist_query.h"
#include "core/procev_parse.h" /* procev_unread_text */
#include "tools/args.h"
#include "tools/envelope.h"
#include "tools/history_name.h"
#include "tools/history_out.h"
#include "tools/proc_rows.h"
#include "tools/playbook.h"
#include "tools/schemas.h"
#include "tools/service_words.h" /* the installer's label, quoted in the bundle's message */
#include "tools/tool.h"
#include "tools/tool_ctx.h"

static const char *const keys[] = {"minutes_back", "metric", "buckets", "top_n", "name", "coalesce", "max_rows",
                                   "max_runs"};
static const char *const metric_names[] = {"cpu", "io", "memory", "processes"};
static const char *const gap_names[] = {"sleep", "late_ticks", "clock_changed", "service_started", "wrapped"};

/* Figures are rounded as every tool rounds them (proc_rows.h): percentages to 2 places,
 * bytes to whole numbers; null when the bucket has no reading for it, never 0 in its place. */
#define PCT 2
#define BYTES 0

static yyjson_mut_val *top_json(const out_ctx *o, const hq_bucket *b, hist_metric m)
{
    yyjson_mut_doc *doc = o->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint8_t i;
    for (i = 0; arr != NULL && i < b->top_count && i < HQ_MAX_TOP; i++) {
        const hq_top *t = &b->top[i];
        double n = t->samples > 0 ? (double)t->samples : 1.0;
        yyjson_mut_val *e = yyjson_mut_obj(doc);
        bool ok = e != NULL && history_add_name(doc, e, "name", t->name) && yyjson_mut_obj_add_uint(doc, e, "pid", t->pid);
        if (ok && m == HQ_CPU) {
            ok = proc_rows_add_rate(doc, e, "cpu_pct_of_one_core_avg", true, t->a_sum / n, PCT) &&
                 proc_rows_add_rate(doc, e, "cpu_pct_of_one_core_max", true, t->a_max, PCT);
        } else if (ok) {
            ok = proc_rows_add_rate(doc, e, "read_bytes_per_s_avg", true, t->a_sum / n, BYTES) &&
                 proc_rows_add_rate(doc, e, "write_bytes_per_s_avg", true, t->b_sum / n, BYTES);
        }
        if (!ok || !yyjson_mut_obj_add_uint(doc, e, "samples_in_top", t->samples) || !yyjson_mut_arr_append(arr, e)) {
            return NULL;
        }
    }
    return arr;
}

static yyjson_mut_val *bucket_json(const out_ctx *o, const hq_bucket *b, hist_metric m)
{
    yyjson_mut_doc *doc = o->doc;
    yyjson_mut_val *e = yyjson_mut_obj(doc);
    bool cpu = b->samples > 0, mem = b->mem_samples > 0;
    double n = cpu ? (double)b->samples : 1.0;
    if (e == NULL || !history_add_utc(o, e, "start_utc", b->start_qpc) || !history_add_utc(o, e, "end_utc", b->end_qpc) ||
        !yyjson_mut_obj_add_uint(doc, e, "samples", b->samples) ||
        !yyjson_mut_obj_add_uint(doc, e, "process_samples", b->process_samples) ||
        !proc_rows_add_rate(doc, e, "cpu_pct_total_avg", cpu, b->cpu_sum / n, PCT) ||
        !proc_rows_add_rate(doc, e, "cpu_pct_total_max", cpu, b->cpu_max, PCT)) {
        return NULL;
    }
    if (m == HQ_CPU || m == HQ_IO) {
        if ((m == HQ_CPU && !proc_rows_add_rate(doc, e, "cpu_kernel_pct_avg", cpu, b->kernel_sum / n, PCT)) ||
            !yyjson_mut_obj_add_val(doc, e, "top", top_json(o, b, m))) {
            return NULL;
        }
    } else if (m == HQ_PROCESSES) {
        if (!yyjson_mut_obj_add_uint(doc, e, "starts", b->starts) || !yyjson_mut_obj_add_uint(doc, e, "exits", b->exits) ||
            !yyjson_mut_obj_add_bool(doc, e, "counts_exact", b->counts_exact)) {
            return NULL;
        }
    } else if (m == HQ_MEMORY) {
        double mn = mem ? (double)b->mem_samples : 1.0;
        if (!proc_rows_add_rate(doc, e, "available_bytes_min", mem, (double)b->available_min, BYTES) ||
            !proc_rows_add_rate(doc, e, "available_bytes_avg", mem, b->available_sum / mn, BYTES) ||
            !proc_rows_add_rate(doc, e, "commit_bytes_max", mem, (double)b->commit_max, BYTES) ||
            !proc_rows_add_rate(doc, e, "commit_limit_bytes", mem, (double)b->commit_limit, BYTES)) {
            return NULL;
        }
    }
    return e;
}

static const char *const source_names[] = {"etw", "snapshots", "mixed"};

static yyjson_mut_val *gaps_json(const out_ctx *o, const hist_query *q)
{
    yyjson_mut_val *arr = yyjson_mut_arr(o->doc);
    size_t i;
    for (i = 0; arr != NULL && i < q->gap_count && i < HQ_MAX_GAPS; i++) {
        const hq_gap *g = &q->gaps[i];
        yyjson_mut_val *e = yyjson_mut_obj(o->doc);
        const char *why = g->reason < sizeof gap_names / sizeof gap_names[0] ? gap_names[g->reason] : "unknown";
        if (e == NULL || !history_add_utc(o, e, "from_utc", g->from_qpc) || !history_add_utc(o, e, "to_utc", g->to_qpc) ||
            !yyjson_mut_obj_add_str(o->doc, e, "reason", why) || !yyjson_mut_arr_append(arr, e)) {
            return NULL;
        }
    }
    return arr;
}

/* A loss period's causes, as short codes (owner, 2026-12-02, P3-6), explained once in the tool's
 * description and TOOLS.md section 12; [] for disabled and failed, whose kind and win_error say why. */
static yyjson_mut_val *causes_json(yyjson_mut_doc *doc, const hq_period *p)
{
    static const struct { uint8_t bit; const char *code; } causes[] = {
        {HIST_LOSS_NOTICE, "notice"},       {HIST_LOSS_QUEUE, "queue"},     {HIST_LOSS_UNSUPPORTED, "unread"},
        {HIST_LOSS_MALFORMED, "malformed"}, {HIST_LOSS_COUNTER, "counter"}, {HIST_LOSS_SNAPSHOT, "cross_check"}};
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    for (i = 0; arr != NULL && p->kind == (uint8_t)HIST_PEV_LOSS && i < sizeof causes / sizeof causes[0]; i++) {
        if ((p->why & causes[i].bit) != 0u && !yyjson_mut_arr_add_str(doc, arr, causes[i].code)) return NULL;
    }
    return arr;
}

static yyjson_mut_val *periods_json(const out_ctx *o, const hist_query *q)
{
    static const char *const kinds[] = {"disabled", "failed", "loss"};
    yyjson_mut_doc *doc = o->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    for (i = 0; arr != NULL && i < q->period_count && i < HQ_MAX_PERIODS; i++) {
        const hq_period *p = &q->periods[i];
        yyjson_mut_val *e = yyjson_mut_obj(doc), *unread = yyjson_mut_arr(doc);
        char text[64];
        if (e == NULL || unread == NULL) return NULL;
        if ((p->unread & HIST_UNREAD_START) != 0u) {
            (void)procev_unread_text(text, sizeof text, 1u, p->unread_start_version);
            if (!yyjson_mut_arr_add_strcpy(doc, unread, text)) return NULL;
        }
        if ((p->unread & HIST_UNREAD_STOP) != 0u) {
            (void)procev_unread_text(text, sizeof text, 2u, p->unread_stop_version);
            if (!yyjson_mut_arr_add_strcpy(doc, unread, text)) return NULL;
        }
        if (!history_add_utc(o, e, "from_utc", p->from_qpc) ||
            !(p->open ? yyjson_mut_obj_add_null(doc, e, "to_utc") : history_add_utc(o, e, "to_utc", p->to_qpc)) ||
            !yyjson_mut_obj_add_str(doc, e, "kind", kinds[p->kind < 3u ? p->kind : 0u]) ||
            !yyjson_mut_obj_add_val(doc, e, "causes", causes_json(doc, p)) ||
            !yyjson_mut_obj_add_uint(doc, e, "win_error", p->error) ||
            !yyjson_mut_obj_add_uint(doc, e, "lost_at_least", p->count) || !yyjson_mut_obj_add_val(doc, e, "unread", unread) ||
            !yyjson_mut_arr_append(arr, e)) {
            return NULL;
        }
    }
    return arr;
}

/* metric=processes: where the starts and exits came from, and how far they can be trusted
 * (owner, 2026-12-02, P1-1, P1-3, P3-2). */
static yyjson_mut_val *history_pev_json(const out_ctx *o, const hist_query *q, const tool_pev_status *pev)
{
    yyjson_mut_doc *doc = o->doc;
    yyjson_mut_val *b = yyjson_mut_obj(doc);
    if (b == NULL || !yyjson_mut_obj_add_str(doc, b, "source", source_names[q->source < 3u ? q->source : 0u]) ||
        !(pev->live ? history_add_filetime(doc, b, "complete_through_utc", pev->complete_through_100ns)
                    : yyjson_mut_obj_add_null(doc, b, "complete_through_utc")) ||
        !(pev->live ? yyjson_mut_obj_add_null(doc, b, "complete_through_reason")
                    : yyjson_mut_obj_add_strcpy(doc, b, "complete_through_reason",
                                                pev->reason != NULL ? pev->reason : "unknown")) ||
        !(pev->last_check_100ns != 0u ? history_add_filetime(doc, b, "last_cross_check_utc", pev->last_check_100ns)
                                       : yyjson_mut_obj_add_null(doc, b, "last_cross_check_utc")) ||
        !(q->has_etw_event ? history_add_utc(o, b, "oldest_event_utc", q->oldest_event_qpc)
                           : yyjson_mut_obj_add_null(doc, b, "oldest_event_utc")) ||
        !yyjson_mut_obj_add_uint(doc, b, "late_events_since_start", pev->late_since_start) ||
        !yyjson_mut_obj_add_uint(doc, b, "events_lost_at_least", q->events_lost_at_least) ||
        !yyjson_mut_obj_add_val(doc, b, "periods", periods_json(o, q)) ||
        !yyjson_mut_obj_add_bool(doc, b, "periods_more", q->periods_more)) {
        return NULL;
    }
    return b;
}

static wp_status write_data(tool_call *call, envelope *env, const tool_history_view *h, const hist_query *q, const out_ctx *o,
                            const tool_pev_status *pev)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *d = env->data, *buckets = yyjson_mut_arr(doc), *budget = yyjson_mut_obj(doc);
    uint32_t interval = hist_budget_interval_s(h->budget);
    uint32_t longest = q->interval_max_s > interval ? q->interval_max_s : interval;
    char note[200];
    size_t i;

    if (buckets == NULL || budget == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < q->buckets && i < HQ_MAX_BUCKETS; i++) {
        if (!yyjson_mut_arr_append(buckets, bucket_json(o, &q->bucket[i], q->metric))) return WP_ERR_NOMEM;
    }
    (void)snprintf(note, sizeof note,
                   "Process figures come from snapshots every %u s: a process that lived less than that "
                   "is usually missing, and spikes shorter than that are averaged.", (unsigned)longest);
    if (!yyjson_mut_obj_add_str(doc, d, "metric", metric_names[q->metric]) ||
        !yyjson_mut_obj_add_uint(doc, d, "minutes_back", q->minutes_back) ||
        !proc_rows_add_rate(doc, d, "bucket_width_seconds", true, (double)q->bucket_qpc / (double)h->ring->qpc_frequency, 1) ||
        !yyjson_mut_obj_add_uint(doc, d, "sample_seconds", 1) ||
        !yyjson_mut_obj_add_uint(doc, d, "process_sample_seconds", interval) ||
        !(q->has_rows ? history_add_utc(o, d, "oldest_utc", q->oldest_qpc) : yyjson_mut_obj_add_null(doc, d, "oldest_utc")) ||
        !(q->has_rows ? history_add_utc(o, d, "newest_utc", q->newest_qpc) : yyjson_mut_obj_add_null(doc, d, "newest_utc")) ||
        !proc_rows_add_rate(doc, d, "coverage_pct", true, q->coverage_pct, 1) ||
        !yyjson_mut_obj_add_val(doc, d, "buckets", buckets) ||
        !yyjson_mut_obj_add_val(doc, d, "gaps", gaps_json(o, q)) ||
        !yyjson_mut_obj_add_strcpy(doc, d, "brief_processes_note", note)) {
        return WP_ERR_NOMEM;
    }
    if (q->metric == HQ_PROCESSES &&
        (!yyjson_mut_obj_add_val(doc, d, "process_events", history_pev_json(o, q, pev)) ||
         !history_add_processes(o, d, q, *h->events_dropped))) {
        return WP_ERR_NOMEM;
    }
    if (!proc_rows_add_rate(doc, budget, "predicted_pct_of_one_core", h->budget->predicted_pct >= 0.0,
                 h->budget->predicted_pct, 4) ||
        !yyjson_mut_obj_add_bool(doc, budget, "over_budget", h->budget->over_budget) ||
        !yyjson_mut_obj_add_val(doc, d, "sampler_budget", budget)) {
        return WP_ERR_NOMEM;
    }
    /* Only the server's caps set truncated (owner's H2, 2026-12-04): the gap list, and the 30 entries
     * runs and rows share. A cut at max_rows or max_runs, default or given, is what was asked for:
     * events_total, events_shown, runs_total, runs_omitted and runs_omitted_processes say it. */
    if (q->gaps_cut || q->events_server_cut) env->truncated = true;
    return WP_OK;
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    const tool_history_view *h = ctx != NULL ? ctx->history : NULL;
    envelope env;
    arg_reader r;
    uint32_t minutes = 5, buckets = 10, top_n = 3, max_rows = 10, max_runs = 5;
    bool coalesce = true;
    uint64_t now_qpc, now_wall;
    size_t metric = 0;
    hist_query *q;
    history_name name = {false, false, ""}; /* MSVC C4701: it cannot see the early returns */
    out_ctx o;
    tool_pev_status pev;
    wp_status st;

    if (h == NULL || h->ring == NULL || h->budget == NULL || h->events_dropped == NULL || h->now == NULL) {
        /* No ring to read. Two cases, told apart by which process this is (Phase 14, the design
         * reviewer, 2026-12-12). In the service (via_service is set for every call it runs)
         * the sampler did not start: its log says which of three causes, and the --diagnostics
         * file carries that line. Otherwise this is the front-end started with --no-service:
         * without that option a front-end never runs this handler, because the proxy answers
         * for `history` when no service is there (svc/svc_proxy.c). */
        if (ctx != NULL && ctx->via_service) {
            return tool_fail(call, "history is not available: the background service is running but could not start "
                                   "keeping measurements. The other tools work without it. Make a --diagnostics file "
                                   "and report it.");
        }
        if (ctx != NULL && ctx->from_bundle) {
            /* 0.14.1 (the design reviewer's wording, 2026-12-15): a bundle's person cannot remove
             * an option, the bundle holds it. Nothing here says to remove the bundle. */
            return tool_fail(call, "history needs the background service, and this copy of winperf-mcp was installed "
                                   "in an AI app as a bundle, and a bundle never uses the service. The other tools "
                                   "work. For history, install winperf-mcp with its installer and choose \""
                                   WP_INSTALLER_SERVICE_CHOICE "\".");
        }
        return tool_fail(call, "history needs the background service, and this program was started with --no-service, "
                               "so it is not used. Remove that option from the AI app's entry for winperf.");
    }
    if ((st = envelope_begin(&env, call, "history")) != WP_OK) return st;
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0]);
    if (st == WP_OK) st = arg_uint(&r, "minutes_back", 5, 1, HIST_RETENTION_S / 60u, &minutes);
    if (st == WP_OK) st = arg_choice(&r, "metric", metric_names, 4, 0, &metric);
    if (st == WP_OK) st = arg_uint(&r, "buckets", 10, 1, HQ_MAX_BUCKETS, &buckets);
    if (st == WP_OK) st = arg_uint(&r, "top_n", 3, 1, HQ_MAX_TOP, &top_n);
    if (st == WP_OK) st = history_name_arg(&r, metric == (size_t)HQ_PROCESSES, &name);
    if (st == WP_OK) st = arg_bool(&r, "coalesce", true, &coalesce);
    /* Phase 10 item 3 (owner's H1 (a)): fixed defaults, whatever name and coalesce say. */
    if (st == WP_OK) st = arg_uint(&r, "max_rows", 10, 1, HQ_MAX_EVENTS, &max_rows);
    if (st == WP_OK) st = arg_uint(&r, "max_runs", 5, 1, HQ_MAX_RUNS, &max_runs);
    if (st == WP_ERR_INVALID) return tool_fail(call, "%s", r.error);
    if (st != WP_OK) return st;

    q = arena_alloc(call->arena, sizeof *q); /* about 20 KiB: not on the stack */
    if (q == NULL) return WP_ERR_NOMEM;
    q->metric = (hist_metric)metric;
    q->minutes_back = minutes;
    q->buckets = buckets;
    q->top_n = top_n;
    memcpy(q->name, name.name, sizeof q->name); /* "" = every process */
    if (h->refresh != NULL) {
        h->refresh(h->refresh_ctx); /* events delivered up to this moment (tool_ctx.h) */
    }
    memset(&pev, 0, sizeof pev);
    pev.reason = "process events are not available in this process";
    if (h->pev_status != NULL) {
        h->pev_status(h->pev_ctx, &pev); /* after refresh: what was delivered is in the ring */
    }
    h->now(&now_qpc, &now_wall);
    q->now_qpc = now_qpc;
    q->list_until_qpc = now_qpc;
    q->coalesce = coalesce;
    q->max_rows = max_rows;
    q->max_runs = max_runs;
    q->complete_through_qpc = pev.complete_through_qpc;
    q->last_check_qpc = pev.last_check_qpc;
    /* B1 (owner, 2026-12-03): for metric=processes, while complete_through is given the period
     * ends there, so every bucket can have exact counts; later events are still listed and
     * counted in after_complete_through. */
    if (q->metric == HQ_PROCESSES && pev.live && pev.complete_through_qpc != 0u && pev.complete_through_qpc < now_qpc) {
        q->now_qpc = pev.complete_through_qpc;
    }
    if ((st = hist_query_run(h->ring, q, call->arena)) != WP_OK) return st;
    o.doc = call->doc;
    o.ring = h->ring;
    o.name = &name;
    o.shift_qpc = q->shift_qpc;  /* the query's times are on its shifted axis (hist_query.h) */
    o.now_axis_qpc = now_qpc + q->shift_qpc;
    o.now_wall = now_wall;
    o.ends_at_ct = q->now_qpc != now_qpc;
    if ((st = write_data(call, &env, h, q, &o, &pev)) != WP_OK) return st;
    return envelope_finish(&env, call);
}

const tool_def tool_history = {
    "history",
    "The last hour: CPU, I/O, memory and process starts, from the service's 1-second sampler",
    "What happened earlier, from the winperf-mcp service's history: system CPU and memory every "
    "second, and the top processes by CPU and I/O from a process snapshot every 10 s (the service "
    "lengthens this to 15, 20 or 30 s if its own cost would exceed 0.1% of one core; "
    "process_sample_seconds says which). Use it for 'what was using the CPU a few minutes ago' or "
    "'what started just before it got slow'. The period minutes_back (default 5, at most 60) is cut "
    "into buckets (default 10), oldest first; each bucket gives the system CPU average and peak and, "
    "for metric=cpu or io, the top_n processes (default 3) with their average over the snapshots in "
    "which they were in the top list (samples_in_top), ordered by their total over the bucket (average "
    "x samples_in_top). A bucket's width (bucket_width_seconds) is not a duration: for when a process started or stopped, use "
    "metric=processes. metric=memory gives available memory and "
    "commit; metric=processes lists processes that started or exited (exit time between "
    "exited_after_utc and exited_before_utc from snapshots, never a single guessed time; exited_utc when exact): "
    "the newest, with "
    "events_total and events_shown, while each bucket's starts and exits count them all. Runs: three or more "
    "processes with the same name and parent name, each with exact times and a life of at most 10 s, are "
    "listed once in runs (count, first and last start, every_s_median, lifetimes, exit_codes) and their "
    "individual rows are left out of events; exit_codes lists the three most common codes, exit_codes_more counts "
    "the members with any other code, and exits_nonzero the members that exited with a code other than 0; runs are "
    "ordered by count (runs_omitted and "
    "runs_omitted_processes count the rest). " WP_HISTORY_DEFAULT_LISTS " For the individual rows, pass coalesce=false, usually with "
    "name. For one process's "
    "exact start and exit times, pass name (its file name, e.g. spinner.exe; exact, A-Z case-insensitive; "
    "a name over 47 bytes matches its cut form): the list then holds only that name. A row with "
    "name_cut true has only the first 14 characters of its name, as Windows recorded them at the "
    "exit (its start is not in the history); name matches such a row on those 14 characters, so the "
    "match is possible, not certain. A row without name_cut has its complete name. parent_pid is "
    "null when the parent is not known. A bucket with no "
    "readings has samples 0 and null figures, never zeros, and gaps says why: sleep, late_ticks, "
    "clock_changed, service_started (before the service's first reading; it starts about 2 minutes "
    "after boot), or wrapped. Rates are never computed across a gap. Times are the clock's reading when "
    "each row was written, so inside a clock_changed gap UTC can repeat. Processes that lived less than "
    "the snapshot interval are usually missing (brief_processes_note): absence here does not mean "
    "none ran. The default suits most questions (about 2 000 tokens); 20 buckets with top_n 5 "
    "returns about 6 000. Needs the service; without it the call is an error. " WP_POINT_FIND_PROCESSES " "
    "metric=processes also gives process_events: when the service's process-event session runs, starts "
    "and exits are exact (start_source, exit_source etw; exited_utc and exit_code), and a bucket's counts "
    "are exact when counts_exact is true. complete_through_utc says up to when the answer is complete "
    "(null with complete_through_reason when it cannot say); while it is given, the buckets end there, about "
    "5 s before now, and after_complete_through counts the starts and exits since (still listed); between snapshot cross-checks "
    "(last_cross_check_utc) that rests on the session's own checks. Under heavy process churn the events "
    "may reach back only minutes: read oldest_event_utc. periods lists when snapshots stood in, with "
    "causes: notice (ETW lost events), queue (our queue was full), unread (an event version not read), "
    "malformed, counter (the session's lost counters rose), cross_check (a snapshot found a start the "
    "session missed).",
    wp_schema_history_input,
    wp_schema_history_output,
    handler,
};
