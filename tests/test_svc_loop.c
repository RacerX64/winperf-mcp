/*
 * test_svc_loop.c - the service's pipe connections (src/svc/svc_loop.h) on a fake
 * transport and clock: the hello-then-call order, the caller check before parsing, caps,
 * every deadline, oldest-first calls one at a time, and what happens when events arrive
 * while a call's window runs (another client, the same client leaving, a stop, a sleep).
 */
#include <stdio.h>
#include <string.h>

#include "support/check.h"
#include "svc/svc_loop.h"

#define BUILD "0123456789abcdef"
#define HELLO "{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"" BUILD "\"}"
#define CALL(id, tool) "{\"v\":1,\"type\":\"call\",\"id\":" #id ",\"tool\":\"" tool "\"}"

/* ---- the fake transport ------------------------------------------------------------------- */

typedef struct fake_t {
    uint64_t now;
    svc_refusal identity[SVC_MAX_CONNS];
    unsigned identify_calls[SVC_MAX_CONNS];
    unsigned writes[SVC_MAX_CONNS], closes[SVC_MAX_CONNS];
    uint8_t last[SVC_MAX_CONNS][8192]; /* a copy of the last frame written */
    size_t last_len[SVC_MAX_CONNS];
    bool fail_write;
    unsigned dispatches;
    wp_status dispatch_status;
    uint32_t dispatched_ids[8];
    void (*during)(void); /* runs inside the dispatch: events that arrive during a window */
} fake_t;

static fake_t F;
static svc_loop L; /* 256 KiB: never on the stack (svc_loop.h) */
static wp_log LOG;

static uint64_t f_now(void *ctx) { (void)ctx; return F.now; }
static svc_refusal f_identify(void *ctx, size_t i) { (void)ctx; F.identify_calls[i]++; return F.identity[i]; }
static void f_close(void *ctx, size_t i) { (void)ctx; F.closes[i]++; }

static wp_status f_write(void *ctx, size_t i, const uint8_t *data, size_t len)
{
    (void)ctx;
    if (F.fail_write) return WP_ERR_IO;
    F.writes[i]++;
    F.last_len[i] = len < sizeof F.last[i] ? len : sizeof F.last[i];
    memcpy(F.last[i], data, F.last_len[i]);
    return WP_OK;
}

/* A result naming the tool, as svc_dispatch would build (the real one: test_svc_dispatch). */
static wp_status f_dispatch(void *ctx, size_t conn, arena *a, const pipe_request *q, uint8_t **frame, size_t *len)
{
    (void)conn;
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_mut_doc *m = yyjson_mut_doc_new(&alc);
    yyjson_mut_val *r = yyjson_mut_obj(m);
    (void)ctx;
    if (F.dispatches < 8) F.dispatched_ids[F.dispatches] = q->id;
    F.dispatches++;
    if (F.during != NULL) F.during();
    if (F.dispatch_status != WP_OK) return F.dispatch_status;
    if (r == NULL || !yyjson_mut_obj_add_strncpy(m, r, "tool", q->tool, q->tool_len) ||
        pipe_build_result(m, q->id, r) != WP_OK) {
        return WP_ERR_NOMEM;
    }
    return pipe_frame_out(a, m, PIPE_RESPONSE_MAX, frame, len);
}

static const svc_loop_ops OPS = {NULL, f_now, f_identify, f_write, f_close, f_dispatch, NULL};

static bool loop_ready;

static void reset(void)
{
    if (loop_ready) {
        svc_loop_close_all(&L); /* frees every connection's arena before the loop is set up again */
    }
    loop_ready = true;
    memset(&F, 0, sizeof F);
    F.now = 1000;
    log_init(&LOG, LOG_ERROR);
    LOG.to_stderr = 0;
    svc_loop_init(&L, &OPS, &LOG, "0.6.0", BUILD, 4321);
}

/* ---- helpers -------------------------------------------------------------------------------- */

static void send(size_t i, const char *json)
{
    uint8_t buf[4096];
    size_t n = strlen(json);
    pipe_header_put(buf, (uint32_t)n);
    memcpy(buf + PIPE_HEADER_BYTES, json, n);
    svc_loop_data(&L, i, buf, n + PIPE_HEADER_BYTES);
}

/* The last frame written on `i`, decoded as the proxy would. */
static arena reply_arena;

static pipe_error last_reply(size_t i, pipe_reply *p)
{
    arena *a = &reply_arena;
    yyjson_doc *d;
    memset(p, 0, sizeof *p);
    arena_free(a);
    arena_init(a, 1u << 20);
    if (F.last_len[i] < PIPE_HEADER_BYTES) return PIPE_ERR_COUNT;
    d = pipe_parse(a, F.last[i] + PIPE_HEADER_BYTES, F.last_len[i] - PIPE_HEADER_BYTES);
    return d != NULL ? pipe_decode_reply(d, p) : PIPE_ERR_COUNT;
}

static bool last_is_error(size_t i, pipe_error code)
{
    pipe_reply p;
    return last_reply(i, &p) == PIPE_OK && p.type == PIPE_REPLY_ERROR && p.code == code;
}

/* Connect, say hello, take the reply: the connection then waits for a call. */
static void open_conn(size_t i)
{
    pipe_reply p;
    svc_loop_connected(&L, i);
    send(i, HELLO);
    CHECK(last_reply(i, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && p.pid == 4321);
    CHECK(p.build_id_len == 16 && memcmp(p.build_id, BUILD, 16) == 0);
    svc_loop_write_done(&L, i, true);
    CHECK(L.conns[i].state == CONN_READING);
}

/* ---- tests ---------------------------------------------------------------------------------- */

static void test_happy_path(void)
{
    pipe_reply p;
    reset();
    open_conn(0);
    send(0, CALL(7, "top_processes"));
    CHECK(L.conns[0].state == CONN_QUEUED && F.dispatches == 0);
    CHECK(svc_loop_run_next(&L) && F.dispatches == 1);
    CHECK(last_reply(0, &p) == PIPE_OK && pipe_result_matches(&p, 7, "top_processes", 13));
    CHECK(L.conns[0].state == CONN_WRITING && F.closes[0] == 0);
    svc_loop_write_done(&L, 0, true);
    /* written is not yet read: the service waits for the client to close its end */
    CHECK(L.conns[0].state == CONN_CLOSING && F.closes[0] == 0);
    svc_loop_broken(&L, 0); /* the client read the reply and closed */
    CHECK(L.conns[0].state == CONN_IDLE && F.closes[0] == 1); /* one call per connection */
    CHECK(F.identify_calls[0] == 1 && L.counts.accepted == 1 && L.counts.calls == 1);
    CHECK(!svc_loop_run_next(&L));
}

/* Phase 7 (P2-2): with the pev op, the hello carries the process-event state as it is at that
 * moment; without it, the hello has no "pev" (the proxy then reports null). */
static int pev_calls;
static void f_pev(void *ctx, procev_report *out)
{
    (void)ctx;
    pev_calls++;
    out->state = PEV_STATE_RUNNING;
    out->since_100ns = 133000000000000000ull + (uint64_t)pev_calls;
}

static void test_hello_carries_pev(void)
{
    static svc_loop_ops ops;
    pipe_reply p;
    reset(); /* without the op */
    svc_loop_connected(&L, 0);
    send(0, HELLO);
    CHECK(last_reply(0, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && !p.pev.present);
    CHECK(p.write_restricted == -1); /* D14: a loop that was told nothing about its token says nothing */
    svc_loop_close_all(&L);
    { /* D14: what the service found on its own token goes out in every hello, yes or no */
        static const int found[] = {1, 2};
        size_t k;
        for (k = 0; k < 2; k++) {
            ops = OPS;
            ops.write_restricted = found[k];
            svc_loop_init(&L, &ops, &LOG, "0.6.0", BUILD, 4321);
            svc_loop_connected(&L, 0);
            send(0, HELLO);
            CHECK(last_reply(0, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && p.write_restricted == (found[k] == 1 ? 1 : 0));
            svc_loop_close_all(&L);
        }
    }
    ops = OPS;
    ops.pev = f_pev;
    svc_loop_init(&L, &ops, &LOG, "0.6.0", BUILD, 4321);
    pev_calls = 0;
    svc_loop_connected(&L, 1);
    send(1, HELLO);
    CHECK(last_reply(1, &p) == PIPE_OK && p.pev.present && p.pev.state == PEV_STATE_RUNNING && pev_calls == 1);
    CHECK(p.pev.since_100ns == 133000000000000001ull); /* read at the hello, not cached */
    svc_loop_close_all(&L);
    svc_loop_init(&L, &OPS, &LOG, "0.6.0", BUILD, 4321);
}

static void test_refused_caller(void)
{
    reset();
    F.identity[0] = SVC_REFUSE_OTHER_USER;
    svc_loop_connected(&L, 0);
    send(0, HELLO);
    CHECK(F.writes[0] == 0 && F.closes[0] == 1 && L.counts.refused == 1); /* no reply at all */
    /* checked before parsing: a refused caller's garbage is not even reported as bad */
    F.identity[1] = SVC_REFUSE_LOW_INTEGRITY;
    svc_loop_connected(&L, 1);
    send(1, "not json");
    CHECK(F.writes[1] == 0 && F.closes[1] == 1 && L.counts.bad_frames == 0 && L.counts.refused == 2);
    /* an oversized frame from a refused caller: closed, no reply */
    F.identity[2] = SVC_REFUSE_ANONYMOUS;
    svc_loop_connected(&L, 2);
    {
        uint8_t h[4];
        pipe_header_put(h, PIPE_REQUEST_MAX + 1u);
        svc_loop_data(&L, 2, h, 4);
    }
    CHECK(F.writes[2] == 0 && F.closes[2] == 1);
}

static void test_order_and_routing(void)
{
    reset();
    svc_loop_connected(&L, 0);
    send(0, CALL(1, "top_processes")); /* a call before the hello */
    CHECK(last_is_error(0, PIPE_ERR_BAD_FRAME));
    svc_loop_write_done(&L, 0, true);
    CHECK(L.conns[0].state == CONN_CLOSING);
    svc_loop_broken(&L, 0);
    CHECK(F.closes[0] == 1);

    open_conn(1);
    send(1, HELLO); /* a second hello */
    CHECK(last_is_error(1, PIPE_ERR_BAD_FRAME));

    /* tools the front-end keeps are refused here too (the proxy is not trusted) */
    open_conn(2);
    send(2, CALL(3, "startup_items"));
    CHECK(last_is_error(2, PIPE_ERR_UNKNOWN_TOOL) && F.dispatches == 0);
    open_conn(3);
    send(3, "{\"v\":1,\"type\":\"call\",\"id\":4,\"tool\":\"services_overview\",\"args\":{\"include_arguments\":true}}");
    CHECK(last_is_error(3, PIPE_ERR_UNKNOWN_TOOL) && F.dispatches == 0);
    CHECK(!svc_loop_run_next(&L));

    /* a newer protocol is "version", and a hello of another build blocks its calls */
    reset();
    svc_loop_connected(&L, 0);
    send(0, "{\"v\":2,\"type\":\"hello\"}");
    CHECK(last_is_error(0, PIPE_ERR_VERSION));
    svc_loop_connected(&L, 1);
    send(1, "{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"fedcba9876543210\"}");
    {
        pipe_reply p; /* answered with this build's identity, so the proxy can see the mismatch */
        CHECK(last_reply(1, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && memcmp(p.build_id, BUILD, 16) == 0);
    }
    svc_loop_write_done(&L, 1, true);
    send(1, CALL(5, "top_processes"));
    CHECK(last_is_error(1, PIPE_ERR_VERSION) && F.dispatches == 0);
}

static void test_caps_and_framing(void)
{
    uint8_t buf[64];
    size_t n;
    reset();
    svc_loop_connected(&L, 0);
    pipe_header_put(buf, PIPE_REQUEST_MAX + 1u);
    svc_loop_data(&L, 0, buf, 4);
    CHECK(last_is_error(0, PIPE_ERR_TOO_LARGE) && L.counts.bad_frames == 1);
    svc_loop_write_done(&L, 0, true);
    CHECK(L.conns[0].state == CONN_CLOSING && F.closes[0] == 0);
    svc_loop_data(&L, 0, buf, 4); /* anything after the last reply ends it too */
    CHECK(L.conns[0].state == CONN_IDLE && F.closes[0] == 1);

    svc_loop_connected(&L, 1);
    pipe_header_put(buf, 0);
    svc_loop_data(&L, 1, buf, 4);
    CHECK(last_is_error(1, PIPE_ERR_TOO_LARGE));

    /* a hello and a call in one write: the second frame was not asked for yet */
    svc_loop_connected(&L, 2);
    n = strlen(HELLO);
    {
        static uint8_t two[512];
        const char *c = CALL(1, "top_processes");
        size_t m = strlen(c);
        pipe_header_put(two, (uint32_t)n);
        memcpy(two + 4, HELLO, n);
        pipe_header_put(two + 4 + n, (uint32_t)m);
        memcpy(two + 8 + n, c, m);
        svc_loop_data(&L, 2, two, 8 + n + m);
    }
    CHECK(last_is_error(2, PIPE_ERR_BAD_FRAME) && F.dispatches == 0);

    /* not JSON, and JSON with an unknown key */
    svc_loop_connected(&L, 3);
    send(3, "{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"" BUILD "\",\"admin\":true}");
    CHECK(last_is_error(3, PIPE_ERR_BAD_FRAME));

    /* one byte at a time is fine */
    reset();
    svc_loop_connected(&L, 0);
    n = strlen(HELLO);
    pipe_header_put(buf, (uint32_t)n);
    {
        size_t k;
        for (k = 0; k < 4; k++) svc_loop_data(&L, 0, buf + k, 1);
        for (k = 0; k < n; k++) svc_loop_data(&L, 0, (const uint8_t *)HELLO + k, 1);
    }
    CHECK(F.writes[0] == 1 && L.conns[0].state == CONN_WRITING);
}

static void test_deadlines(void)
{
    reset();
    svc_loop_connected(&L, 0);
    F.now += SVC_FIRST_BYTE_MS - 1;
    svc_loop_check_timeouts(&L);
    CHECK(F.closes[0] == 0);
    F.now += 1;
    svc_loop_check_timeouts(&L);
    CHECK(F.closes[0] == 1 && L.counts.timeouts == 1);

    /* a frame must be complete 5 s after its first byte */
    svc_loop_connected(&L, 1);
    {
        uint8_t h[4];
        pipe_header_put(h, 10);
        svc_loop_data(&L, 1, h, 2);
    }
    CHECK(svc_loop_next_deadline(&L) == F.now + SVC_FRAME_MS);
    F.now += SVC_FRAME_MS;
    svc_loop_check_timeouts(&L);
    CHECK(F.closes[1] == 1);

    /* a client that does not take its reply */
    svc_loop_connected(&L, 2);
    send(2, HELLO);
    F.now += SVC_WRITE_MS;
    svc_loop_check_timeouts(&L);
    CHECK(F.closes[2] == 1 && L.counts.timeouts == 3);

    /* a client that never closes after its last reply: closed after 10 s, not counted as a timeout */
    reset();
    svc_loop_connected(&L, 0);
    send(0, CALL(1, "top_processes"));
    svc_loop_write_done(&L, 0, true);
    CHECK(L.conns[0].state == CONN_CLOSING && svc_loop_next_deadline(&L) == F.now + SVC_WRITE_MS);
    F.now += SVC_WRITE_MS - 1;
    svc_loop_check_timeouts(&L);
    CHECK(L.conns[0].state == CONN_CLOSING);
    F.now += 1;
    svc_loop_check_timeouts(&L);
    CHECK(L.conns[0].state == CONN_IDLE && F.closes[0] == 1 && L.counts.timeouts == 0);

    /* a queued call waits as long as it must */
    open_conn(3);
    send(3, CALL(1, "top_processes"));
    F.now += 600000;
    svc_loop_check_timeouts(&L);
    CHECK(L.conns[3].state == CONN_QUEUED && svc_loop_next_deadline(&L) == UINT64_MAX);
}

static void test_oldest_first(void)
{
    reset();
    open_conn(2);
    send(2, CALL(20, "top_processes"));
    open_conn(0);
    send(0, CALL(10, "system_snapshot"));
    open_conn(1);
    send(1, CALL(15, "process_detail"));
    CHECK(svc_loop_run_next(&L) && svc_loop_run_next(&L) && svc_loop_run_next(&L) && !svc_loop_run_next(&L));
    CHECK(F.dispatched_ids[0] == 20 && F.dispatched_ids[1] == 10 && F.dispatched_ids[2] == 15);
}

/* ---- inside a window ------------------------------------------------------------------------ */

static unsigned during_runs;

static void during_other_client(void)
{
    during_runs++;
    CHECK(!svc_loop_run_next(&L)); /* one call at a time (D10) */
    open_conn(1);                  /* another client is served meanwhile */
    send(1, CALL(2, "top_processes"));
    CHECK(L.conns[1].state == CONN_QUEUED);
    CHECK(!svc_loop_window_aborted(&L));
}

static void during_client_leaves(void)
{
    svc_loop_broken(&L, 0); /* the client of the running call goes away */
    CHECK(L.conns[0].state == CONN_RUNNING && F.closes[0] == 0); /* its arena is still in use */
}

static void during_stop(void)
{
    svc_loop_stop(&L);
    CHECK(svc_loop_window_aborted(&L));
}

static void during_sleep(void)
{
    svc_loop_suspend(&L);
    CHECK(svc_loop_window_aborted(&L));
}

static void test_window(void)
{
    pipe_reply p;
    reset();
    F.during = during_other_client;
    open_conn(0);
    send(0, CALL(1, "top_processes"));
    CHECK(svc_loop_run_next(&L) && during_runs == 1);
    CHECK(last_reply(0, &p) == PIPE_OK && pipe_result_matches(&p, 1, "top_processes", 13));
    F.during = NULL;
    CHECK(svc_loop_run_next(&L) && F.dispatched_ids[1] == 2); /* the one queued meanwhile */

    reset();
    F.during = during_client_leaves;
    open_conn(0);
    send(0, CALL(1, "top_processes"));
    CHECK(svc_loop_run_next(&L));
    CHECK(L.conns[0].state == CONN_IDLE && F.closes[0] == 1 && F.writes[0] == 1); /* only the hello reply */

    /* a stop: the running call, a queued one and a waiting connection each end correctly */
    reset();
    F.during = during_stop;
    open_conn(0);
    send(0, CALL(1, "top_processes"));
    open_conn(1);
    send(1, CALL(2, "top_processes"));
    open_conn(2);
    CHECK(svc_loop_run_next(&L));
    CHECK(last_is_error(0, PIPE_ERR_STOPPING) && L.counts.aborted == 1);
    CHECK(last_is_error(1, PIPE_ERR_STOPPING)); /* the proxy runs it in-process */
    CHECK(L.conns[2].state == CONN_IDLE && F.closes[2] == 1);
    CHECK(!svc_loop_run_next(&L) && F.dispatches == 1);
    svc_loop_connected(&L, 3); /* no new clients while stopping */
    CHECK(L.conns[3].state == CONN_IDLE && F.closes[3] == 1);
    /* the "stopping" replies wait for their clients to read them and close */
    CHECK(svc_loop_draining(&L));
    svc_loop_write_done(&L, 0, true);
    CHECK(L.conns[0].state == CONN_CLOSING && F.closes[0] == 0);
    svc_loop_stop(&L); /* a second stop request changes nothing */
    CHECK(L.conns[0].state == CONN_CLOSING && F.closes[0] == 0);
    svc_loop_broken(&L, 0); /* the client read it and closed its end */
    CHECK(L.conns[0].state == CONN_IDLE && F.closes[0] == 1);
    CHECK(svc_loop_draining(&L)); /* connection 1 is still writing */
    svc_loop_close_all(&L);
    CHECK(L.conns[1].state == CONN_IDLE && !svc_loop_draining(&L));

    reset();
    F.during = during_sleep;
    open_conn(0);
    send(0, CALL(9, "cpu_core_activity"));
    CHECK(svc_loop_run_next(&L) && last_is_error(0, PIPE_ERR_ABORTED_SLEEP));
    CHECK(last_reply(0, &p) == PIPE_OK && p.has_id && p.id == 9);
    CHECK(!svc_loop_window_aborted(&L)); /* the next call starts clean */
}

static void test_failures(void)
{
    reset();
    open_conn(0);
    send(0, CALL(1, "top_processes"));
    F.dispatch_status = WP_ERR_NOMEM;
    CHECK(svc_loop_run_next(&L) && last_is_error(0, PIPE_ERR_INTERNAL));

    reset();
    svc_loop_connected(&L, 0);
    F.fail_write = true;
    send(0, HELLO);
    CHECK(L.conns[0].state == CONN_IDLE && F.closes[0] == 1);

    reset();
    open_conn(0);
    svc_loop_stop(&L); /* a waiting connection is closed by the stop */
    CHECK(F.closes[0] == 1);
}

int main(void)
{
    test_happy_path();
    test_hello_carries_pev();
    test_refused_caller();
    test_order_and_routing();
    test_caps_and_framing();
    test_deadlines();
    test_oldest_first();
    test_window();
    test_failures();
    svc_loop_close_all(&L);
    arena_free(&reply_arena);
    return CHECK_DONE();
}
