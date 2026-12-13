/*
 * fuzz_pipe.c - the fuzz target for the service's pipe protocol (src/svc/pipe_proto.h),
 * the parser that runs as SYSTEM (design 11.2). Arbitrary bytes go through the frame
 * reader, the JSON parser and the request checks, then the service's reply is built,
 * written as a frame and read back by the proxy's checks.
 *
 * It aborts when a rule breaks:
 *   - a reply the service builds must pass the proxy's own checks (both sides agree);
 *   - a call that passed the checks, built again by the proxy's encoder, must decode to the
 *     same id, tool and foreground pid (encode and decode are inverses);
 *   - a call the routing policy keeps in the front-end must never get a result;
 *   - every frame is also read as the proxy reads the service's replies; a hello whose "pev"
 *     (Phase 7) passes the checks stays within its limits, and built again it reads back the
 *     same (the proxy trusts the service no more than the service trusts the proxy).
 * Under AddressSanitizer any memory error stops it too.
 *
 * Accepted calls run through the real dispatcher (svc_dispatch) and tool handlers on the
 * fake collectors, as fuzz_server.c does for MCP.
 *
 * Input layout: byte 0 bits 0-2 pick the read size (1 byte up to 64 KiB), bit 6 says the
 * rest is a raw byte stream (headers included) instead of lines that the target frames
 * itself, bit 7 sends the stream through the connection state machine (svc_loop, with a
 * fake transport) instead of frame by frame; byte 1 picks the arena size (256 bytes up to
 * 4 MiB, for the out-of-memory paths).
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "core/arena.h"
#include "fuzz/fuzz_target.h"
#include "support/collector_ops_fake.h"
#include "svc/pipe_proto.h"
#include "svc/svc_dispatch.h"
#include "svc/svc_loop.h"
#include "svc/svc_policy.h"

#define STREAM_MAX (64u * 1024u)

static const char *const seeds[] = {
    "{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"0123456789abcdef\"}\n"
    "{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"top_processes\",\"args\":{\"top_n\":3,\"sort_by\":\"cpu\"},"
    "\"ctx\":{\"foreground_pid\":1234}}\n",
    "{\"v\":1,\"type\":\"call\",\"id\":4294967295,\"tool\":\"history\",\"args\":{\"minutes_back\":3}}\n"
    "{\"v\":1,\"type\":\"call\",\"id\":2,\"tool\":\"startup_items\",\"args\":{\"include_arguments\":true}}\n",
    "{\"v\":1,\"type\":\"call\",\"id\":3,\"tool\":\"services_overview\",\"args\":{\"include_arguments\":true}}\n"
    "{\"v\":1,\"type\":\"call\",\"id\":4,\"tool\":\"services_overview\",\"args\":{\"include_arguments\":false}}\n",
    "{\"v\":2,\"type\":\"subscribe\"}\n{\"v\":1,\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\"}\n"
    "{\"v\":1,\"type\":\"call\",\"id\":-1,\"tool\":\"a\",\"ctx\":{\"foreground_pid\":-5}}\n",
    "{\"v\":1,\"type\":\"call\",\"id\":5,\"tool\":\"process_detail\",\"args\":{\"pid\":4,\"include_thread_modules\":true},"
    "\"ctx\":{\"foreground_pid\":4294967296}}\n[]\n\n{\"v\":1,\"type\":\"hello\",\"version\":\"\\u0000\",\"build_id\":\"x\"}\n",
    /* Phase 7: service hellos with the process-event state, as the proxy receives them */
    "{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"0123456789abcdef\",\"pid\":4321,\"pev\":{\"state\":"
    "\"failed\",\"win_error\":1450,\"step\":1,\"since_100ns\":133000000000000000,\"unread\":[{\"id\":1,\"version\":5},"
    "{\"id\":2,\"version\":0}],\"unread_more\":true}}\n",
    "{\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\",\"pid\":0,\"pev\":{\"state\":\"running\",\"win_error\":0,"
    "\"step\":0,\"since_100ns\":0,\"unread\":[],\"unread_more\":false}}\n",
};
#define TEXT_SEEDS (sizeof seeds / sizeof seeds[0])

/* Seeds 0..TEXT_SEEDS-1 are the lines above; the next TEXT_SEEDS are the same, already
 * framed, for raw mode. */
const size_t fuzz_seed_count = TEXT_SEEDS * 2u;

static size_t frame_lines(const char *text, size_t n, uint8_t *out, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < n) {
        const char *nl = memchr(text + i, '\n', n - i);
        size_t len = nl != NULL ? (size_t)(nl - (text + i)) : n - i;
        if (o + PIPE_HEADER_BYTES + len > cap) break;
        pipe_header_put(out + o, (uint32_t)len);
        memcpy(out + o + PIPE_HEADER_BYTES, text + i, len);
        o += PIPE_HEADER_BYTES + len;
        i += len + (nl != NULL ? 1u : 0u);
    }
    return o;
}

size_t fuzz_seed(size_t i, const unsigned char **data)
{
    static uint8_t framed[TEXT_SEEDS][2048];
    static size_t framed_len[TEXT_SEEDS];
    size_t k = i % TEXT_SEEDS;
    if (i < TEXT_SEEDS) {
        *data = (const unsigned char *)seeds[k];
        return strlen(seeds[k]);
    }
    if (framed_len[k] == 0) {
        framed_len[k] = frame_lines(seeds[k], strlen(seeds[k]), framed[k], sizeof framed[k]);
    }
    *data = framed[k];
    return framed_len[k];
}

static const size_t chunk_sizes[] = {1, 2, 3, 5, 64, 4096, 65536, 65536};
static const size_t arena_caps[] = {256, 1024, 4096, 16384, 65536, 262144, 1048576, 4u * 1048576u};

/* Read back what the service would send, as the proxy does; abort when the proxy would
 * refuse a reply the service built, or when an expected result is not recognised. */
static void check_reply(arena *a, yyjson_mut_doc *m, const pipe_request *q, bool expect_result)
{
    uint8_t *frame;
    size_t len;
    yyjson_doc *d;
    pipe_reply p;
    wp_status st = pipe_frame_out(a, m, PIPE_RESPONSE_MAX, &frame, &len);
    if (st == WP_ERR_NOMEM) return;
    if (st != WP_OK || len < PIPE_HEADER_BYTES || pipe_header_get(frame) != len - PIPE_HEADER_BYTES) abort();
    d = pipe_parse(a, frame + PIPE_HEADER_BYTES, len - PIPE_HEADER_BYTES);
    if (d == NULL) return; /* out of memory while parsing */
    if (pipe_decode_reply(d, &p) != PIPE_OK) abort();
    if (expect_result && !pipe_result_matches(&p, q->id, q->tool, q->tool_len)) abort();
}

/* The proxy's encoder must produce exactly what the service's decoder accepted. */
static void check_reencode(arena *a, const pipe_request *q)
{
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_mut_doc *m = yyjson_mut_doc_new(&alc);
    uint8_t *frame;
    size_t len;
    yyjson_doc *d;
    pipe_request r;
    bool fp = q->has_foreground_pid && !q->foreground_pid_invalid;
    wp_status st;
    if (m == NULL) return;
    st = pipe_build_call(m, q->id, q->tool, q->tool_len, q->args, fp, q->foreground_pid);
    if (st == WP_ERR_NOMEM) return;
    if (st != WP_OK) abort();
    st = pipe_frame_out(a, m, PIPE_RESPONSE_MAX, &frame, &len);
    if (st == WP_ERR_NOMEM) return;
    if (st != WP_OK) abort();
    if ((d = pipe_parse(a, frame + PIPE_HEADER_BYTES, len - PIPE_HEADER_BYTES)) == NULL) return;
    if (pipe_decode_request(d, &r) != PIPE_OK || r.type != PIPE_MSG_CALL || r.id != q->id || r.tool_len != q->tool_len ||
        memcmp(r.tool, q->tool, q->tool_len) != 0 || r.has_foreground_pid != fp ||
        (fp && r.foreground_pid != q->foreground_pid) || (r.args == NULL) != (q->args == NULL)) {
        abort();
    }
}

static wp_log fuzz_log;
static tool_ctx fuzz_tools;

static void tools_ready(void)
{
    static bool done;
    if (!done) {
        log_init(&fuzz_log, LOG_ERROR);
        fuzz_log.to_stderr = 0;
        done = true;
    }
    fake_reset();
    tool_ctx_init(&fuzz_tools, &collector_ops_fake, &fuzz_log);
}

/* Run an accepted call as the service does and read the reply as the proxy does: a reply
 * that does not decode, a result for a tool the routing keeps in the front-end, or a result
 * that is not this call's, aborts. */
static void dispatch_and_check(arena *a, const pipe_request *q)
{
    uint8_t *frame = NULL;
    size_t len = 0;
    yyjson_doc *d;
    pipe_reply p;
    wp_status st;
    tools_ready();
    st = svc_dispatch(&fuzz_tools, &fuzz_log, a, q, 1u, &frame, &len);
    tool_ctx_close(&fuzz_tools);
    if (st == WP_ERR_NOMEM) return;
    if (st != WP_OK || frame == NULL || pipe_header_get(frame) != len - PIPE_HEADER_BYTES) abort();
    if ((d = pipe_parse(a, frame + PIPE_HEADER_BYTES, len - PIPE_HEADER_BYTES)) == NULL) return;
    if (pipe_decode_reply(d, &p) != PIPE_OK) abort();
    if (p.type == PIPE_REPLY_RESULT &&
        (!svc_service_may_run(q->tool, q->tool_len, q->args) || !pipe_result_matches(&p, q->id, q->tool, q->tool_len))) {
        abort();
    }
}

/* ---- the connection state machine with a fake transport (bit 7) -------------------------- */

static svc_loop fuzz_loop; /* 256 KiB: static, never on the stack */
static bool loop_writing;

static uint64_t l_now(void *ctx) { (void)ctx; return 1000; }
static svc_refusal l_identify(void *ctx, size_t i) { (void)ctx; (void)i; return SVC_ACCEPT; }
static void l_close(void *ctx, size_t i) { (void)ctx; (void)i; loop_writing = false; }

/* Every frame the service writes must decode as the proxy reads it. */
static wp_status l_write(void *ctx, size_t i, const uint8_t *data, size_t len)
{
    arena a;
    yyjson_doc *d;
    pipe_reply p;
    (void)ctx;
    (void)i;
    if (len < PIPE_HEADER_BYTES || pipe_header_get(data) != len - PIPE_HEADER_BYTES) abort();
    arena_init(&a, 4u << 20);
    d = pipe_parse(&a, data + PIPE_HEADER_BYTES, len - PIPE_HEADER_BYTES);
    if (d == NULL || pipe_decode_reply(d, &p) != PIPE_OK) abort();
    arena_free(&a);
    loop_writing = true;
    return WP_OK;
}

static wp_status l_dispatch(void *ctx, size_t conn, arena *a, const pipe_request *q, uint8_t **frame, size_t *len)
{
    (void)conn;
    wp_status st;
    (void)ctx;
    tools_ready();
    st = svc_dispatch(&fuzz_tools, &fuzz_log, a, q, 1u, frame, len);
    tool_ctx_close(&fuzz_tools);
    return st;
}

static const svc_loop_ops loop_ops = {NULL, l_now, l_identify, l_write, l_close, l_dispatch, NULL};

/* The end of the frame starting at `start` (its header's length), clamped to the stream. */
static size_t frame_end(const uint8_t *stream, size_t len, size_t start)
{
    uint64_t end;
    if (len - start < PIPE_HEADER_BYTES) return len;
    end = (uint64_t)start + PIPE_HEADER_BYTES + pipe_header_get(stream + start);
    return end > len ? len : (size_t)end;
}

/* Bytes are fed in reads of `chunk`, but never past the end of the current frame: a proxy
 * sends its call only after the hello reply, so one read never holds two frames (a read that
 * does is refused, and test_svc_loop checks that). */
static void through_loop(const uint8_t *stream, size_t len, size_t chunk)
{
    size_t pos = 0, end;
    tools_ready();
    tool_ctx_close(&fuzz_tools);
    svc_loop_init(&fuzz_loop, &loop_ops, &fuzz_log, "0.6.0", "0123456789abcdef", 4321);
    loop_writing = false;
    svc_loop_connected(&fuzz_loop, 0);
    {
        /* a correct hello first, so the fuzzed bytes reach the call path (hellos themselves
         * are fuzzed frame by frame, and their errors are in test_svc_loop) */
        static const char hello[] = "{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"0123456789abcdef\"}";
        uint8_t h[sizeof hello - 1u + PIPE_HEADER_BYTES];
        pipe_header_put(h, (uint32_t)(sizeof hello - 1u));
        memcpy(h + PIPE_HEADER_BYTES, hello, sizeof hello - 1u);
        svc_loop_data(&fuzz_loop, 0, h, sizeof h);
        if (!loop_writing) abort(); /* a correct hello is always answered */
        loop_writing = false;
        svc_loop_write_done(&fuzz_loop, 0, true);
    }
    end = frame_end(stream, len, 0);
    while (pos < len && fuzz_loop.conns[0].state != CONN_IDLE) {
        size_t n;
        if (pos == end) end = frame_end(stream, len, pos);
        n = end - pos < chunk ? end - pos : chunk;
        svc_loop_data(&fuzz_loop, 0, stream + pos, n);
        pos += n;
        while (svc_loop_run_next(&fuzz_loop)) {
            /* run every queued call */
        }
        if (loop_writing) {
            loop_writing = false;
            svc_loop_write_done(&fuzz_loop, 0, true);
        }
    }
    svc_loop_close_all(&fuzz_loop);
    /* the loop's arenas are freed by close_all (conn_reset); nothing may stay running */
    if (fuzz_loop.has_running) abort();
}

/* The same frame read as the proxy reads a reply (Phase 7: the hello's "pev"). */
static void as_reply(const uint8_t *body, size_t n, size_t cap)
{
    arena a;
    yyjson_alc alc;
    yyjson_mut_doc *m;
    yyjson_doc *d;
    pipe_reply p, back;
    uint8_t *frame;
    size_t len;
    uint8_t i;
    arena_init(&a, cap);
    d = pipe_parse(&a, body, n);
    if (d == NULL || pipe_decode_reply(d, &p) != PIPE_OK || p.type != PIPE_REPLY_HELLO || !p.pev.present) {
        arena_free(&a);
        return;
    }
    if (p.pev.unread_n > PROCEV_REPORT_UNREAD_MAX || p.pev.state > PEV_STATE_FAILED) abort();
    alc = json_arena_allocator(&a);
    m = yyjson_mut_doc_new(&alc);
    if (m == NULL || pipe_build_hello_reply(m, "0.6.0", "0123456789abcdef", p.pid, &p.pev, (int)(p.pid % 3u) - 1) != WP_OK ||
        pipe_frame_out(&a, m, PIPE_RESPONSE_MAX, &frame, &len) != WP_OK) {
        arena_free(&a); /* out of memory in a small arena: not a finding */
        return;
    }
    d = pipe_parse(&a, frame + PIPE_HEADER_BYTES, len - PIPE_HEADER_BYTES);
    if (d == NULL) { /* out of memory again: the small arenas are there to test that */
        arena_free(&a);
        return;
    }
    if (pipe_decode_reply(d, &back) != PIPE_OK || !back.pev.present || back.pev.state != p.pev.state ||
        back.pev.win_error != p.pev.win_error || back.pev.step != p.pev.step || back.pev.since_100ns != p.pev.since_100ns ||
        back.pev.unread_n != p.pev.unread_n || back.pev.unread_more != p.pev.unread_more) {
        abort();
    }
    for (i = 0; i < p.pev.unread_n; i++) {
        if (back.pev.unread_id[i] != p.pev.unread_id[i] || back.pev.unread_version[i] != p.pev.unread_version[i]) abort();
    }
    arena_free(&a);
}

/* One frame, as the service handles it. */
static void handle(const uint8_t *body, size_t n, size_t cap)
{
    arena a;
    yyjson_alc alc;
    yyjson_mut_doc *m;
    yyjson_doc *d;
    pipe_request q;
    pipe_error e = PIPE_ERR_BAD_FRAME;

    memset(&q, 0, sizeof q);
    arena_init(&a, cap);
    alc = json_arena_allocator(&a);
    if ((m = yyjson_mut_doc_new(&alc)) == NULL) {
        arena_free(&a);
        return;
    }
    d = pipe_parse(&a, body, n);
    if (d != NULL) {
        e = pipe_decode_request(d, &q);
    }
    if (d != NULL && e == PIPE_OK && q.type == PIPE_MSG_HELLO) {
        if (pipe_build_hello_reply(m, "0.6.0", "0123456789abcdef", 4321, NULL, -1) == WP_OK) check_reply(&a, m, &q, false);
    } else if (d != NULL && e == PIPE_OK) {
        check_reencode(&a, &q);
        dispatch_and_check(&a, &q);
    } else if (pipe_build_error(m, false, 0, e) == WP_OK) {
        check_reply(&a, m, &q, false);
    }
    arena_free(&a);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static uint8_t stream[STREAM_MAX];
    static uint8_t body[PIPE_REQUEST_MAX];
    pipe_reader r;
    size_t chunk, cap, len, pos = 0, used;

    if (size < 2) return 0;
    chunk = chunk_sizes[data[0] & 7u];
    cap = arena_caps[data[1] & 7u];
    if ((data[0] & 0x40u) != 0) {
        len = size - 2 < STREAM_MAX ? size - 2 : STREAM_MAX;
        memcpy(stream, data + 2, len);
    } else {
        len = frame_lines((const char *)data + 2, size - 2, stream, STREAM_MAX);
    }
    if ((data[0] & 0x80u) != 0) {
        through_loop(stream, len, chunk);
        return 0;
    }
    pipe_reader_init(&r, body, sizeof body);
    while (pos < len) {
        size_t n = len - pos < chunk ? len - pos : chunk;
        pipe_read_state st = pipe_reader_feed(&r, stream + pos, n, &used);
        pos += used;
        if (st == PIPE_FRAME_READY) {
            handle(body, r.body_len, cap);
            as_reply(body, r.body_len, cap);
            pipe_reader_next(&r);
        } else if (st != PIPE_NEED_MORE) {
            break; /* empty or oversized: the service disconnects */
        } else if (used == 0) {
            break;
        }
    }
    return 0;
}
