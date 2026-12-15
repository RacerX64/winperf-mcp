/*
 * test_history_tool.c - the `history` tool's handler on a hand-filled ring (TOOLS.md section
 * 12): the answer to "what was the top CPU user three minutes ago", gaps as nulls and not
 * zeros, refused inputs, no service, and the worst-case size (design 9: under 2 500 tokens).
 * QPC runs at 10 MHz; t is seconds since boot; "now" is t = 3600.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/hist_etw.h"
#include "core/hist_ring.h"
#include "core/procev_live.h"
#include "core/procev_queue.h"
#include "core/timefmt.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_history;

#define FREQ 10000000ull
#define T0 134402226000000000ull /* a FILETIME for t = 0 */
#define NOW 3600u
/* Tokens estimated from characters, as test_cpu_core_activity.c does: 3.42 per token. */
#define CHARS_PER_TOKEN 3.42

static void fake_now(uint64_t *qpc, uint64_t *wall)
{
    *qpc = (uint64_t)NOW * FREQ;
    *wall = T0 + (uint64_t)NOW * 10000000ull;
}

typedef struct world {
    arena ring_arena;
    hist_ring ring;
    hist_budget budget;
    uint64_t dropped;
    tool_history_view view;
} world;

static world *world_new(void)
{
    world *w = calloc(1, sizeof *w); /* hist_budget is 64 KiB: not on the stack */
    if (w == NULL) { /* exit() never returns, so /analyze knows w is not NULL below */
        (void)fprintf(stderr, "out of memory\n");
        exit(1);
    }
    arena_init(&w->ring_arena, 8u << 20);
    CHECK(hist_ring_init(&w->ring, &w->ring_arena, FREQ) == WP_OK);
    hist_budget_init(&w->budget, 0);
    w->view.ring = &w->ring;
    w->view.budget = &w->budget;
    w->view.events_dropped = &w->dropped;
    w->view.now = fake_now;
    return w;
}

static void world_free(world *w)
{
    arena_free(&w->ring_arena);
    free(w);
}

static void set_top(hist_top *e, uint32_t pid, const char *name, float a, float b)
{
    e->pid = pid;
    e->create_100ns = T0 + pid;
    hist_copy_name(e->name, name);
    e->a = a;
    e->b = b;
}

/* What the snapshots hold. SPINNER: a background process at 5 %, and the spinner at 100 % from
 * t = 3390 to 3450 (3:30 to 2:30 before now). The two WIDE kinds put five different processes
 * in every snapshot, so every top list is full: USUAL with names of about 20 bytes, LONGEST
 * with names at the ring's cap (47 bytes), the longest output any input can give. */
enum { SPINNER, WIDE_USUAL, WIDE_LONGEST };

/* A name of the given kind for number n. */
static void wide_name(char *dst, size_t cap, int kind, unsigned n)
{
    if (kind == WIDE_USUAL) {
        (void)snprintf(dst, cap, "msedgewebview%u.exe", n);
    } else {
        (void)snprintf(dst, cap, "a-process-name-as-long-as-the-ring-keeps-%06u.exe", n); /* cut to 47 */
    }
}

/* Readings from `from` to NOW; snapshots every 10 s. */
static void fill(world *w, uint32_t from, int kind)
{
    uint32_t t, seq = 0;
    for (t = from; t <= NOW; t++) {
        hist_sys_row *r = hist_slots_push(&w->ring.sys);
        if (!w->ring.started) {
            w->ring.started = true;
            w->ring.started_qpc = (uint64_t)t * FREQ;
        }
        r->qpc = (uint64_t)t * FREQ;
        r->wall_100ns = T0 + (uint64_t)t * 10000000ull; /* the clock at the reading (C1, schema 5) */
        r->has_rates = (uint8_t)(t > from ? 1 : 0);
        r->cpu_total_pct = (t >= 3390u && t <= 3450u) ? 9.25f : 4.5f;
        r->available_bytes = 8ull << 30;
        r->commit_bytes = 12ull << 30;
        r->commit_limit_bytes = 40ull << 30;
        if (t % 10u == 0) {
            hist_proc_row *p = hist_slots_push(&w->ring.proc);
            uint32_t k;
            p->qpc = (uint64_t)t * FREQ;
            p->seq = ++seq;
            p->interval_s = 10;
            p->has_rates = (uint8_t)(seq > 1u ? 1 : 0);
            if (kind != SPINNER) {
                for (k = 0; k < HIST_TOP_CPU; k++) {
                    char name[64];
                    wide_name(name, sizeof name, kind, (unsigned)(t * 5u + k));
                    set_top(&p->cpu[k], 100000u + t * 5u + k, name, 99.99f - (float)k, 98.5f);
                }
                p->cpu_count = HIST_TOP_CPU;
            } else {
                if (t >= 3390u && t <= 3450u) set_top(&p->cpu[p->cpu_count++], 35076, "spinner.exe", 100.0f, 99.5f);
                set_top(&p->cpu[p->cpu_count++], 200, "background.exe", 5.0f, 2.0f);
            }
        }
    }
}

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const tool_history_view *h, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&x->a, 16u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    x->ctx.history = h;
    x->ctx.via_service = h != NULL;
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
    x->st = tool_history.handler(&x->call);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k) { return yyjson_mut_obj_get(o, k); }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static yyjson_mut_val *at(yyjson_mut_val *arr, size_t i) { return yyjson_mut_arr_get(arr, i); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static double num(yyjson_mut_val *v) { return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v); }

/* The result's size as compact JSON. Built with -DWP_HISTORY_DUMP, it is also written to
 * `path`, to check it against the schema outside the build (no getenv: C4996 on MSVC). */
static size_t json_size(run *x, const char *path)
{
    yyjson_alc alc = json_arena_allocator(&x->a);
    size_t len = 0;
    char *text = yyjson_mut_val_write_opts(x->call.structured, 0, &alc, &len, NULL);
    CHECK(text != NULL);
#ifdef WP_HISTORY_DUMP
    if (text != NULL) {
        FILE *f = NULL;
#if defined(_MSC_VER)
        if (fopen_s(&f, path, "wb") != 0) f = NULL; /* MSVC's /sdl refuses plain fopen */
#else
        f = fopen(path, "wb");
#endif
        if (f != NULL) {
            (void)fwrite(text, 1, len, f);
            (void)fclose(f);
        }
    }
#else
    (void)path;
#endif
    return len;
}

/* The acceptance question, with the default call. */
static void test_top_three_minutes_ago(void)
{
    world *w = world_new();
    run x;
    yyjson_mut_val *b4, *t0;
    fill(w, 0, SPINNER);
    call_tool(&x, &w->view, "{}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_equals_str(get(x.call.structured, "tool"), "history"));
    CHECK(yyjson_mut_get_uint(get(x.call.structured, "window_ms_actual")) == 0);
    CHECK(yyjson_mut_get_bool(get(x.call.structured, "via_service")));
    CHECK(yyjson_mut_equals_str(get(data(&x), "metric"), "cpu"));
    CHECK(yyjson_mut_arr_size(get(data(&x), "buckets")) == 10);
    CHECK(num(get(data(&x), "bucket_width_seconds")) == 30.0);
    CHECK(yyjson_mut_get_uint(get(data(&x), "process_sample_seconds")) == 10);
    b4 = at(get(data(&x), "buckets"), 4); /* 3:00 to 2:30 before now */
    t0 = at(get(b4, "top"), 0);
    {
        char want[32]; /* now's wall clock minus 180 s */
        wp_filetime_to_iso(T0 + (uint64_t)(NOW - 180u) * 10000000ull, want, sizeof want);
        CHECK(yyjson_mut_equals_str(get(b4, "start_utc"), want));
    }
    CHECK(yyjson_mut_equals_str(get(t0, "name"), "spinner.exe"));
    CHECK(yyjson_mut_get_uint(get(t0, "pid")) == 35076);
    CHECK(num(get(t0, "cpu_pct_of_one_core_avg")) == 100.0);
    CHECK(yyjson_mut_get_uint(get(t0, "samples_in_top")) == 3);
    CHECK(num(get(b4, "cpu_pct_total_avg")) == 9.25);
    CHECK(yyjson_mut_equals_str(get(at(get(at(get(data(&x), "buckets"), 7), "top"), 0), "name"), "background.exe"));
    CHECK(yyjson_mut_arr_size(get(data(&x), "gaps")) == 0);
    CHECK(yyjson_mut_is_null(get(get(data(&x), "sampler_budget"), "predicted_pct_of_one_core")));
    CHECK(strstr(yyjson_mut_get_str(get(data(&x), "brief_processes_note")), "every 10 s") != NULL);
    done(&x);
    world_free(w);
}

/* A service that started 3 minutes ago: a service_started gap, and nulls (not zeros). */
static void test_service_started_nulls(void)
{
    world *w = world_new();
    run x;
    yyjson_mut_val *b0, *g0;
    fill(w, NOW - 180u, SPINNER);
    call_tool(&x, &w->view, "{\"minutes_back\":5}");
    CHECK(ok_result(&x));
    b0 = at(get(data(&x), "buckets"), 0);
    CHECK(yyjson_mut_get_uint(get(b0, "samples")) == 0);
    CHECK(yyjson_mut_is_null(get(b0, "cpu_pct_total_avg")) && yyjson_mut_is_null(get(b0, "cpu_pct_total_max")));
    CHECK(yyjson_mut_arr_size(get(b0, "top")) == 0);
    g0 = at(get(data(&x), "gaps"), 0);
    CHECK(yyjson_mut_equals_str(get(g0, "reason"), "service_started"));
    CHECK(num(get(data(&x), "coverage_pct")) > 59.0 && num(get(data(&x), "coverage_pct")) < 61.0);
    done(&x);
    world_free(w);
}

/* Inputs: an unknown metric is refused with the allowed values; 90 minutes is clamped to 60
 * and reported; an unknown key is refused. */
static void test_inputs(void)
{
    world *w = world_new();
    run x;
    fill(w, 0, SPINNER);
    call_tool(&x, &w->view, "{\"metric\":\"gpu\"}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "cpu") != NULL);
    done(&x);
    call_tool(&x, &w->view, "{\"minutes_back\":90}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_get_uint(get(data(&x), "minutes_back")) == 60);
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "clamped")) == 1);
    done(&x);
    call_tool(&x, &w->view, "{\"pid\":4}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
    world_free(w);
}

/* No ring to read (Phase 14: two sentences, by which process this is). In the front-end that
 * is --no-service, and the message says to remove the option. In the service the sampler did
 * not start, and the message asks for a --diagnostics file. Neither names a document. */
static void test_no_service(void)
{
    run x;
    call_tool(&x, NULL, "{}");
    CHECK(x.st == WP_OK && x.call.is_error &&
          strstr(x.call.error_text, "started with --no-service, so it is not used. Remove that option") != NULL);
    CHECK(strstr(x.call.error_text, "BUILDING") == NULL && strstr(x.call.error_text, ".md") == NULL &&
          strstr(x.call.error_text, "diagnostics") == NULL);
    /* 0.14.1: the same call in a copy started from an AI app's bundle (--bundle). The person cannot
     * remove an option there, so the sentence does not say to; it names the installer's choice. */
    x.ctx.from_bundle = true;
    x.call.is_error = false;
    x.st = tool_history.handler(&x.call);
    CHECK(x.st == WP_OK && x.call.is_error &&
          strcmp(x.call.error_text,
                 "history needs the background service, and this copy of winperf-mcp was installed in an AI app as a "
                 "bundle, and a bundle never uses the service. The other tools work. For history, install winperf-mcp "
                 "with its installer and choose \"With the background service\".") == 0);
    CHECK(strstr(x.call.error_text, "Remove") == NULL && strstr(x.call.error_text, ".md") == NULL);
    x.ctx.from_bundle = false;
    x.ctx.via_service = true; /* the same call, as the service would run it */
    x.call.is_error = false;
    x.st = tool_history.handler(&x.call);
    CHECK(x.st == WP_OK && x.call.is_error &&
          strstr(x.call.error_text, "is running but could not start keeping measurements") != NULL &&
          strstr(x.call.error_text, "Make a --diagnostics file and report it.") != NULL);
    CHECK(strstr(x.call.error_text, "BUILDING") == NULL && strstr(x.call.error_text, ".md") == NULL &&
          strstr(x.call.error_text, "--no-service") == NULL);
    done(&x);
}

/*
 * The sizes (owner, 2026-11-29; TOOLS.md section 12): measured, then limited a little above the
 * measurement so a small rewording does not fail the build. Tokens from characters at 3.42.
 *   the default call, every list full, usual names      measured ~1 900   limit 2 000
 *   20 buckets x top 5, names at the 47-byte cap        measured ~5 900   limit 6 100
 *   metric=processes, 30 events, names at the cap,       measured  5 659   limit 5 900
 *     ... with name set, one name at the cap (2026-12-03)  measured  5 681   limit 5 900
 *     8 full periods, the session not live (schema 4)
 *     (schema 3: 3 805, limit 4 000. Schema 4, 2026-12-02: 19 334 characters with every listed
 *     process carrying a snapshot start and exit, the unused exit form as nulls, and loss causes
 *     as short codes; the owner's rule for it (P3-6): the measurement rounded up by about 4%,
 *     no higher than 6 100.)
 * The last two use the longest names the ring keeps and the largest arguments, so no input
 * gives a longer answer than these: the check below confirms the names really are at the cap.
 */
#define DEFAULT_TOKENS_MAX 2000.0
#define WORST_CPU_TOKENS_MAX 6100.0
#define WORST_EVENTS_TOKENS_MAX 6100.0 /* 5 900 until schema 5 (owner, 2026-12-03, A1) */

static void worst_pev(void *ctx, tool_pev_status *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->reason = procev_live_text(PROCEV_LIVE_THREAD_NONE); /* the longest reason */
    out->last_check_qpc = 3590ull * FREQ;
    out->last_check_100ns = T0 + 3590ull * 10000000ull;
    out->late_since_start = UINT64_MAX;
}

/* Characters the unused exit form takes as nulls in exited rows (P3-6, measured both ways). */
static size_t null_exit_form_chars(run *x)
{
    static const char *const forms[] = {"\"exited_utc\":null,\"exit_code\":null,",
                                        "\"exited_after_utc\":null,\"exited_before_utc\":null,"};
    yyjson_alc alc = json_arena_allocator(&x->a);
    size_t len = 0, n = 0, f, i;
    char *text = yyjson_mut_val_write_opts(x->call.structured, 0, &alc, &len, NULL);
    yyjson_mut_val *ev = get(data(x), "events");
    if (text == NULL) return 0;
    for (f = 0; f < 2; f++) {
        const char *p = text;
        while ((p = strstr(p, forms[f])) != NULL) {
            n += strlen(forms[f]);
            p += strlen(forms[f]);
        }
    }
    for (i = 0; i < yyjson_mut_arr_size(ev); i++) { /* a running process has neither form: not "unused" */
        if (yyjson_mut_is_null(get(at(ev, i), "exit_source"))) n -= strlen(forms[0]) + strlen(forms[1]);
    }
    return n;
}

static void test_sizes(void)
{
    world *w = world_new();
    run x;
    size_t len;
    double tokens;
    uint32_t i, starts = 0, exits = 0;

    fill(w, 0, WIDE_USUAL);
    call_tool(&x, &w->view, "{}");
    CHECK(ok_result(&x));
    len = json_size(&x, "history-default.json");
    tokens = (double)len / CHARS_PER_TOKEN;
    (void)fprintf(stderr, "default call, lists full: %u characters, about %.0f tokens (limit %.0f)\n",
                  (unsigned)len, tokens, DEFAULT_TOKENS_MAX);
    CHECK(tokens <= DEFAULT_TOKENS_MAX);
    done(&x);
    world_free(w);

    w = world_new();
    fill(w, 0, WIDE_LONGEST);
    CHECK_EQ_INT(strlen(((const hist_proc_row *)hist_slots_last(&w->ring.proc))->cpu[0].name), HIST_NAME_MAX - 1u);
    /* Phase 7 worst case: every listed process has the longest row, a start and an exit both
     * from snapshots (the bracket is the longer exit form, "snapshots" the longer spelling);
     * 60 processes, 30 listed. */
    for (i = 0; i < 60; i++) {
        int half;
        for (half = 0; half < 2; half++) {
            hist_event *e = hist_slots_push(&w->ring.events);
            char name[64];
            e->kind = (uint8_t)(half == 0 ? HIST_EV_STARTED : HIST_EV_EXITED);
            e->pid = 400000u + i;
            e->parent_pid = 300000u + i;
            e->seq = 300;
            e->create_100ns = T0 + (uint64_t)(3000u + i) * 10000000ull;
            e->seen_qpc = (uint64_t)(3500u + i + (half == 0 ? 0u : 5u)) * FREQ;
            e->gone_qpc = (uint64_t)(3510u + i) * FREQ;
            wide_name(name, sizeof name, WIDE_LONGEST, i);
            hist_copy_name(e->name, name);
            wide_name(name, sizeof name, WIDE_LONGEST, 900000u + i);
            hist_copy_name(e->parent_name, name);
        }
    }
    /* ... and 10 loss periods, each seen every way, with both unread versions and the largest
     * count: 8 listed, periods_more; the session not live, with the longest reason. */
    for (i = 0; i < 10; i++) {
        hist_pev_period *p = hist_slots_push(&w->ring.pev);
        p->kind = (uint8_t)HIST_PEV_LOSS;
        p->from_qpc = (uint64_t)(1000u + i * 300u) * FREQ;
        p->to_qpc = (uint64_t)(1100u + i * 300u) * FREQ;
        p->why = 0x3Fu;
        p->count = UINT32_MAX;
        p->unread = (uint8_t)(HIST_UNREAD_START | HIST_UNREAD_STOP);
        p->unread_start_version = 255u;
        p->unread_stop_version = 255u;
    }
    w->view.pev_status = worst_pev;
    CHECK_EQ_INT(strlen(((const hist_event *)hist_slots_last(&w->ring.events))->parent_name), HIST_NAME_MAX - 1u);

    call_tool(&x, &w->view, "{\"minutes_back\":60,\"buckets\":20,\"top_n\":5}");
    CHECK(ok_result(&x));
    len = json_size(&x, "history-worst-cpu.json");
    tokens = (double)len / CHARS_PER_TOKEN;
    (void)fprintf(stderr, "20 buckets x top 5, longest names: %u characters, about %.0f tokens (limit %.0f)\n",
                  (unsigned)len, tokens, WORST_CPU_TOKENS_MAX);
    CHECK(tokens <= WORST_CPU_TOKENS_MAX);
    done(&x);

    /* The worst case asks for the most (Phase 10 item 3: the defaults are 10 rows and 5 runs). */
    call_tool(&x, &w->view, "{\"minutes_back\":60,\"buckets\":20,\"metric\":\"processes\",\"max_rows\":30}");
    CHECK(ok_result(&x));
    len = json_size(&x, "history-worst-events.json");
    tokens = (double)len / CHARS_PER_TOKEN;
    (void)fprintf(stderr, "metric=processes, 30 of 60 events, longest names, 8 full periods: %u characters, about %.0f "
                          "tokens (limit %.0f)\n", (unsigned)len, tokens, WORST_EVENTS_TOKENS_MAX);
    {
        size_t unused = null_exit_form_chars(&x);
        (void)fprintf(stderr, "  ... the unused exit form as nulls: %u characters; omitted instead: %u characters, about "
                              "%.0f tokens\n", (unsigned)unused, (unsigned)(len - unused),
                      (double)(len - unused) / CHARS_PER_TOKEN);
    }
    CHECK(yyjson_mut_arr_size(get(get(data(&x), "process_events"), "periods")) == 8);
    CHECK(yyjson_mut_get_bool(get(get(data(&x), "process_events"), "periods_more")));
    CHECK(tokens <= WORST_EVENTS_TOKENS_MAX);
    /* A cut list is visible, and the counts stay exact (owner's condition 1). */
    CHECK(yyjson_mut_arr_size(get(data(&x), "events")) == 30);
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_shown")) == 30);
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 60);
    /* Cut at the caller's max_rows (30), not by runs taking room: not truncated (owner's H2). */
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    /* The newest 30 are the ones kept, most recent first. */
    CHECK(yyjson_mut_get_uint(get(at(get(data(&x), "events"), 0), "pid")) == 400059);
    CHECK(yyjson_mut_get_uint(get(at(get(data(&x), "events"), 29), "pid")) == 400030);
    /* Every start and exit counted in the buckets, listed or not. */
    for (i = 0; i < 20; i++) {
        yyjson_mut_val *b = at(get(data(&x), "buckets"), i);
        starts += (uint32_t)yyjson_mut_get_uint(get(b, "starts"));
        exits += (uint32_t)yyjson_mut_get_uint(get(b, "exits"));
    }
    CHECK_EQ_INT(starts, 60);
    CHECK_EQ_INT(exits, 60);
    done(&x);

    /* The same with `name` (owner, 2026-12-03): all 60 given one name at the cap, asked for by
     * its full 51-byte form in capitals, which matches the stored, cut form; still 30 listed. */
    {
        size_t j;
        yyjson_mut_val *nf;
        for (j = 0; j < w->ring.events.count; j++) {
            hist_copy_name(((hist_event *)hist_slots_at(&w->ring.events, j))->name,
                           "a-process-name-as-long-as-the-ring-keeps-000000.exe");
        }
        call_tool(&x, &w->view, "{\"minutes_back\":60,\"buckets\":20,\"metric\":\"processes\",\"max_rows\":30,"
                                "\"name\":\"A-PROCESS-NAME-AS-LONG-AS-THE-RING-KEEPS-000000.EXE\"}");
        CHECK(ok_result(&x));
        len = json_size(&x, "history-worst-name.json");
        tokens = (double)len / CHARS_PER_TOKEN;
        (void)fprintf(stderr, "metric=processes with name, 30 of 60 events, longest names, 8 full periods: %u characters, "
                              "about %.0f tokens (limit %.0f)\n", (unsigned)len, tokens, WORST_EVENTS_TOKENS_MAX);
        CHECK(tokens <= WORST_EVENTS_TOKENS_MAX);
        nf = get(data(&x), "name_filter");
        CHECK(yyjson_mut_equals_str(get(nf, "name"), "A-PROCESS-NAME-AS-LONG-AS-THE-RING-KEEPS-000000"));
        CHECK(yyjson_mut_get_bool(get(nf, "cut")) && yyjson_mut_is_null(get(nf, "note")));
        CHECK(yyjson_mut_arr_size(get(data(&x), "events")) == 30);
        CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 60);
        CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated"))); /* the caller's limit (H2) */
        done(&x);
    }
    world_free(w);
}

/* Phase 7: an event the session delivered just before the call (still in the queue, not yet
 * drained by a tick) is in that call's answer: the tool asks for a refresh first, and the
 * refresh drains the queue into the ring, as svc_procev_refresh does in the service. */
typedef struct live {
    hist_sampler s;
    procev_queue q;
    procev_producer prod;
    procev_item buf[64];
    size_t refreshes;
} live;

static void into_ring(void *ctx, const procev_item *it)
{
    live *l = ctx;
    if (it->kind == PQ_EVENT) hist_etw_event(&l->s, &it->ev, it->ts_qpc);
}

static void refresh(void *ctx)
{
    live *l = ctx;
    l->refreshes++;
    (void)procev_queue_drain(&l->q, l->buf, 64, into_ring, l);
}

static void test_refresh_before_answer(void)
{
    world *w = world_new();
    live *l = calloc(1, sizeof *l);
    procev_item it;
    run x;
    yyjson_mut_val *ev;
    size_t i, n;
    bool found = false;
    if (l == NULL) {
        (void)fprintf(stderr, "out of memory\n");
        exit(1);
    }
    fill(w, 0, SPINNER);
    hist_sampler_init(&l->s, &w->ring);
    procev_queue_init(&l->q, 0);
    w->view.refresh = refresh;
    w->view.refresh_ctx = l;
    memset(&it, 0, sizeof it);
    it.kind = PQ_EVENT;
    it.ev.kind = (uint8_t)PROCEV_KIND_START;
    it.ev.pid = 4242;
    it.ev.parent_pid = 4;
    it.ev.create_100ns = T0 + (uint64_t)(NOW - 1u) * 10000000ull;
    (void)snprintf(it.ev.name, sizeof it.ev.name, "fresh.exe");
    it.ts_qpc = (uint64_t)(NOW - 1u) * FREQ;
    it.enq_qpc = it.ts_qpc + FREQ / 2u;
    CHECK(procev_queue_push(&l->q, &l->prod, &it)); /* delivered half a second ago */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":1}");
    CHECK(ok_result(&x));
    CHECK(l->refreshes == 1u);
    ev = get(data(&x), "events");
    n = yyjson_mut_arr_size(ev);
    for (i = 0; i < n; i++) {
        found = found || yyjson_mut_equals_str(get(at(ev, i), "name"), "fresh.exe");
    }
    CHECK(found);
    done(&x);
    free(l);
    world_free(w);
}


/* ---- Phase 7, schema 4: the process-event fields (owner, 2026-12-02, P3-3 and P3-4) --------- */

/* One event row; `etw` rows from the session, the others from snapshots. Times in seconds. */
static hist_event *ev(world *w, uint32_t pid, hist_event_kind kind, bool etw, uint32_t seen_s, uint32_t gone_s)
{
    hist_event *e = hist_slots_push(&w->ring.events);
    e->kind = (uint8_t)kind;
    e->source = (uint8_t)(etw ? HIST_SRC_ETW : HIST_SRC_SNAPSHOT);
    e->pid = pid;
    e->parent_pid = 4;
    e->seq = 300;
    e->create_100ns = T0 + (uint64_t)(3000u + pid) * 10000000ull;
    e->seen_qpc = (uint64_t)seen_s * FREQ;
    e->gone_qpc = (uint64_t)gone_s * FREQ;
    e->gone_wall_100ns = etw ? T0 + (uint64_t)gone_s * 10000000ull + 1234567u : 0u; /* ExitTime, exact */
    hist_copy_name(e->name, "p.exe");
    return e;
}

static yyjson_mut_val *listed_pid(run *x, uint32_t pid)
{
    yyjson_mut_val *arr = get(data(x), "events");
    size_t i;
    for (i = 0; i < yyjson_mut_arr_size(arr); i++) {
        if (yyjson_mut_get_uint(get(at(arr, i), "pid")) == pid) return at(arr, i);
    }
    return NULL;
}

static bool is_str(yyjson_mut_val *o, const char *k, const char *v) { return yyjson_mut_equals_str(get(o, k), v); }
static bool is_null(yyjson_mut_val *o, const char *k) { return get(o, k) != NULL && yyjson_mut_is_null(get(o, k)); }

static tool_pev_status next_pev;
static void fake_pev(void *ctx, tool_pev_status *out) { (void)ctx; *out = next_pev; }

static void test_exit_forms_and_sources(void)
{
    world *w = world_new();
    run x;
    yyjson_mut_val *e;
    hist_event *r;
    fill(w, 0, WIDE_USUAL);
    r = ev(w, 1, HIST_EV_STARTED, true, 3100, 3200); /* session start and exit: the exact form */
    r->exited = 1;
    r->has_exit_code = 1;
    r->exit_code = 5;
    (void)ev(w, 2, HIST_EV_STARTED, false, 3110, 0);    /* snapshot start and exit: the bracket */
    (void)ev(w, 2, HIST_EV_EXITED, false, 3150, 3160);
    (void)ev(w, 3, HIST_EV_STARTED, false, 3120, 0);    /* still running: neither form */
    (void)ev(w, 4, HIST_EV_STARTED, true, 3130, 0);     /* mixed: session start, snapshot exit */
    (void)ev(w, 4, HIST_EV_EXITED, false, 3170, 3180);
    (void)ev(w, 5, HIST_EV_STARTED, false, 3140, 0);    /* mixed the other way: snapshot start, session exit */
    r = ev(w, 5, HIST_EV_EXITED, true, 3190, 3190);
    r->has_exit_code = 1;
    r->exit_code = 0;
    /* Lived between two snapshots: only the session saw it, in no snapshot (2026-12-03: the
     * schema said minimum 1 and Claude desktop rejected the result). */
    r = ev(w, 6, HIST_EV_STARTED, true, 3195, 3197);
    r->exited = 1;
    r->exit_seq = r->seq - 1u; /* the last snapshot before its exit was the one before its start */
    r->has_exit_code = 1;
    r->exit_code = 42;
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-exit-forms.json"); /* checked against the schema (history_schema) */

    e = listed_pid(&x, 1);
    CHECK(e != NULL && is_str(e, "start_source", "etw") && is_str(e, "exit_source", "etw"));
    CHECK(e != NULL && yyjson_mut_is_str(get(e, "exited_utc")) && yyjson_mut_get_uint(get(e, "exit_code")) == 5u);
    CHECK(e != NULL && is_null(e, "exited_after_utc") && is_null(e, "exited_before_utc"));
    CHECK(e != NULL && strstr(yyjson_mut_get_str(get(e, "exited_utc")), ".123Z") != NULL); /* ExitTime, not the QPC time */

    e = listed_pid(&x, 2);
    CHECK(e != NULL && is_str(e, "start_source", "snapshots") && is_str(e, "exit_source", "snapshots"));
    CHECK(e != NULL && is_null(e, "exited_utc") && is_null(e, "exit_code"));
    CHECK(e != NULL && yyjson_mut_is_str(get(e, "exited_after_utc")) && yyjson_mut_is_str(get(e, "exited_before_utc")));

    e = listed_pid(&x, 3);
    CHECK(e != NULL && is_str(e, "start_source", "snapshots") && is_null(e, "exit_source"));
    CHECK(e != NULL && is_null(e, "exited_utc") && is_null(e, "exit_code") && is_null(e, "exited_after_utc") &&
          is_null(e, "exited_before_utc"));

    e = listed_pid(&x, 4);
    CHECK(e != NULL && is_str(e, "start_source", "etw") && is_str(e, "exit_source", "snapshots"));
    CHECK(e != NULL && is_null(e, "exited_utc") && yyjson_mut_is_str(get(e, "exited_after_utc")));

    e = listed_pid(&x, 5);
    CHECK(e != NULL && is_str(e, "start_source", "snapshots") && is_str(e, "exit_source", "etw"));
    CHECK(e != NULL && yyjson_mut_is_str(get(e, "exited_utc")) && yyjson_mut_get_uint(get(e, "exit_code")) == 0u &&
          is_null(e, "exited_after_utc"));

    e = listed_pid(&x, 6);
    CHECK(e != NULL && yyjson_mut_is_uint(get(e, "seen_samples")) && yyjson_mut_get_uint(get(e, "seen_samples")) == 0u);
    CHECK(e != NULL && yyjson_mut_get_uint(get(e, "exit_code")) == 42u && is_str(e, "exit_source", "etw"));
    done(&x);
    world_free(w);
}

/* counts_exact (P3-3): up to complete_through when live; with it null, up to the last passing
 * cross-check; never across a non-ETW period; none without the service's liveness hook. */
static unsigned exact_buckets(run *x, bool *last_exact)
{
    yyjson_mut_val *b = get(data(x), "buckets");
    unsigned n = 0;
    size_t i;
    for (i = 0; i < yyjson_mut_arr_size(b); i++) {
        if (yyjson_mut_get_bool(get(at(b, i), "counts_exact"))) n++;
    }
    *last_exact = yyjson_mut_get_bool(get(at(b, yyjson_mut_arr_size(b) - 1u), "counts_exact"));
    return n;
}

static void test_counts_exact(void)
{
    world *w = world_new();
    run x;
    bool last;
    yyjson_mut_val *pe;
    hist_pev_period *p;
    fill(w, 0, WIDE_USUAL);
    w->view.pev_status = fake_pev;

    /* not live: complete_through null, its reason given; exact up to the last cross-check (3400 s) */
    memset(&next_pev, 0, sizeof next_pev);
    next_pev.reason = "cross-check too old (a snapshot was missed)";
    next_pev.last_check_qpc = 3400ull * FREQ;
    next_pev.last_check_100ns = T0 + 3400ull * 10000000ull;
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}"); /* 10 buckets of 60 s from 3000 s */
    CHECK(ok_result(&x));
    pe = get(data(&x), "process_events");
    CHECK(is_null(pe, "complete_through_utc") && is_str(pe, "complete_through_reason", next_pev.reason));
    CHECK(yyjson_mut_is_str(get(pe, "last_cross_check_utc")) && is_str(pe, "source", "etw"));
    CHECK(exact_buckets(&x, &last) == 6u && !last); /* ends 3060 ... 3360 */
    done(&x);

    /* live: complete_through 3595 s; the period ends there (B1, schema 5), so every bucket,
     * the last included (v0.7.0: every bucket but the last, which ended at now) */
    next_pev.live = true;
    next_pev.reason = NULL;
    next_pev.complete_through_qpc = 3595ull * FREQ;
    next_pev.complete_through_100ns = T0 + 3595ull * 10000000ull;
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}");
    pe = get(data(&x), "process_events");
    CHECK(yyjson_mut_is_str(get(pe, "complete_through_utc")) && is_null(pe, "complete_through_reason"));
    CHECK(exact_buckets(&x, &last) == 10u && last);
    {
        char want[32]; /* the last bucket ends at complete_through, 5 s before now */
        wp_filetime_to_iso(T0 + 3595ull * 10000000ull, want, sizeof want);
        CHECK(yyjson_mut_equals_str(get(at(get(data(&x), "buckets"), 9), "end_utc"), want));
    }
    CHECK(yyjson_mut_is_obj(get(data(&x), "after_complete_through")));
    done(&x);

    /* a loss period over 3100-3150 s: buckets 1 and 2 are not exact; source mixed; its causes */
    p = hist_slots_push(&w->ring.pev);
    p->kind = (uint8_t)HIST_PEV_LOSS;
    p->from_qpc = 3100ull * FREQ;
    p->to_qpc = 3150ull * FREQ;
    p->why = (uint8_t)(HIST_LOSS_QUEUE | HIST_LOSS_SNAPSHOT);
    p->count = 7;
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}");
    pe = get(data(&x), "process_events");
    CHECK(is_str(pe, "source", "mixed") && yyjson_mut_get_uint(get(pe, "events_lost_at_least")) == 7u);
    CHECK(exact_buckets(&x, &last) == 8u); /* the period 2995-3595 s (B1): buckets 1 and 2 overlap the loss */
    CHECK(!yyjson_mut_get_bool(get(at(get(data(&x), "buckets"), 1), "counts_exact")) &&
          !yyjson_mut_get_bool(get(at(get(data(&x), "buckets"), 2), "counts_exact")));
    {
        yyjson_mut_val *c = get(at(get(pe, "periods"), 0), "causes");
        CHECK(yyjson_mut_arr_size(c) == 2u && yyjson_mut_equals_str(at(c, 0), "queue") &&
              yyjson_mut_equals_str(at(c, 1), "cross_check"));
    }
    done(&x);

    /* no liveness hook (not the service): nothing is exact, and it says why */
    w->view.pev_status = NULL;
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}");
    pe = get(data(&x), "process_events");
    CHECK(exact_buckets(&x, &last) == 0u && is_null(pe, "complete_through_utc") &&
          yyjson_mut_is_str(get(pe, "complete_through_reason")));
    /* and metric=cpu has no process_events at all (P3-1) */
    done(&x);
    call_tool(&x, &w->view, "{}");
    CHECK(ok_result(&x) && get(data(&x), "process_events") == NULL && get(data(&x), "bucket_width_seconds") != NULL);
    done(&x);
    world_free(w);
}

/* `name` (owner, 2026-12-03): one process's exact times on a busy machine. Exact and
 * A-Z case-insensitive; the list, events_total and truncated are the matches', the buckets
 * count everything; no match is an answer with a note; every bad input is a tool error. */
static uint32_t bucket_starts(run *x)
{
    yyjson_mut_val *b = get(data(x), "buckets");
    uint32_t n = 0;
    size_t i;
    for (i = 0; i < yyjson_mut_arr_size(b); i++) n += (uint32_t)yyjson_mut_get_uint(get(at(b, i), "starts"));
    return n;
}

static void test_name_filter(void)
{
    world *w = world_new();
    run x;
    hist_event *r;
    yyjson_mut_val *nf, *e;
    uint32_t all_starts, i;
    static const char *const bad[] = {
        "{\"metric\":\"processes\",\"name\":\"*.exe\"}",
        "{\"metric\":\"processes\",\"name\":\"C:\\\\spinner.exe\"}",
        "{\"metric\":\"processes\",\"name\":\"spinner.exe \"}",
        "{\"metric\":\"processes\",\"name\":\"\"}",
        "{\"metric\":\"processes\",\"name\":7}",
        "{\"metric\":\"processes\",\"name\":\"a\\u0000b\"}",
        "{\"metric\":\"cpu\",\"name\":\"spinner.exe\"}",
        "{\"name\":\"spinner.exe\"}", /* the default metric is cpu */
    };
    fill(w, 0, WIDE_USUAL);
    r = ev(w, 1, HIST_EV_STARTED, true, 3100, 3160); /* the spinner: started and exited, from the session */
    r->exited = 1;
    r->has_exit_code = 1;
    hist_copy_name(r->name, "spinner.exe");
    for (i = 0; i < 40; i++) { /* the churn that pushed it out of the newest 30 (2026-12-03) */
        r = ev(w, 10u + i, HIST_EV_STARTED, true, 3300u + i * 2u, 3301u + i * 2u);
        r->exited = 1;
        hist_copy_name(r->name, "docker.exe");
    }

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}");
    CHECK(ok_result(&x));
    all_starts = bucket_starts(&x);
    CHECK(yyjson_mut_is_null(get(data(&x), "name_filter")));
    CHECK(listed_pid(&x, 1) == NULL); /* without name: cut off by the churn */
    done(&x);

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"spinner.exe\"}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-name.json");
    e = listed_pid(&x, 1);
    CHECK(e != NULL && yyjson_mut_is_str(get(e, "exited_utc")) && is_str(e, "exit_source", "etw"));
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 1 && yyjson_mut_arr_size(get(data(&x), "events")) == 1);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    nf = get(data(&x), "name_filter");
    CHECK(is_str(nf, "name", "spinner.exe") && !yyjson_mut_get_bool(get(nf, "cut")) && is_null(nf, "note"));
    CHECK(bucket_starts(&x) == all_starts); /* the buckets still count every process */
    done(&x);

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"SPINNER.EXE\"}");
    CHECK(ok_result(&x) && listed_pid(&x, 1) != NULL && is_str(get(data(&x), "name_filter"), "name", "SPINNER.EXE"));
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"spinner\"}");
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "events_total")) == 0); /* exact: no partial match */
    done(&x);

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"docker.exe\"}");
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "events_total")) == 40);
    /* Owner's test (Phase 10 item 3): name set, more than 10 matches: the default 10, events_total
     * shows the rest, and a cut at the caller's limit is not truncated (H2). */
    CHECK(yyjson_mut_arr_size(get(data(&x), "events")) == 10 && yyjson_mut_get_uint(get(data(&x), "events_shown")) == 10);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"nothere.exe\"}");
    CHECK(ok_result(&x)); /* zero matches is an answer */
    (void)json_size(&x, "history-name-none.json");
    nf = get(data(&x), "name_filter");
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 0 && yyjson_mut_arr_size(get(data(&x), "events")) == 0);
    CHECK(is_str(nf, "name", "nothere.exe") && yyjson_mut_is_str(get(nf, "note")));
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")) && bucket_starts(&x) == all_starts);
    done(&x);

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        call_tool(&x, &w->view, bad[i]);
        CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "name") != NULL);
        done(&x);
    }
    call_tool(&x, &w->view, bad[6]);
    CHECK(x.call.is_error && strstr(x.call.error_text, "only with metric=processes") != NULL);
    done(&x);
    call_tool(&x, &w->view, bad[0]);
    CHECK(x.call.is_error && strstr(x.call.error_text, "wildcard") != NULL);
    done(&x);
    world_free(w);
}

/* ---- schema 5: runs (A1), the period ending at complete_through (B1), UTC from the readings (C1) ---- */

/* An exact process from the session: started at start_s (seconds since boot), lived life_s,
 * exited with `code`. Rows must be pushed in time order, as the service writes them. */
static hist_event *etw_proc(world *w, uint32_t pid, uint32_t ppid, const char *name, const char *parent, double start_s,
                            double life_s, uint32_t code)
{
    hist_event *e = hist_slots_push(&w->ring.events);
    e->kind = (uint8_t)HIST_EV_STARTED;
    e->source = (uint8_t)HIST_SRC_ETW;
    e->exited = 1u;
    e->has_exit_code = 1u;
    e->exit_code = code;
    e->pid = pid;
    e->parent_pid = ppid;
    e->seq = 300;
    e->exit_seq = 299;
    e->create_100ns = T0 + (uint64_t)(start_s * 1e7);
    e->seen_qpc = (uint64_t)(start_s * (double)FREQ);
    e->gone_qpc = (uint64_t)((start_s + life_s) * (double)FREQ);
    e->seen_wall_100ns = e->create_100ns;
    e->gone_wall_100ns = e->create_100ns + (uint64_t)(life_s * 1e7);
    hist_copy_name(e->name, name);
    hist_copy_name(e->parent_name, parent);
    return e;
}

static yyjson_mut_val *run_named(run *x, const char *name, const char *parent)
{
    yyjson_mut_val *arr = get(data(x), "runs");
    size_t i;
    for (i = 0; i < yyjson_mut_arr_size(arr); i++) {
        yyjson_mut_val *r = at(arr, i);
        if (is_str(r, "name", name) && (parent == NULL ? is_null(r, "parent_name") : is_str(r, "parent_name", parent))) {
            return r;
        }
    }
    return NULL;
}

/* The owner's list (2026-12-03): exactly 2 and exactly 3 members, a member over 10 s, a member
 * with a snapshot time (never merged), several parents, more than 3 exit codes. */
static void test_runs_rules(void)
{
    world *w = world_new();
    run x;
    yyjson_mut_val *r, *codes;
    uint32_t pid = 5000, i;
    fill(w, 3000, SPINNER);
    /* two.exe: exactly 2, never a run */
    etw_proc(w, pid++, 10, "two.exe", "svc.exe", 3400.0, 0.2, 0);
    etw_proc(w, pid++, 10, "two.exe", "svc.exe", 3402.0, 0.2, 0);
    /* three.exe: exactly 3, a run; one more of the same name lives 10.5 s and stays listed */
    etw_proc(w, pid++, 10, "three.exe", "svc.exe", 3410.0, 0.22, 0);
    etw_proc(w, pid++, 10, "three.exe", "svc.exe", 3412.0, 0.25, 0);
    etw_proc(w, 7777, 10, "three.exe", "svc.exe", 3413.0, 10.5, 0);
    etw_proc(w, pid++, 10, "three.exe", "svc.exe", 3416.0, 0.30, 1);
    /* snap.exe: three under one parent, but one has a start from snapshots: only 2 exact, no run */
    etw_proc(w, pid++, 10, "snap.exe", "svc.exe", 3420.0, 0.2, 0);
    etw_proc(w, pid++, 10, "snap.exe", "svc.exe", 3422.0, 0.2, 0)->source = (uint8_t)HIST_SRC_SNAPSHOT;
    etw_proc(w, pid++, 10, "snap.exe", "svc.exe", 3424.0, 0.2, 0);
    /* conhost.exe under a different docker.exe each time: several parents */
    for (i = 0; i < 4; i++) etw_proc(w, pid++, 900u + i, "conhost.exe", "docker.exe", 3430.0 + 2.0 * i, 0.14, 0);
    /* codes.exe: four exit codes, 5 x 0, 3 x 9, 2 x 1, 1 x 7: three listed, the rest counted */
    {
        static const uint32_t c[] = {0, 9, 0, 1, 0, 9, 7, 0, 1, 9, 0};
        for (i = 0; i < 11; i++) etw_proc(w, pid++, 11, "codes.exe", "svc.exe", 3450.0 + 2.15 * i, 0.226, c[i]);
    }
    call_tool(&x, &w->view, "{\"metric\":\"processes\"}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-runs-rules.json");
    CHECK(yyjson_mut_get_bool(get(data(&x), "coalesce")));
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_total")) == 3u && yyjson_mut_get_uint(get(data(&x), "runs_shown")) == 3u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_omitted")) == 0u);
    /* largest first: codes (11), conhost (4), three (3) */
    CHECK(is_str(at(get(data(&x), "runs"), 0), "name", "codes.exe"));
    CHECK(is_str(at(get(data(&x), "runs"), 1), "name", "conhost.exe"));
    CHECK(is_str(at(get(data(&x), "runs"), 2), "name", "three.exe"));
    r = run_named(&x, "three.exe", "svc.exe");
    CHECK(r != NULL && yyjson_mut_get_uint(get(r, "count")) == 3u && yyjson_mut_get_uint(get(r, "parent_pid")) == 10u);
    CHECK(r != NULL && num(get(r, "every_s_median")) == 3.0 && num(get(r, "lifetime_ms_min")) == 220.0 &&
          num(get(r, "lifetime_ms_median")) == 250.0 && num(get(r, "lifetime_ms_max")) == 300.0);
    CHECK(listed_pid(&x, 7777) != NULL);                   /* over 10 s: listed on its own */
    CHECK(listed_pid(&x, 5002) == NULL);                   /* a run member: not listed */
    CHECK(listed_pid(&x, 5000) != NULL && listed_pid(&x, 5001) != NULL); /* two.exe: listed */
    CHECK(run_named(&x, "snap.exe", "svc.exe") == NULL && listed_pid(&x, 5007) != NULL);
    r = run_named(&x, "conhost.exe", "docker.exe");
    CHECK(r != NULL && is_null(r, "parent_pid") && yyjson_mut_get_uint(get(r, "parent_pids")) == 4u);
    r = run_named(&x, "codes.exe", "svc.exe");
    codes = r != NULL ? get(r, "exit_codes") : NULL;
    CHECK(codes != NULL && yyjson_mut_arr_size(codes) == 3u);
    CHECK(codes != NULL && yyjson_mut_get_uint(get(at(codes, 0), "code")) == 0u && yyjson_mut_get_uint(get(at(codes, 0), "count")) == 5u);
    CHECK(codes != NULL && yyjson_mut_get_uint(get(at(codes, 1), "code")) == 9u && yyjson_mut_get_uint(get(at(codes, 1), "count")) == 3u);
    CHECK(codes != NULL && yyjson_mut_get_uint(get(at(codes, 2), "code")) == 1u && yyjson_mut_get_uint(get(at(codes, 2), "count")) == 2u);
    CHECK(r != NULL && yyjson_mut_get_uint(get(r, "exit_codes_more")) == 1u && num(get(r, "every_s_median")) == 2.15);
    CHECK(r != NULL && yyjson_mut_get_uint(get(r, "exits_nonzero")) == 6u); /* 3 x 9, 2 x 1, 1 x 7 */
    r = run_named(&x, "three.exe", "svc.exe");
    CHECK(r != NULL && yyjson_mut_get_uint(get(r, "exits_nonzero")) == 1u);
    /* events: 2 two + 1 three over 10 s + 3 snap = 6; 18 in runs */
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 6u && yyjson_mut_get_uint(get(data(&x), "events_shown")) == 6u);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);

    /* coalesce=false: every process on its own, no runs */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"coalesce\":false}");
    CHECK(ok_result(&x) && !yyjson_mut_get_bool(get(data(&x), "coalesce")));
    CHECK(yyjson_mut_arr_size(get(data(&x), "runs")) == 0u && yyjson_mut_get_uint(get(data(&x), "events_total")) == 24u);
    /* Owner's test (Phase 10 item 3): coalesce=false keeps the default max_rows: 10 of 24 */
    CHECK(yyjson_mut_arr_size(get(data(&x), "events")) == 10u && yyjson_mut_get_uint(get(data(&x), "events_shown")) == 10u);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"coalesce\":false,\"max_rows\":30}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "events")) == 24u && listed_pid(&x, 5002) != NULL);
    done(&x);

    /* name with a run: the run of that name, and its long-lived namesake listed */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"name\":\"three.exe\"}");
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "runs_total")) == 1u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 1u && listed_pid(&x, 7777) != NULL);
    CHECK(is_null(get(data(&x), "name_filter"), "note")); /* four matched */
    done(&x);
    world_free(w);
}

/* Q2 of the client re-check (2026-12-03): five `cmd /c exit 41..45` in 77 ms are a run by the
 * A1 rule (owner: a burst is a run, like a loop). Codes 44 and 45 are not listed, so
 * exit_codes_more is 2 and exits_nonzero 5 says every one failed; coalesce=false gives the rows. */
static void test_runs_burst(void)
{
    world *w = world_new();
    run x;
    yyjson_mut_val *r;
    uint32_t i;
    fill(w, 3000, SPINNER);
    for (i = 0; i < 5; i++) etw_proc(w, 9100u + i, 47728, "cmd.exe", "powershell.exe", 3500.0 + 0.019 * i, 0.016, 41u + i);
    call_tool(&x, &w->view, "{\"metric\":\"processes\"}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-runs-burst.json");
    r = run_named(&x, "cmd.exe", "powershell.exe");
    CHECK(r != NULL && yyjson_mut_get_uint(get(r, "count")) == 5u && yyjson_mut_arr_size(get(r, "exit_codes")) == 3u);
    CHECK(r != NULL && yyjson_mut_get_uint(get(at(get(r, "exit_codes"), 0), "code")) == 41u); /* equal counts: smallest first */
    CHECK(r != NULL && yyjson_mut_get_uint(get(r, "exit_codes_more")) == 2u && yyjson_mut_get_uint(get(r, "exits_nonzero")) == 5u);
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"coalesce\":false}");
    CHECK(ok_result(&x) && listed_pid(&x, 9103) != NULL && listed_pid(&x, 9104) != NULL);
    CHECK(yyjson_mut_get_uint(get(listed_pid(&x, 9104), "exit_code")) == 45u);
    done(&x);
    world_free(w);
}

/* Phase 10 item 3 (Issue #38; owner's H1 (a) and H2, 2026-12-04): the fixed defaults (10 rows,
 * 5 runs), each input at 1 and at its maximum, out-of-range values clamped and reported, and a cut
 * at the caller's limit never truncated. 40 processes with names of their own: no runs. */
static void test_list_limits(void)
{
    world *w = world_new();
    run x;
    uint32_t i;
    char name[32];
    fill(w, 3000, SPINNER);
    for (i = 0; i < 40; i++) {
        (void)snprintf(name, sizeof name, "solo%02u.exe", (unsigned)i);
        etw_proc(w, 8000u + i, 10, name, "svc.exe", 3300.0 + 5.0 * i, 0.5, 0);
    }
    call_tool(&x, &w->view, "{\"metric\":\"processes\"}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "events")) == 10u && yyjson_mut_get_uint(get(data(&x), "events_shown")) == 10u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) >= 40u);
    CHECK(listed_pid(&x, 8039) != NULL && listed_pid(&x, 8029) == NULL); /* the newest 10 */
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "clamped")) == 0u);
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"max_rows\":1}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "events")) == 1u && listed_pid(&x, 8039) != NULL);
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"max_rows\":30}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "events")) == 30u);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"max_rows\":31,\"max_runs\":0}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "events")) == 30u);
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "clamped")) == 2u); /* 31 -> 30, 0 -> 1 */
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"max_rows\":\"ten\"}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "max_rows") != NULL);
    done(&x);
    world_free(w);
}

/* More than 8 runs: the 8 largest listed, the rest counted (owner, 2026-12-03). */
static void test_runs_over_cap(void)
{
    world *w = world_new();
    run x;
    uint32_t pid = 6000, k, i;
    char name[32];
    fill(w, 3000, SPINNER);
    for (k = 0; k < 10; k++) { /* run k has 3 + k members */
        (void)snprintf(name, sizeof name, "r%u.exe", (unsigned)k);
        for (i = 0; i < 3u + k; i++) etw_proc(w, pid++, 10, name, "svc.exe", 3400.0 + 10.0 * k + 0.5 * i, 0.1, 0);
    }
    /* The default (Phase 10 item 3): the 5 largest of 10 */
    call_tool(&x, &w->view, "{\"metric\":\"processes\"}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_total")) == 10u && yyjson_mut_get_uint(get(data(&x), "runs_shown")) == 5u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_omitted")) == 5u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_omitted_processes")) == 3u + 4u + 5u + 6u + 7u); /* r0-r4 */
    CHECK(is_str(at(get(data(&x), "runs"), 0), "name", "r9.exe") && is_str(at(get(data(&x), "runs"), 4), "name", "r5.exe"));
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated"))); /* the caller's limit (H2) */
    done(&x);
    /* max_runs at its maximum, 8 */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"max_runs\":8}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-runs-cap.json");
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_total")) == 10u && yyjson_mut_get_uint(get(data(&x), "runs_shown")) == 8u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_omitted")) == 2u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_omitted_processes")) == 3u + 4u); /* r0 and r1 */
    CHECK(is_str(at(get(data(&x), "runs"), 0), "name", "r9.exe") && is_str(at(get(data(&x), "runs"), 7), "name", "r2.exe"));
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(yyjson_mut_get_uint(get(data(&x), "events_total")) == 0u);
    done(&x);
    /* max_runs 1 */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"max_runs\":1}");
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "runs_shown")) == 1u);
    CHECK(is_str(at(get(data(&x), "runs"), 0), "name", "r9.exe"));
    done(&x);
    world_free(w);
}

/* B1: while complete_through is given, the period ends there; starts and exits after it are
 * listed and counted in after_complete_through, not in a bucket. Not given: null, as before. */
static void test_after_complete_through(void)
{
    world *w = world_new();
    run x;
    uint32_t i, starts = 0;
    fill(w, 3000, SPINNER);
    etw_proc(w, 8001, 10, "early.exe", "svc.exe", 3500.0, 1.0, 0);
    etw_proc(w, 8002, 10, "late.exe", "svc.exe", 3597.0, 1.0, 0); /* after complete_through (3595 s) */
    w->view.pev_status = fake_pev;
    memset(&next_pev, 0, sizeof next_pev);
    next_pev.live = true;
    next_pev.complete_through_qpc = 3595ull * FREQ;
    next_pev.complete_through_100ns = T0 + 3595ull * 10000000ull;
    call_tool(&x, &w->view, "{\"metric\":\"processes\"}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-after-ct.json");
    CHECK(yyjson_mut_get_uint(get(get(data(&x), "after_complete_through"), "starts")) == 1u);
    CHECK(yyjson_mut_get_uint(get(get(data(&x), "after_complete_through"), "exits")) == 1u);
    CHECK(listed_pid(&x, 8002) != NULL && listed_pid(&x, 8001) != NULL);
    for (i = 0; i < 10; i++) starts += (uint32_t)yyjson_mut_get_uint(get(at(get(data(&x), "buckets"), i), "starts"));
    CHECK_EQ_INT(starts, 1);
    done(&x);
    next_pev.live = false;
    next_pev.reason = "events lost: snapshots cover this time";
    call_tool(&x, &w->view, "{\"metric\":\"processes\"}");
    CHECK(ok_result(&x) && is_null(data(&x), "after_complete_through"));
    done(&x);
    /* metric=cpu is never shortened */
    next_pev.live = true;
    call_tool(&x, &w->view, "{}");
    {
        char want[32];
        wp_filetime_to_iso(T0 + (uint64_t)NOW * 10000000ull, want, sizeof want);
        CHECK(ok_result(&x) && yyjson_mut_equals_str(get(at(get(data(&x), "buckets"), 9), "end_utc"), want));
    }
    done(&x);
    world_free(w);
}

/* C1: every UTC from the nearest reading's own clock. A Fast Startup correction (2026-12-03,
 * COLLECTOR_NOTES 27) moved the clock 4.5 s forward at t = 3500: times before it keep what the
 * clock read then (v0.7.0 moved them all by 4.5 s), times after carry the correction. */
static void test_utc_from_readings(void)
{
    world *w = world_new();
    run x;
    size_t i;
    hist_gap *g;
    char want[32];
    fill(w, 3000, SPINNER);
    for (i = 0; i < w->ring.sys.count; i++) {
        hist_sys_row *r = hist_slots_at(&w->ring.sys, i);
        if (r->qpc >= 3500ull * FREQ) r->wall_100ns += 45000000ull; /* +4.5 s from the correction on */
    }
    g = hist_slots_push(&w->ring.gaps);
    g->from_qpc = 3480ull * FREQ;
    g->to_qpc = 3500ull * FREQ;
    g->reason = (uint8_t)HIST_GAP_SLEEP;
    call_tool(&x, &w->view, "{\"minutes_back\":10}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-utc-readings.json");
    wp_filetime_to_iso(T0 + 3480ull * 10000000ull, want, sizeof want);
    CHECK(yyjson_mut_equals_str(get(at(get(data(&x), "gaps"), 0), "from_utc"), want)); /* the clock then */
    wp_filetime_to_iso(T0 + 3500ull * 10000000ull + 45000000ull, want, sizeof want);
    CHECK(yyjson_mut_equals_str(get(at(get(data(&x), "gaps"), 0), "to_utc"), want));   /* after the correction */
    wp_filetime_to_iso(T0 + 3000ull * 10000000ull, want, sizeof want);
    CHECK(yyjson_mut_equals_str(get(at(get(data(&x), "buckets"), 0), "start_utc"), want)); /* 10 minutes back: unmoved */
    done(&x);
    world_free(w);
}

/* The worst case for metric=processes with runs (A1; limit 6 100, the owner's figure): 8 runs
 * shown (10 in all) and 22 rows, every name and parent name at the 47-byte cap, each run with one
 * parent at the largest pid and four exit codes at the largest values (three listed, the rest
 * counted), 1 600 members a run, 8 full loss periods, the session not live with the longest
 * reason. */
static void runs_worst_world(world *w, bool cut_rows)
{
    uint32_t pid = 1000000u, k, i;
    char name[64], parent[64];
    fill(w, 0, WIDE_LONGEST);
    for (k = 0; k < 10; k++) {
        wide_name(name, sizeof name, WIDE_LONGEST, 700000u + k);
        wide_name(parent, sizeof parent, WIDE_LONGEST, 800000u + k);
        for (i = 0; i < 1600u; i++) {
            etw_proc(w, pid++, UINT32_MAX, name, parent, 100.0 + 300.0 * k + 0.1777 * i, 9.9994, UINT32_MAX - (i % 4u));
        }
    }
    for (i = 0; cut_rows && i < 60; i++) { /* Issue #39: exit-only rows, each with name_cut */
        hist_event *e = hist_slots_push(&w->ring.events);
        e->kind = (uint8_t)HIST_EV_EXITED;
        e->source = (uint8_t)HIST_SRC_ETW;
        e->has_exit_code = 1u;
        e->exit_code = UINT32_MAX;
        e->pid = 400000u + i;
        e->seq = 300;
        e->create_100ns = T0 + (uint64_t)(3000u + i) * 10000000ull;
        e->seen_qpc = e->gone_qpc = (uint64_t)(3510u + i) * FREQ;
        e->gone_wall_100ns = T0 + (uint64_t)(3510u + i) * 10000000ull + 1234567u;
        (void)snprintf(name, sizeof name, "cut-name-%05u", i); /* 14 characters: the kernel's limit */
        hist_copy_name(e->name, name);
    }
    for (i = 0; !cut_rows && i < 60; i++) { /* the Phase 7 worst rows: snapshot start and exit, names at the cap */
        int half;
        for (half = 0; half < 2; half++) {
            hist_event *e = hist_slots_push(&w->ring.events);
            e->kind = (uint8_t)(half == 0 ? HIST_EV_STARTED : HIST_EV_EXITED);
            e->pid = 400000u + i;
            e->parent_pid = 300000u + i;
            e->seq = 300;
            e->create_100ns = T0 + (uint64_t)(3000u + i) * 10000000ull;
            e->seen_qpc = (uint64_t)(3500u + i + (half == 0 ? 0u : 5u)) * FREQ;
            e->gone_qpc = (uint64_t)(3510u + i) * FREQ;
            wide_name(name, sizeof name, WIDE_LONGEST, i);
            hist_copy_name(e->name, name);
            wide_name(name, sizeof name, WIDE_LONGEST, 900000u + i);
            hist_copy_name(e->parent_name, name);
        }
    }
    for (i = 0; i < 10; i++) {
        hist_pev_period *p = hist_slots_push(&w->ring.pev);
        p->kind = (uint8_t)HIST_PEV_LOSS;
        p->from_qpc = (uint64_t)(1000u + i * 300u) * FREQ;
        p->to_qpc = (uint64_t)(1100u + i * 300u) * FREQ;
        p->why = 0x3Fu;
        p->count = UINT32_MAX;
        p->unread = (uint8_t)(HIST_UNREAD_START | HIST_UNREAD_STOP);
        p->unread_start_version = 255u;
        p->unread_stop_version = 255u;
    }
    w->view.pev_status = worst_pev;
    CHECK(w->ring.events.overwritten == 0u);
}

static void test_runs_worst_size(void)
{
    world *w = world_new();
    run x;
    size_t len;
    double tokens;
    runs_worst_world(w, false);
    call_tool(&x, &w->view, "{\"minutes_back\":60,\"buckets\":20,\"metric\":\"processes\",\"max_rows\":30,"
                            "\"max_runs\":8}");
    CHECK(ok_result(&x));
    len = json_size(&x, "history-worst-runs.json");
    tokens = (double)len / CHARS_PER_TOKEN;
    (void)fprintf(stderr, "metric=processes, 8 of 10 runs and 22 of 60 rows, longest names, 8 full periods: %u characters, "
                          "about %.0f tokens (limit %.0f)\n", (unsigned)len, tokens, WORST_EVENTS_TOKENS_MAX);
    CHECK(tokens <= WORST_EVENTS_TOKENS_MAX);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_shown")) == 8u && yyjson_mut_get_uint(get(data(&x), "runs_omitted")) == 2u);
    CHECK(yyjson_mut_get_uint(get(data(&x), "runs_omitted_processes")) == 3200u);
    CHECK(yyjson_mut_arr_size(get(data(&x), "events")) == 22u && yyjson_mut_get_uint(get(data(&x), "events_total")) == 60u);
    /* 8 runs + 22 rows: the 30-entry server cap cut the rows below max_rows 30: truncated (H2) */
    CHECK(yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(yyjson_mut_arr_size(get(at(get(data(&x), "runs"), 0), "exit_codes")) == 3u);
    CHECK(yyjson_mut_get_uint(get(at(get(data(&x), "runs"), 0), "exit_codes_more")) == 400u);
    CHECK(yyjson_mut_get_uint(get(at(get(data(&x), "runs"), 0), "exits_nonzero")) == 1600u);
    CHECK(strlen(yyjson_mut_get_str(get(at(get(data(&x), "runs"), 0), "parent_name"))) == HIST_NAME_MAX - 1u);
    done(&x);
    world_free(w);
}

/* Owner's E2 (Phase 10 item 5): the same worst case with every listed row an exit-only row
 * carrying name_cut. Such a row's name is 14 characters and its parent unknown, so it cannot
 * also carry the longest names; measured against the same limit. */
static void test_name_cut_worst_size(void)
{
    world *w = world_new();
    run x;
    size_t len, i, cut = 0;
    double tokens;
    yyjson_mut_val *arr;
    runs_worst_world(w, true);
    call_tool(&x, &w->view, "{\"minutes_back\":60,\"buckets\":20,\"metric\":\"processes\",\"max_rows\":30,"
                            "\"max_runs\":8}");
    CHECK(ok_result(&x));
    len = json_size(&x, "history-worst-name-cut.json");
    tokens = (double)len / CHARS_PER_TOKEN;
    arr = get(data(&x), "events");
    for (i = 0; i < yyjson_mut_arr_size(arr); i++) {
        if (yyjson_mut_get_bool(get(at(arr, i), "name_cut"))) cut++;
    }
    (void)fprintf(stderr, "metric=processes, 8 of 10 runs and 22 of 60 rows, every row with name_cut: %u characters, "
                          "about %.0f tokens (limit %.0f)\n", (unsigned)len, tokens, WORST_EVENTS_TOKENS_MAX);
    CHECK(tokens <= WORST_EVENTS_TOKENS_MAX);
    CHECK(cut == 22u && yyjson_mut_arr_size(arr) == 22u);
    done(&x);
    world_free(w);
}

/* Issue #39 (owner's E1-E4, 2026-12-04): an exit-only row with a 14-character name and no known
 * parent carries name_cut true and a null parent_pid; every other row has no name_cut key;
 * name matches a cut row on its 14 characters (a possible match). */
static hist_event *exit_only(world *w, uint32_t pid, const char *name)
{
    hist_event *r = ev(w, pid, HIST_EV_EXITED, true, 3100u + pid, 3100u + pid);
    r->parent_pid = 0u;
    r->has_exit_code = 1u;
    hist_copy_name(r->name, name);
    return r;
}

static size_t listed_count(run *x) { return yyjson_mut_arr_size(get(data(x), "events")); }

static void test_name_cut(void)
{
    world *w = world_new();
    run x;
    yyjson_mut_val *e;
    hist_event *r;
    fill(w, 0, WIDE_USUAL);
    (void)exit_only(w, 1, "smartscreen.ex");   /* cut */
    (void)exit_only(w, 2, "short.exe");        /* parent unknown, name complete */
    r = ev(w, 3, HIST_EV_STARTED, true, 3110, 3112);
    r->exited = 1u;
    hist_copy_name(r->name, "smartscreen.exe");
    (void)exit_only(w, 4, "SearchHost.exe");   /* 14 characters, start not held: possibly cut */
    r = ev(w, 5, HIST_EV_STARTED, true, 3120, 0);
    hist_copy_name(r->name, "SearchHost.exe"); /* 14 characters, complete */
    r = ev(w, 6, HIST_EV_STARTED, false, 3100, 0); /* a snapshot start (a loss period) ... */
    hist_copy_name(r->name, "smartscreen.exe");
    (void)exit_only(w, 6, "smartscreen.ex");      /* ... then the exit alone: one row, named in full */

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10}");
    CHECK(ok_result(&x));
    (void)json_size(&x, "history-name-cut.json"); /* checked against the schema (history_schema) */
    e = listed_pid(&x, 1);
    CHECK(e != NULL && yyjson_mut_get_bool(get(e, "name_cut")) && is_null(e, "parent_pid") && is_null(e, "start_source"));
    e = listed_pid(&x, 2);
    CHECK(e != NULL && get(e, "name_cut") == NULL && is_null(e, "parent_pid"));
    e = listed_pid(&x, 3);
    CHECK(e != NULL && get(e, "name_cut") == NULL && yyjson_mut_get_uint(get(e, "parent_pid")) == 4u);
    e = listed_pid(&x, 5);
    CHECK(e != NULL && get(e, "name_cut") == NULL);
    e = listed_pid(&x, 6);
    CHECK(e != NULL && get(e, "name_cut") == NULL && is_str(e, "name", "smartscreen.exe"));
    done(&x);

    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"smartscreen.exe\"}");
    CHECK(ok_result(&x) && listed_count(&x) == 3u && listed_pid(&x, 1) != NULL && listed_pid(&x, 3) != NULL &&
          listed_pid(&x, 6) != NULL);
    done(&x);
    /* possible, not certain: the cut row 1 matches; process 6's full name is known and does not */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"SMARTSCREEN.EXX\"}");
    CHECK(ok_result(&x) && listed_count(&x) == 1u && listed_pid(&x, 1) != NULL);
    done(&x);
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"smartscreen.e\"}");
    CHECK(ok_result(&x) && listed_count(&x) == 0u); /* 13 characters: never a cut row's 14 */
    done(&x);
    /* owner's test: a 14-character name matching both a cut row and a complete one */
    call_tool(&x, &w->view, "{\"metric\":\"processes\",\"minutes_back\":10,\"name\":\"SearchHost.exe\"}");
    CHECK(ok_result(&x) && listed_count(&x) == 2u);
    e = listed_pid(&x, 4);
    CHECK(e != NULL && yyjson_mut_get_bool(get(e, "name_cut")));
    e = listed_pid(&x, 5);
    CHECK(e != NULL && get(e, "name_cut") == NULL);
    done(&x);
    world_free(w);
}

int main(void)
{
    test_top_three_minutes_ago();
    test_service_started_nulls();
    test_inputs();
    test_no_service();
    test_refresh_before_answer();
    test_sizes();
    test_exit_forms_and_sources();
    test_counts_exact();
    test_name_filter();
    test_runs_rules();
    test_runs_burst();
    test_runs_over_cap();
    test_list_limits();
    test_after_complete_through();
    test_utc_from_readings();
    test_runs_worst_size();
    test_name_cut_worst_size();
    test_name_cut();
    return CHECK_DONE();
}
