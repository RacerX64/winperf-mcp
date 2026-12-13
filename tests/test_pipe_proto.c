/*
 * test_pipe_proto.c - the pipe's wire format (src/svc/pipe_proto.h): framing with every
 * split, the caps checked before anything is kept, strict request and reply checking, and
 * round trips of every message the two sides build.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "support/check.h"
#include "svc/pipe_proto.h"

static arena A;

static yyjson_doc *parse(const char *json)
{
    return pipe_parse(&A, (const uint8_t *)json, strlen(json));
}

static pipe_error req(const char *json, pipe_request *r)
{
    yyjson_doc *d = parse(json);
    memset(r, 0, sizeof *r); /* defined even when the text is not JSON */
    if (d == NULL) return PIPE_ERR_COUNT; /* not JSON: a distinct value for the checks */
    return pipe_decode_request(d, r);
}

static pipe_error rep(const char *json, pipe_reply *r)
{
    yyjson_doc *d = parse(json);
    memset(r, 0, sizeof *r);
    if (d == NULL) return PIPE_ERR_COUNT;
    return pipe_decode_reply(d, r);
}

static void test_header(void)
{
    uint8_t b[4];
    pipe_header_put(b, 0x01020304u);
    CHECK(b[0] == 4 && b[1] == 3 && b[2] == 2 && b[3] == 1); /* lowest byte first */
    CHECK(pipe_header_get(b) == 0x01020304u);
    pipe_header_put(b, 0xFFFFFFFFu);
    CHECK(pipe_header_get(b) == 0xFFFFFFFFu);
    pipe_header_put(b, 0);
    CHECK(pipe_header_get(b) == 0);
}

static void test_reader(void)
{
    static uint8_t buf[16 + 1];
    uint8_t stream[64];
    pipe_reader r;
    size_t used, i, n;
    pipe_read_state st = PIPE_NEED_MORE;

    /* two frames, "abc" and "hello", back to back, fed one byte at a time */
    pipe_header_put(stream, 3); memcpy(stream + 4, "abc", 3);
    pipe_header_put(stream + 7, 5); memcpy(stream + 11, "hello", 5);
    n = 16;
    pipe_reader_init(&r, buf, 16);
    for (i = 0; i < 7; i++) {
        st = pipe_reader_feed(&r, stream + i, 1, &used);
        CHECK(used == 1);
    }
    CHECK(st == PIPE_FRAME_READY && r.body_len == 3 && memcmp(buf, "abc", 3) == 0);
    st = pipe_reader_feed(&r, stream + 7, 1, &used); /* not taken until next() */
    CHECK(st == PIPE_FRAME_READY && used == 0);
    pipe_reader_next(&r);
    st = pipe_reader_feed(&r, stream + 7, n - 7, &used);
    CHECK(st == PIPE_FRAME_READY && used == 9 && r.body_len == 5 && memcmp(buf, "hello", 5) == 0);

    /* both frames in one read: the first is taken, the rest left for later */
    pipe_reader_init(&r, buf, 16);
    st = pipe_reader_feed(&r, stream, n, &used);
    CHECK(st == PIPE_FRAME_READY && used == 7);
    pipe_reader_next(&r);
    st = pipe_reader_feed(&r, stream + used, n - used, &used);
    CHECK(st == PIPE_FRAME_READY && used == 9);

    /* exactly the cap is accepted */
    pipe_reader_init(&r, buf, 16);
    pipe_header_put(stream, 16); memset(stream + 4, 'x', 16);
    CHECK(pipe_reader_feed(&r, stream, 20, &used) == PIPE_FRAME_READY && used == 20);

    /* the cap plus one: refused at the header, before any body byte is kept */
    buf[0] = 0x5A;
    pipe_reader_init(&r, buf, 16);
    pipe_header_put(stream, 17);
    CHECK(pipe_reader_feed(&r, stream, 21, &used) == PIPE_FRAME_TOO_LARGE && used == 4 && buf[0] == 0x5A);
    CHECK(pipe_reader_feed(&r, stream, 21, &used) == PIPE_FRAME_TOO_LARGE && used == 0); /* stays broken */
    pipe_reader_next(&r);
    CHECK(r.state == PIPE_FRAME_TOO_LARGE);

    /* a claimed 4 GiB costs nothing either */
    pipe_reader_init(&r, buf, 16);
    pipe_header_put(stream, 0xFFFFFFFFu);
    CHECK(pipe_reader_feed(&r, stream, 4, &used) == PIPE_FRAME_TOO_LARGE);

    /* an empty frame is a broken peer */
    pipe_reader_init(&r, buf, 16);
    pipe_header_put(stream, 0);
    CHECK(pipe_reader_feed(&r, stream, 4, &used) == PIPE_FRAME_EMPTY);

    /* a partial header waits */
    pipe_reader_init(&r, buf, 16);
    pipe_header_put(stream, 3);
    CHECK(pipe_reader_feed(&r, stream, 2, &used) == PIPE_NEED_MORE && used == 2);
    CHECK(pipe_reader_feed(&r, stream + 2, 0, &used) == PIPE_NEED_MORE && used == 0);
}

static void test_requests(void)
{
    pipe_request r;
    CHECK(req("{\"v\":1,\"type\":\"hello\",\"version\":\"0.6.0\",\"build_id\":\"0123456789abcdef\"}", &r) == PIPE_OK);
    CHECK(r.type == PIPE_MSG_HELLO && r.version_len == 5 && memcmp(r.version, "0.6.0", 5) == 0 && r.build_id_len == 16);

    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":7,\"tool\":\"top_processes\",\"args\":{\"top_n\":3},"
              "\"ctx\":{\"foreground_pid\":1234}}", &r) == PIPE_OK);
    CHECK(r.type == PIPE_MSG_CALL && r.id == 7 && r.tool_len == 13 && yyjson_is_obj(r.args));
    CHECK(r.has_foreground_pid && !r.foreground_pid_invalid && r.foreground_pid == 1234);
    CHECK(req("{\"type\":\"call\",\"v\":1,\"id\":4294967295,\"tool\":\"history\"}", &r) == PIPE_OK);
    CHECK(r.id == 4294967295u && r.args == NULL && !r.has_foreground_pid);

    /* the version comes first: a newer message is "version", never misread */
    CHECK(req("{\"type\":\"call\",\"id\":1,\"tool\":\"x\"}", &r) == PIPE_ERR_VERSION);
    CHECK(req("{\"v\":2,\"type\":\"subscribe\"}", &r) == PIPE_ERR_VERSION);
    CHECK(req("{\"v\":\"1\",\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\"}", &r) == PIPE_ERR_VERSION);
    CHECK(req("{\"v\":1.0,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\"}", &r) == PIPE_ERR_VERSION);
    CHECK(req("{\"v\":-1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\"}", &r) == PIPE_ERR_VERSION);

    /* exact keys, no duplicates */
    CHECK(req("{\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\",\"x\":0}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"hello\",\"version\":\"a\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\",\"tool\":\"b\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\",\"version\":\"b\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"Call\",\"id\":1,\"tool\":\"a\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("[1]", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\"", &r) == PIPE_ERR_COUNT);           /* not JSON */
    CHECK(req("{\"v\":1,\"type\":\"c\xff\"}", &r) == PIPE_ERR_COUNT);        /* invalid UTF-8 */

    /* ids, tool names, args, ctx */
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":-1,\"tool\":\"a\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":4294967296,\"tool\":\"a\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"tool\":\"a\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"Top\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a b\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"\"}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\\u0000\"}", &r) == PIPE_ERR_BAD_FRAME);
    {
        char json[160], name[PIPE_TOOL_MAX + 2];
        memset(name, 'a', sizeof name - 1);
        name[sizeof name - 1] = '\0'; /* 65 characters: one over the cap */
        CHECK(strlen(name) == PIPE_TOOL_MAX + 1);
        (void)snprintf(json, sizeof json, "{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"%s\"}", name);
        CHECK(req(json, &r) == PIPE_ERR_BAD_FRAME);
        name[PIPE_TOOL_MAX] = '\0'; /* exactly the cap */
        (void)snprintf(json, sizeof json, "{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"%s\"}", name);
        CHECK(req(json, &r) == PIPE_OK);
    }
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\",\"args\":[]}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\",\"ctx\":{\"session\":1}}", &r) == PIPE_ERR_BAD_FRAME);
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\",\"ctx\":5}", &r) == PIPE_ERR_BAD_FRAME);
    /* a bad foreground pid is noted, not fatal: the field is null with a degraded[] entry */
    CHECK(req("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\",\"ctx\":{\"foreground_pid\":-5}}", &r) == PIPE_OK);
    CHECK(r.has_foreground_pid && r.foreground_pid_invalid && r.foreground_pid == 0);
    CHECK(req("{\"v\":1,\"type\":\"hello\",\"version\":\"0.6 0\",\"build_id\":\"b\"}", &r) == PIPE_ERR_BAD_FRAME);
}

static yyjson_doc *round_trip(yyjson_mut_doc *m, size_t max)
{
    uint8_t *frame;
    size_t len, used;
    static uint8_t buf[PIPE_RESPONSE_MAX];
    pipe_reader r;
    if (pipe_frame_out(&A, m, max, &frame, &len) != WP_OK) return NULL;
    pipe_reader_init(&r, buf, max);
    if (pipe_reader_feed(&r, frame, len, &used) != PIPE_FRAME_READY || used != len) return NULL;
    return pipe_parse(&A, buf, r.body_len);
}

static void test_round_trips(void)
{
    yyjson_alc alc = json_arena_allocator(&A);
    yyjson_mut_doc *m = yyjson_mut_doc_new(&alc);
    yyjson_mut_val *result;
    yyjson_doc *d;
    pipe_request q;
    pipe_reply p;
    uint8_t *frame;
    size_t len;

    /* C note: a local variable in C starts with whatever bytes were in that memory. q and p
     * are only read after a decode filled them, but MSVC cannot prove it through the &&
     * chains below (warning C4701), so they start zeroed. */
    memset(&q, 0, sizeof q);
    memset(&p, 0, sizeof p);

    /* proxy -> service */
    CHECK(pipe_build_hello(m, "0.6.0", "0123456789abcdef") == WP_OK);
    d = round_trip(m, PIPE_REQUEST_MAX);
    CHECK(d != NULL && pipe_decode_request(d, &q) == PIPE_OK && q.type == PIPE_MSG_HELLO);
    d = parse("{\"top_n\":3,\"sort_by\":\"cpu\"}");
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_call(m, 9, "top_processes", 13, yyjson_doc_get_root(d), true, 4321) == WP_OK);
    d = round_trip(m, PIPE_REQUEST_MAX);
    CHECK(d != NULL && pipe_decode_request(d, &q) == PIPE_OK && q.id == 9 && q.foreground_pid == 4321);
    CHECK(q.tool_len == 13 && memcmp(q.tool, "top_processes", 13) == 0 && yyjson_get_uint(yyjson_obj_get(q.args, "top_n")) == 3);
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_call(m, 1, "history", 7, NULL, false, 0) == WP_OK);
    d = round_trip(m, PIPE_REQUEST_MAX);
    CHECK(d != NULL && pipe_decode_request(d, &q) == PIPE_OK && q.args == NULL && !q.has_foreground_pid);

    /* service -> proxy */
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_hello_reply(m, "0.6.0", "0123456789abcdef", 4242, NULL, -1) == WP_OK);
    d = round_trip(m, PIPE_RESPONSE_MAX);
    CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && p.pid == 4242);
    CHECK(!p.pev.present); /* an older service's hello: still read (D17 reports the mismatch) */
    CHECK(p.write_restricted == -1); /* D14: no "wr" sent, none read */
    {
        static const int sent[] = {1, 0};
        size_t k;
        for (k = 0; k < 2; k++) { /* the service's own finding about its token, through the wire */
            m = yyjson_mut_doc_new(&alc);
            CHECK(pipe_build_hello_reply(m, "0.6.0", "0123456789abcdef", 4242, NULL, sent[k]) == WP_OK);
            d = round_trip(m, PIPE_RESPONSE_MAX);
            CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && p.write_restricted == sent[k]);
        }
    }
    { /* Phase 7: the process-event state, every field through the wire */
        procev_report r;
        memset(&r, 0, sizeof r);
        r.present = true;
        r.state = PEV_STATE_FAILED;
        r.win_error = 1450u;
        r.step = 1u;
        r.since_100ns = 133000000000000000ull;
        r.unread_n = 2u;
        r.unread_id[0] = 1u;
        r.unread_version[0] = 5u;
        r.unread_id[1] = 2u;
        r.unread_version[1] = 0u;
        r.unread_more = true;
        m = yyjson_mut_doc_new(&alc);
        CHECK(pipe_build_hello_reply(m, "0.6.0", "0123456789abcdef", 4242, &r, -1) == WP_OK);
        d = round_trip(m, PIPE_RESPONSE_MAX);
        CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.type == PIPE_REPLY_HELLO && p.pev.present);
        CHECK(p.pev.state == PEV_STATE_FAILED && p.pev.win_error == 1450u && p.pev.step == 1u &&
              p.pev.since_100ns == 133000000000000000ull);
        CHECK(p.pev.unread_n == 2u && p.pev.unread_id[0] == 1u && p.pev.unread_version[0] == 5u &&
              p.pev.unread_id[1] == 2u && p.pev.unread_version[1] == 0u && p.pev.unread_more);
        r.unread_n = 200u; /* more than the cap: only PROCEV_REPORT_UNREAD_MAX are sent */
        m = yyjson_mut_doc_new(&alc);
        CHECK(pipe_build_hello_reply(m, "0.6.0", "0123456789abcdef", 4242, &r, -1) == WP_OK);
        d = round_trip(m, PIPE_RESPONSE_MAX);
        CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.pev.unread_n == PROCEV_REPORT_UNREAD_MAX);
    }
    m = yyjson_mut_doc_new(&alc);
    result = yyjson_mut_obj(m);
    CHECK(yyjson_mut_obj_add_str(m, result, "tool", "top_processes"));
    CHECK(pipe_build_result(m, 9, result) == WP_OK);
    d = round_trip(m, PIPE_RESPONSE_MAX);
    CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.type == PIPE_REPLY_RESULT);
    CHECK(pipe_result_matches(&p, 9, "top_processes", 13));
    CHECK(!pipe_result_matches(&p, 8, "top_processes", 13));  /* another call's result */
    CHECK(!pipe_result_matches(&p, 9, "process_detail", 14)); /* another tool's result */
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_tool_error(m, 3, "invalid input pid: must be 0 to 4294967295 (got -1)") == WP_OK);
    d = round_trip(m, PIPE_RESPONSE_MAX);
    CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.type == PIPE_REPLY_TOOL_ERROR && p.id == 3);
    CHECK(!pipe_result_matches(&p, 3, "process_detail", 14));
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_error(m, false, 0, PIPE_ERR_TOO_LARGE) == WP_OK);
    d = round_trip(m, PIPE_RESPONSE_MAX);
    CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.type == PIPE_REPLY_ERROR && !p.has_id &&
          p.code == PIPE_ERR_TOO_LARGE);
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_error(m, true, 5, PIPE_OK) == WP_OK); /* never "ok" on the wire */
    d = round_trip(m, PIPE_RESPONSE_MAX);
    CHECK(d != NULL && pipe_decode_reply(d, &p) == PIPE_OK && p.code == PIPE_ERR_INTERNAL && p.id == 5);

    /* over the cap: refused when writing */
    m = yyjson_mut_doc_new(&alc);
    CHECK(pipe_build_hello(m, "0.6.0", "0123456789abcdef") == WP_OK);
    CHECK(pipe_frame_out(&A, m, 10, &frame, &len) == WP_ERR_TOO_BIG && frame == NULL);
}

static void test_replies_strict(void)
{
    pipe_reply p;
    CHECK(rep("{\"v\":1,\"type\":\"result\",\"id\":1,\"result\":[]}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"result\",\"result\":{}}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"result\",\"id\":1,\"result\":{},\"extra\":1}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"error\",\"code\":\"teapot\"}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"error\",\"id\":\"1\",\"code\":\"busy\"}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"tool_error\",\"id\":1,\"text\":\"\"}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\"}", &p) == PIPE_ERR_BAD_FRAME); /* no pid */
    CHECK(rep("{\"v\":3,\"type\":\"hello\"}", &p) == PIPE_ERR_VERSION);
    /* "pev", as strictly as the rest */
#define H "{\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\",\"pid\":1,\"pev\":"
#define OKP "\"win_error\":0,\"step\":0,\"since_100ns\":0,\"unread\":[],\"unread_more\":false"
    CHECK(rep(H "{\"state\":\"running\"," OKP "}}", &p) == PIPE_OK && p.pev.present && p.pev.state == PEV_STATE_RUNNING);
    CHECK(rep(H "{\"state\":\"stopped\"," OKP "}}", &p) == PIPE_ERR_BAD_FRAME);     /* not a state */
    CHECK(rep(H "{\"state\":\"running\"," OKP ",\"x\":1}}", &p) == PIPE_ERR_BAD_FRAME); /* an unknown key */
    CHECK(rep(H "{\"state\":\"running\"}}", &p) == PIPE_ERR_BAD_FRAME);               /* fields missing */
    CHECK(rep(H "[]}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep("{\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\",\"pid\":1,\"wr\":true}", &p) == PIPE_OK && p.write_restricted == 1);
    CHECK(rep("{\"v\":1,\"type\":\"hello\",\"version\":\"a\",\"build_id\":\"b\",\"pid\":1,\"wr\":1}", &p) == PIPE_ERR_BAD_FRAME); /* not a boolean */
    CHECK(rep(H "{\"state\":\"failed\",\"win_error\":-1,\"step\":0,\"since_100ns\":0,\"unread\":[],\"unread_more\":false}}", &p) ==
          PIPE_ERR_BAD_FRAME);
    CHECK(rep(H "{\"state\":\"failed\",\"win_error\":0,\"step\":256,\"since_100ns\":0,\"unread\":[],\"unread_more\":false}}", &p) ==
          PIPE_ERR_BAD_FRAME);
    CHECK(rep(H "{\"state\":\"running\",\"win_error\":0,\"step\":0,\"since_100ns\":0,\"unread\":[{\"id\":1,\"version\":256}],"
                "\"unread_more\":false}}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep(H "{\"state\":\"running\",\"win_error\":0,\"step\":0,\"since_100ns\":0,\"unread\":[{\"id\":70000,\"version\":1}],"
                "\"unread_more\":false}}", &p) == PIPE_ERR_BAD_FRAME);
    CHECK(rep(H "{\"state\":\"running\",\"win_error\":0,\"step\":0,\"since_100ns\":0,"
                "\"unread\":[{\"id\":1,\"version\":1},{\"id\":1,\"version\":2},{\"id\":1,\"version\":3},{\"id\":1,\"version\":4},"
                "{\"id\":1,\"version\":5},{\"id\":1,\"version\":6},{\"id\":1,\"version\":7},{\"id\":1,\"version\":8},"
                "{\"id\":1,\"version\":9}],\"unread_more\":false}}", &p) == PIPE_ERR_BAD_FRAME); /* 9 > 8 */
    CHECK(rep(H "{\"state\":\"running\",\"win_error\":0,\"step\":0,\"since_100ns\":0,\"unread\":[],\"unread_more\":1}}", &p) ==
          PIPE_ERR_BAD_FRAME);
#undef H
#undef OKP
    CHECK(rep("{\"v\":1,\"type\":\"call\",\"id\":1,\"tool\":\"a\"}", &p) == PIPE_ERR_BAD_FRAME); /* a request */
    CHECK(rep("{\"v\":1,\"type\":\"error\",\"id\":2,\"code\":\"stopping\"}", &p) == PIPE_OK && p.code == PIPE_ERR_STOPPING);
}

int main(void)
{
    arena_init(&A, 8u * 1024u * 1024u);
    test_header();
    test_reader();
    test_requests();
    test_round_trips();
    test_replies_strict();
    arena_free(&A);
    return CHECK_DONE();
}
