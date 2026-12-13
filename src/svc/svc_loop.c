/*
 * svc_loop.c - the service's pipe connections (svc_loop.h). Pure.
 * Tests: tests/test_svc_loop.c (a fake transport and clock).
 */
#include "svc/svc_loop.h"

#include <string.h>

#include "svc/svc_dispatch.h"
#include "tools/args.h"

static uint64_t now(const svc_loop *l)
{
    return l->ops->now_ms(l->ops->ctx);
}

static void conn_reset(svc_conn *c)
{
    c->state = CONN_IDLE;
    pipe_reader_init(&c->reader, c->buf, sizeof c->buf);
    arena_free(&c->arena);
    arena_init(&c->arena, SVC_CONN_ARENA_CAP);
    c->deadline_ms = 0;
    c->frame_started = false;
    c->identified = false;
    c->hello_ok = false;
    c->frames = 0;
    memset(&c->request, 0, sizeof c->request);
    c->seq = 0;
    c->close_after_write = false;
    c->drop = false;
}

/* Close a connection. Not while its own call runs: the call still uses its arena, so it is
 * only marked, and closed when the call returns (svc_loop_run_next). */
static void conn_close(svc_loop *l, size_t i)
{
    svc_conn *c = &l->conns[i];
    if (l->has_running && l->running == i) {
        c->drop = true;
        return;
    }
    if (c->state != CONN_IDLE) {
        l->ops->close(l->ops->ctx, i);
    }
    conn_reset(c);
}

static void conn_write(svc_loop *l, size_t i, const uint8_t *frame, size_t len, bool close_after)
{
    svc_conn *c = &l->conns[i];
    c->state = CONN_WRITING;
    c->close_after_write = close_after;
    c->deadline_ms = now(l) + SVC_WRITE_MS;
    if (l->ops->write(l->ops->ctx, i, frame, len) != WP_OK) {
        conn_close(l, i);
    }
}

/* One error frame, then close. */
static void reply_error(svc_loop *l, size_t i, bool has_id, uint32_t id, pipe_error code)
{
    uint8_t *frame = NULL;
    size_t len = 0;
    if (svc_error_frame(&l->conns[i].arena, has_id, id, code, &frame, &len) != WP_OK) {
        conn_close(l, i);
        return;
    }
    conn_write(l, i, frame, len, true);
}

/* Check the caller once per connection, before any of its bytes are parsed (design 3.1). */
static bool identified(svc_loop *l, size_t i)
{
    svc_conn *c = &l->conns[i];
    svc_refusal r;
    if (c->identified) return true;
    r = l->ops->identify(l->ops->ctx, i);
    c->identified = true;
    if (r != SVC_ACCEPT) {
        l->counts.refused++;
        log_msg(l->log, LOG_WARN, "pipe: connection %u refused: %s", (unsigned)i, svc_refusal_names[r]);
        conn_close(l, i); /* no reply: nothing is said to a caller who may not ask */
        return false;
    }
    l->counts.accepted++;
    return true;
}

static void bad(svc_loop *l, size_t i, bool has_id, uint32_t id, pipe_error e)
{
    l->counts.bad_frames++;
    log_msg(l->log, LOG_WARN, "pipe: connection %u: %s", (unsigned)i, pipe_error_codes[e]);
    reply_error(l, i, has_id, id, e);
}

static void handle_frame(svc_loop *l, size_t i, size_t body_len)
{
    svc_conn *c = &l->conns[i];
    yyjson_doc *d;
    pipe_request q;
    pipe_error e;

    memset(&q, 0, sizeof q);
    c->frames++;
    d = pipe_parse(&c->arena, c->buf, body_len);
    e = d != NULL ? pipe_decode_request(d, &q) : PIPE_ERR_BAD_FRAME;
    /* the order is fixed: a hello, then one call */
    if (e == PIPE_OK && ((c->frames == 1 && q.type != PIPE_MSG_HELLO) || (c->frames == 2 && q.type != PIPE_MSG_CALL) ||
                         c->frames > 2)) {
        e = PIPE_ERR_BAD_FRAME;
    }
    if (e != PIPE_OK) {
        bad(l, i, false, 0, e);
        return;
    }
    if (q.type == PIPE_MSG_HELLO) {
        svc_identity them;
        yyjson_alc alc = json_arena_allocator(&c->arena);
        yyjson_mut_doc *m = yyjson_mut_doc_new(&alc);
        uint8_t *frame = NULL;
        size_t len = 0;
        procev_report pev;
        memset(&pev, 0, sizeof pev);
        if (l->ops->pev != NULL) l->ops->pev(l->ops->ctx, &pev);
        them.version = q.version;
        them.version_len = q.version_len;
        them.build_id = q.build_id;
        them.build_id_len = q.build_id_len;
        c->hello_ok = svc_identity_equal(&l->self, &them);
        /* The hello is always answered with this build's identity: the proxy compares and
         * runs everything in-process on a mismatch (D17). */
        if (m == NULL || pipe_build_hello_reply(m, l->self.version, l->self.build_id, l->pid, l->ops->pev != NULL ? &pev : NULL,
                                                l->ops->write_restricted == 0 ? -1 : l->ops->write_restricted == 1) != WP_OK ||
            pipe_frame_out(&c->arena, m, PIPE_RESPONSE_MAX, &frame, &len) != WP_OK) {
            conn_close(l, i);
            return;
        }
        conn_write(l, i, frame, len, false);
        return;
    }
    if (!c->hello_ok) {
        bad(l, i, true, q.id, PIPE_ERR_VERSION); /* a call after a mismatched hello */
        return;
    }
    if (l->stopping) {
        reply_error(l, i, true, q.id, PIPE_ERR_STOPPING);
        return;
    }
    if (!svc_service_may_run(q.tool, q.tool_len, q.args)) {
        bad(l, i, true, q.id, PIPE_ERR_UNKNOWN_TOOL);
        return;
    }
    c->request = q;
    c->state = CONN_QUEUED;
    c->seq = l->next_seq++;
    c->deadline_ms = 0; /* a queued call waits as long as the calls before it */
}

void svc_loop_init(svc_loop *l, const svc_loop_ops *ops, wp_log *log, const char *version, const char *build_id,
                   uint32_t pid)
{
    size_t i;
    memset(l, 0, sizeof *l);
    l->ops = ops;
    l->log = log;
    l->self.version = version;
    l->self.version_len = strlen(version);
    l->self.build_id = build_id;
    l->self.build_id_len = strlen(build_id);
    l->pid = pid;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        arena_init(&l->conns[i].arena, SVC_CONN_ARENA_CAP);
        conn_reset(&l->conns[i]);
    }
}

void svc_loop_connected(svc_loop *l, size_t i)
{
    svc_conn *c;
    if (i >= SVC_MAX_CONNS) return;
    c = &l->conns[i];
    if (c->state != CONN_IDLE) conn_close(l, i);
    c->state = CONN_READING;
    c->deadline_ms = now(l) + SVC_FIRST_BYTE_MS;
    if (l->stopping) conn_close(l, i);
}

void svc_loop_data(svc_loop *l, size_t i, const uint8_t *data, size_t len)
{
    svc_conn *c;
    size_t used = 0, body_len;
    pipe_read_state st;
    if (i >= SVC_MAX_CONNS) return;
    c = &l->conns[i];
    if (c->state == CONN_CLOSING) {
        conn_close(l, i); /* anything after the last reply: the client is done */
        return;
    }
    if (c->state != CONN_READING) {
        if (len > 0 && identified(l, i)) conn_close(l, i); /* bytes not asked for (pipelining) */
        return;
    }
    if (len == 0) return;
    if (!c->frame_started) {
        c->frame_started = true;
        c->deadline_ms = now(l) + SVC_FRAME_MS;
    }
    st = pipe_reader_feed(&c->reader, data, len, &used);
    if (st == PIPE_NEED_MORE) return;
    if (!identified(l, i)) return;
    if (st != PIPE_FRAME_READY) {
        bad(l, i, false, 0, PIPE_ERR_TOO_LARGE); /* empty or over the cap: nothing was kept */
        return;
    }
    if (used != len) {
        bad(l, i, false, 0, PIPE_ERR_BAD_FRAME); /* a second frame before the first was answered */
        return;
    }
    body_len = c->reader.body_len;
    pipe_reader_next(&c->reader);
    c->frame_started = false;
    c->deadline_ms = 0;
    handle_frame(l, i, body_len);
}

void svc_loop_write_done(svc_loop *l, size_t i, bool ok)
{
    svc_conn *c;
    if (i >= SVC_MAX_CONNS) return;
    c = &l->conns[i];
    if (c->state != CONN_WRITING) return;
    /* While stopping, a last reply still waits for the client to read it: closing now
     * (DisconnectNamedPipe) would discard what it has not read yet, and the proxy would see a
     * broken pipe instead of "stopping" (measured 2026-11-29). Anything else just closes. */
    if (!ok || (l->stopping && !c->close_after_write)) {
        conn_close(l, i);
        return;
    }
    if (c->close_after_write) {
        c->state = CONN_CLOSING; /* let the client read the reply and close its end */
        c->deadline_ms = now(l) + SVC_WRITE_MS;
        return;
    }
    c->state = CONN_READING;
    c->deadline_ms = now(l) + SVC_FIRST_BYTE_MS;
}

void svc_loop_broken(svc_loop *l, size_t i)
{
    if (i < SVC_MAX_CONNS) conn_close(l, i);
}

void svc_loop_check_timeouts(svc_loop *l)
{
    uint64_t t = now(l);
    size_t i;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        svc_conn *c = &l->conns[i];
        if ((c->state == CONN_READING || c->state == CONN_WRITING || c->state == CONN_CLOSING) && c->deadline_ms != 0 &&
            t >= c->deadline_ms) {
            if (c->state != CONN_CLOSING) {
                l->counts.timeouts++; /* a client that never closes after its reply is only slow */
                log_msg(l->log, LOG_WARN, "pipe: connection %u timed out %s", (unsigned)i,
                        c->state == CONN_WRITING ? "while its reply was written" : "waiting for a frame");
            }
            conn_close(l, i);
        }
    }
}

bool svc_loop_run_next(svc_loop *l)
{
    size_t i, best = SVC_MAX_CONNS;
    uint32_t best_seq = 0;
    svc_conn *c;
    uint8_t *frame = NULL;
    size_t len = 0;
    uint64_t t0;
    wp_status st;

    if (l->has_running || l->stopping) return false;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        if (l->conns[i].state == CONN_QUEUED && (best == SVC_MAX_CONNS || l->conns[i].seq < best_seq)) {
            best = i;
            best_seq = l->conns[i].seq;
        }
    }
    if (best == SVC_MAX_CONNS) return false;
    c = &l->conns[best];
    c->state = CONN_RUNNING;
    l->has_running = true;
    l->running = best;
    l->abort_window = false;
    l->counts.calls++;
    t0 = now(l);
    st = l->ops->dispatch(l->ops->ctx, best, &c->arena, &c->request, &frame, &len);
    l->has_running = false;
    {
        char described[384]; /* the call's arguments, as the front-end logs them (design 10) */
        args_describe(c->request.args, described, sizeof described, l->names); /* masked (Phase 12a item 5) */
        log_msg(l->log, LOG_INFO, "pipe: call %u %.*s%s on connection %u: %llu ms%s", (unsigned)c->request.id,
                (int)c->request.tool_len, c->request.tool, described, (unsigned)best,
                (unsigned long long)(now(l) - t0), l->abort_window ? " (window aborted)" : "");
    }
    if (c->drop) {
        conn_close(l, best); /* the client left during the call */
    } else if (l->abort_window) {
        l->counts.aborted++;
        reply_error(l, best, true, c->request.id, l->abort_code);
    } else if (st != WP_OK || frame == NULL) {
        reply_error(l, best, true, c->request.id, PIPE_ERR_INTERNAL);
    } else {
        conn_write(l, best, frame, len, true);
    }
    l->abort_window = false;
    return true;
}

static void abort_running(svc_loop *l, pipe_error code)
{
    if (l->has_running && !l->abort_window) {
        l->abort_window = true;
        l->abort_code = code;
    }
}

void svc_loop_stop(svc_loop *l)
{
    size_t i;
    l->stopping = true;
    abort_running(l, PIPE_ERR_STOPPING);
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        svc_conn *c = &l->conns[i];
        if (c->state == CONN_QUEUED) {
            reply_error(l, i, true, c->request.id, PIPE_ERR_STOPPING); /* the proxy runs it in-process */
        } else if (c->state == CONN_READING) {
            conn_close(l, i); /* a CLOSING one keeps its reply until the client has read it */
        }
    }
}

bool svc_loop_draining(const svc_loop *l)
{
    size_t i;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        if (l->conns[i].state == CONN_WRITING || l->conns[i].state == CONN_CLOSING) return true;
    }
    return false;
}

void svc_loop_suspend(svc_loop *l)
{
    abort_running(l, PIPE_ERR_ABORTED_SLEEP);
}

bool svc_loop_window_aborted(const svc_loop *l)
{
    return l->has_running && l->abort_window;
}

uint64_t svc_loop_next_deadline(const svc_loop *l)
{
    uint64_t best = UINT64_MAX;
    size_t i;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        if (l->conns[i].deadline_ms != 0 && l->conns[i].deadline_ms < best) best = l->conns[i].deadline_ms;
    }
    return best;
}

void svc_loop_close_all(svc_loop *l)
{
    size_t i;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        conn_close(l, i);
    }
}
