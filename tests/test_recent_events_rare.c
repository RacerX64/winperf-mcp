/*
 * test_recent_events_rare.c - recent_events' 30-day lookback at error or critical severity
 * (Phase 12a item 4; build\p12a-batch5.md C6 and C7 with the engineering team's conditions,
 * 2026-12-06), against hand-made events (collector_ops_fake).
 *
 *   - Both sides of the line: error and critical reach 43 200 minutes without event ids; warning
 *     and info are still clamped to 1 440 and reported in clamped[] (condition 2).
 *   - A log with far more errors than the read limit: the read stops at 20 000, truncated is set,
 *     degraded[] says how to read fewer, and following that advice finds the rare group that the
 *     limit hid (condition 1). The fake stops a log at the limit as eventlog_win.c does, so the
 *     work is bounded by the limit, not by the log.
 *   - The ordering is unchanged: a rare device group sorts below a busy one, and top_n 50 or
 *     providers reach it (C7's rule).
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/text.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_recent_events;

#define FT_MIN 600000000ull /* one minute in FILETIME units (100 ns) */
#define T0 134402226000000000ull
#define LIMIT 20000u        /* recent_events.c's MAX_EVENTS_PER_LOG, as TOOLS.md states it */
#define NOISY 25000u        /* more errors in one log than the limit */
#define ALL (NOISY + 64u)

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
    x->st = tool_recent_events.handler(&x->call);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k1, const char *k2)
{
    yyjson_mut_val *v = yyjson_mut_obj_get(o, k1);
    return k2 != NULL ? yyjson_mut_obj_get(v, k2) : v;
}

static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static size_t clamped_count(run *x) { return yyjson_mut_arr_size(get(x->call.structured, "clamped", NULL)); }
static bool truncated(run *x) { return yyjson_mut_get_bool(get(x->call.structured, "truncated", NULL)); }
static uint64_t group_count(run *x) { return yyjson_mut_get_uint(get(x->call.structured, "data", "group_count")); }

static size_t degraded_with(run *x, const char *text)
{
    yyjson_mut_val *arr = get(x->call.structured, "degraded", NULL), *item;
    size_t n = 0, i, max;
    yyjson_mut_arr_foreach(arr, i, max, item) {
        const char *reason = yyjson_mut_get_str(yyjson_mut_obj_get(item, "reason"));
        if (reason != NULL && strstr(reason, text) != NULL) n++;
    }
    return n;
}

/* The rank (1-based) of the group `provider` + `id` among the groups shown; 0 when not shown. */
static size_t rank_of(run *x, const char *provider, uint32_t id)
{
    yyjson_mut_val *arr = get(x->call.structured, "data", "groups"), *g;
    size_t i, max;
    yyjson_mut_arr_foreach(arr, i, max, g) {
        const char *p = yyjson_mut_get_str(yyjson_mut_obj_get(g, "provider"));
        if (p != NULL && strcmp(p, provider) == 0 && yyjson_mut_get_uint(yyjson_mut_obj_get(g, "event_id")) == id) {
            return i + 1u;
        }
    }
    return 0;
}

/* The sum of the counts of the groups shown from `log`. */
static uint64_t counted_in(run *x, const char *log)
{
    yyjson_mut_val *arr = get(x->call.structured, "data", "groups"), *g;
    size_t i, max;
    uint64_t n = 0;
    yyjson_mut_arr_foreach(arr, i, max, g) {
        const char *l = yyjson_mut_get_str(yyjson_mut_obj_get(g, "log"));
        if (l != NULL && strcmp(l, log) == 0) n += yyjson_mut_get_uint(yyjson_mut_obj_get(g, "count"));
    }
    return n;
}

static ev_record evs[ALL];

static void put(size_t i, ev_log log, const char *provider, uint32_t id, uint8_t level, uint64_t minutes_ago)
{
    evs[i].log = log;
    (void)text_clean(evs[i].provider, sizeof evs[i].provider, provider, strlen(provider), 127, 0);
    evs[i].event_id = id;
    evs[i].level_raw = level;
    evs[i].time_filetime = T0 - minutes_ago * FT_MIN;
    evs[i].record_id = (uint64_t)ALL + 1000u - i;
}

/* A month like the owner's, scaled: 24 busy error groups (DCOM-like, 30 down to 7 events each)
 * newest, then the two device groups, older and rare: nvlddmkm 153 x4 (16 days ago) and
 * rt640x64 2 x2 (7 days ago). Newest first, as the reader delivers them. */
static size_t load_month(void)
{
    static char names[24][32];
    size_t n = 0, g, k;
    memset(evs, 0, sizeof evs);
    for (g = 0; g < 24u; g++) {
        (void)snprintf(names[g], sizeof names[g], "Busy-Provider-%02u", (unsigned)g);
        for (k = 0; k < 30u - g; k++) {
            put(n, EV_LOG_SYSTEM, names[g], 1000u + (uint32_t)g, 2, 60u + n);
            n++;
        }
    }
    put(n++, EV_LOG_SYSTEM, "rt640x64", 2, 2, 7u * 1440u);
    put(n++, EV_LOG_SYSTEM, "rt640x64", 2, 2, 7u * 1440u + 1u);
    for (k = 0; k < 4u; k++) put(n++, EV_LOG_SYSTEM, "nvlddmkm", 153, 2, 16u * 1440u + k);
    put(n++, EV_LOG_SYSTEM, "Microsoft-Windows-Kernel-Power", 41, 1, 7u * 1440u + 3u); /* critical */
    put(n++, EV_LOG_SYSTEM, "Some-Info", 7, 4, 10u);                                  /* info */
    put(n++, EV_LOG_SYSTEM, "Some-Warning", 8, 3, 20u);                              /* warning */
    fake.events = evs;
    fake.messages = NULL;
    fake.event_count = n;
    fake.apply_period = true;
    fake.now_ms = T0 / 10000u;
    return n;
}

/* Condition 2: both sides of the line. */
static void test_the_line(void)
{
    static const struct { const char *args; uint32_t used; size_t clamped; } cases[] = {
        {"{\"severity\":\"error\",\"minutes_back\":43200}", 43200u, 0u},
        {"{\"severity\":\"critical\",\"minutes_back\":43200}", 43200u, 0u},
        {"{\"severity\":\"error\",\"minutes_back\":43201}", 43200u, 1u},  /* past 30 days */
        {"{\"severity\":\"error\",\"minutes_back\":1441}", 1441u, 0u},    /* past 24 h: allowed now */
        {"{\"severity\":\"error\",\"minutes_back\":43200,\"logs\":[\"System\",\"Setup\"]}", 43200u, 0u},
        {"{\"severity\":\"error\",\"minutes_back\":43200,\"providers\":[\"rt640x64\"]}", 43200u, 0u},
        {"{\"severity\":\"warning\",\"minutes_back\":43200}", 1440u, 1u}, /* as today */
        {"{\"severity\":\"info\",\"minutes_back\":43200}", 1440u, 1u},
        {"{\"minutes_back\":43200}", 1440u, 1u},                          /* the default, warning */
        {"{\"severity\":\"warning\",\"minutes_back\":1440}", 1440u, 0u},  /* on the line */
        {"{\"severity\":\"warning\",\"minutes_back\":1441}", 1440u, 1u},  /* one past it */
        {"{\"severity\":\"info\",\"minutes_back\":43200,\"providers\":[\"rt640x64\"]}", 1440u, 1u},
        {"{\"severity\":\"warning\",\"minutes_back\":43200,\"event_ids\":[2]}", 43200u, 0u}, /* ids, as before */
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        run x;
        fake_reset();
        (void)load_month();
        call_tool(&x, cases[i].args);
        CHECK(ok_result(&x));
        if (fake.last_query.minutes_back != cases[i].used || clamped_count(&x) != cases[i].clamped) {
            (void)fprintf(stderr, "line case %u: minutes_back %u, clamped %u\n", (unsigned)i,
                          (unsigned)fake.last_query.minutes_back, (unsigned)clamped_count(&x));
            CHECK(0);
        }
        if (cases[i].clamped == 1u) {
            yyjson_mut_val *c = yyjson_mut_arr_get(get(x.call.structured, "clamped", NULL), 0);
            CHECK(strcmp(yyjson_mut_get_str(get(c, "input", NULL)), "minutes_back") == 0);
            CHECK(yyjson_mut_get_uint(get(c, "used", NULL)) == cases[i].used);
        }
        done(&x);
    }
}

/* C6 and C7 on a month: the device groups are found in 30 days and missed in 24 hours; they sort
 * below the busy ones (the ordering is unchanged); top_n 50 or providers reach them. */
static void test_month_and_ordering(void)
{
    run x;
    fake_reset();
    (void)load_month();
    call_tool(&x, "{\"severity\":\"error\"}"); /* 30 minutes: nothing of the devices */
    CHECK(ok_result(&x) && rank_of(&x, "rt640x64", 2) == 0u && rank_of(&x, "nvlddmkm", 153) == 0u);
    done(&x);

    fake_reset();
    (void)load_month();
    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200}"); /* top_n 20 */
    CHECK(ok_result(&x) && group_count(&x) == 27u && !truncated(&x));
    CHECK(rank_of(&x, "Microsoft-Windows-Kernel-Power", 41) == 1u); /* severity first */
    CHECK(rank_of(&x, "Busy-Provider-00", 1000) == 2u);             /* then count */
    CHECK(rank_of(&x, "rt640x64", 2) == 0u && rank_of(&x, "nvlddmkm", 153) == 0u); /* below the cut */
    done(&x);

    fake_reset();
    (void)load_month();
    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200,\"top_n\":50}"); /* the rule: raise top_n */
    CHECK(ok_result(&x) && group_count(&x) == 27u);
    CHECK(rank_of(&x, "nvlddmkm", 153) == 26u && rank_of(&x, "rt640x64", 2) == 27u); /* last, by count */
    done(&x);

    fake_reset();
    (void)load_month();
    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200,\"providers\":[\"rt640x64\",\"nvlddmkm\"]}");
    CHECK(ok_result(&x) && group_count(&x) == 2u);
    CHECK(rank_of(&x, "nvlddmkm", 153) == 1u && rank_of(&x, "rt640x64", 2) == 2u);
    done(&x);
}

/* Condition 1: far more errors than the read limit, newest first, with the device group older
 * than the 20 000th. */
static void test_read_limit(void)
{
    run x;
    size_t n = 0, k;
    fake_reset();
    memset(evs, 0, sizeof evs);
    for (k = 0; k < NOISY; k++) put(n++, EV_LOG_SYSTEM, "Noisy-Driver", 10010, 2, 1u + k / 4u);
    put(n++, EV_LOG_SYSTEM, "rt640x64", 2, 2, 20u * 1440u);
    put(n++, EV_LOG_SYSTEM, "rt640x64", 2, 2, 20u * 1440u + 1u);
    put(n++, EV_LOG_APPLICATION, "Application Error", 1000, 2, 30u);
    fake.events = evs;
    fake.event_count = n;
    fake.apply_period = true;
    fake.now_ms = T0 / 10000u;
    fake.enforce_read_limit = true;

    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200}");
    CHECK(ok_result(&x));
    CHECK(counted_in(&x, "System") == LIMIT);                  /* read stopped at the limit */
    CHECK(truncated(&x));
    CHECK_EQ_INT(degraded_with(&x, "stopped after 20000 events; counts are lower bounds"), 1);
    CHECK_EQ_INT(degraded_with(&x, "narrow with logs or event_ids, or a shorter minutes_back"), 1);
    CHECK(rank_of(&x, "rt640x64", 2) == 0u);              /* hidden by the limit */
    CHECK(rank_of(&x, "Application Error", 1000) != 0u);  /* the other log still read */
    done(&x);

    /* providers alone does not read fewer (compared after reading): still limited, as it says */
    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200,\"providers\":[\"rt640x64\"]}");
    CHECK(ok_result(&x) && truncated(&x) && rank_of(&x, "rt640x64", 2) == 0u);
    done(&x);

    /* the advice: event_ids, which Windows filters on, reads only the device's events */
    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200,\"event_ids\":[2]}");
    CHECK(ok_result(&x) && !truncated(&x) && rank_of(&x, "rt640x64", 2) == 1u);
    CHECK(degraded_with(&x, "counts are lower bounds") == 0u);
    done(&x);

    /* the advice: one log at a time, so the log that is not flooded is read whole */
    call_tool(&x, "{\"severity\":\"error\",\"minutes_back\":43200,\"logs\":[\"Application\"]}");
    CHECK(ok_result(&x) && !truncated(&x) && group_count(&x) == 1u);
    done(&x);
}

int main(void)
{
    test_the_line();
    test_month_and_ordering();
    test_read_limit();
    return CHECK_DONE();
}
