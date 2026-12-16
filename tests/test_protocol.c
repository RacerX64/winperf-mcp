/*
 * test_protocol.c - scripted request sequences against the dispatcher, both eras, plus
 * malformed input. Every reply line is checked for being valid JSON-RPC.
 */
#include <stdlib.h>
#include <string.h>

#include <yyjson.h>

#include "core/log.h"
#include "mcp/server.h"
#include "support/check.h"

#define META "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\"," \
             "\"io.modelcontextprotocol/clientCapabilities\":{}," \
             "\"io.modelcontextprotocol/clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}"

/* ---- capture ------------------------------------------------------------------------ */

typedef struct capture {
    char *buf;
    size_t len;
    size_t cap;
    size_t writes;
} capture;

static wp_status capture_write(void *ctx, const char *data, size_t len)
{
    capture *c = ctx;
    if (c->len + len + 1 > c->cap) {
        size_t cap = (c->len + len + 1) * 2;
        char *grown = realloc(c->buf, cap);
        if (grown == NULL) return WP_ERR_NOMEM;
        c->buf = grown;
        c->cap = cap;
    }
    memcpy(c->buf + c->len, data, len);
    c->len += len;
    c->buf[c->len] = '\0';
    c->writes++;
    return WP_OK;
}

typedef struct harness {
    wp_log log;
    capture cap;
    mcp_server server;
    yyjson_doc *last;      /* parsed last reply, or NULL if the message produced none */
} harness;

static void h_init(harness *h)
{
    rpc_out out;
    memset(h, 0, sizeof *h);
    log_init(&h->log, LOG_ERROR);
    out.write = capture_write;
    out.ctx = &h->cap;
    mcp_server_init(&h->server, &h->log, out);
}

static void h_free(harness *h)
{
    yyjson_doc_free(h->last);
    free(h->cap.buf);
}

/*
 * Check one reply line against the JSON-RPC response rules: one line, ends in '\n',
 * parses, jsonrpc == "2.0", has id (string/integer/null), exactly one of result/error,
 * error has an integer code and a string message.
 */
static yyjson_doc *check_reply_line(const char *line, size_t len)
{
    yyjson_doc *doc;
    yyjson_val *root, *id, *result, *error;

    CHECK(len >= 2 && line[len - 1] == '\n');
    CHECK(memchr(line, '\n', len - 1) == NULL);
    CHECK(memchr(line, '\r', len) == NULL);
    doc = yyjson_read(line, len - 1, 0);
    CHECK(doc != NULL);
    if (doc == NULL) return NULL;
    root = yyjson_doc_get_root(doc);
    CHECK(yyjson_is_obj(root));
    CHECK(yyjson_equals_str(yyjson_obj_get(root, "jsonrpc"), "2.0"));
    id = yyjson_obj_get(root, "id");
    CHECK(id != NULL && (yyjson_is_str(id) || yyjson_is_int(id) || yyjson_is_null(id)));
    result = yyjson_obj_get(root, "result");
    error = yyjson_obj_get(root, "error");
    CHECK((result != NULL) != (error != NULL));
    if (result != NULL) {
        CHECK(yyjson_is_obj(result));
        CHECK(!yyjson_is_null(id));
    }
    if (error != NULL) {
        CHECK(yyjson_is_int(yyjson_obj_get(error, "code")));
        CHECK(yyjson_is_str(yyjson_obj_get(error, "message")));
    }
    CHECK(yyjson_obj_size(root) == 3);
    return doc;
}

/* Send one message. Returns the number of reply lines (0 or 1); the reply is in h->last. */
static size_t send(harness *h, const char *msg)
{
    size_t before = h->cap.len;
    size_t lines = 0;
    size_t i;

    yyjson_doc_free(h->last);
    h->last = NULL;
    CHECK(mcp_handle_message(&h->server, msg, strlen(msg)) == WP_OK);
    for (i = before; i < h->cap.len; i++) {
        if (h->cap.buf[i] == '\n') lines++;
    }
    CHECK(lines <= 1);
    if (lines == 1) {
        h->last = check_reply_line(h->cap.buf + before, h->cap.len - before);
    }
    return lines;
}

static yyjson_val *reply(harness *h) { return h->last ? yyjson_doc_get_root(h->last) : NULL; }

/* Dotted path lookup: "result.serverInfo.name". Array index segments are numbers. */
static yyjson_val *at(harness *h, const char *path)
{
    yyjson_val *v = reply(h);
    char seg[64];
    const char *p = path;
    while (v != NULL && *p != '\0') {
        size_t n = strcspn(p, ".");
        if (n >= sizeof seg) return NULL;
        memcpy(seg, p, n);
        seg[n] = '\0';
        if (yyjson_is_arr(v)) {
            v = yyjson_arr_get(v, (size_t)strtoul(seg, NULL, 10));
        } else {
            v = yyjson_obj_get(v, seg);
        }
        p += n;
        if (*p == '.') p++;
    }
    return v;
}

static bool str_at(harness *h, const char *path, const char *expect)
{
    return yyjson_equals_str(at(h, path), expect);
}

static long long int_at(harness *h, const char *path)
{
    yyjson_val *v = at(h, path);
    return yyjson_is_int(v) ? (long long)yyjson_get_sint(v) : -999999;
}

static bool is_error(harness *h, int code)
{
    return int_at(h, "error.code") == code;
}

/* ---- legacy sequence ---------------------------------------------------------------- */

static void test_legacy(void)
{
    harness h;
    h_init(&h);

    /* Before initialize, tools need _meta. */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}") == 1);
    CHECK(is_error(&h, -32602));

    /* ping is fine before initialize */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":\"p\",\"method\":\"ping\"}") == 1);
    CHECK(yyjson_obj_size(at(&h, "result")) == 0);
    CHECK(str_at(&h, "id", "p"));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
                   "\"protocolVersion\":\"2025-11-25\",\"capabilities\":{},"
                   "\"clientInfo\":{\"name\":\"legacy\",\"version\":\"1\"}}}") == 1);
    CHECK(str_at(&h, "result.protocolVersion", "2025-11-25"));
    CHECK(yyjson_is_obj(at(&h, "result.capabilities.tools")));
    CHECK(str_at(&h, "result.serverInfo.name", "winperf-mcp"));
    CHECK(str_at(&h, "result.serverInfo.version", "0.14.1"));
    CHECK(at(&h, "result.resultType") == NULL);
    CHECK(int_at(&h, "id") == 1);

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}") == 0);
    CHECK(h.server.legacy_ready);

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}") == 1);
    CHECK(str_at(&h, "result.tools.0.name", "server_info"));
    CHECK(str_at(&h, "result.tools.0.inputSchema.type", "object"));
    CHECK(yyjson_is_false(at(&h, "result.tools.0.inputSchema.additionalProperties")));
    CHECK(yyjson_is_true(at(&h, "result.tools.0.annotations.readOnlyHint")));
    CHECK(at(&h, "result.resultType") == NULL);
    CHECK(at(&h, "result.ttlMs") == NULL);
    CHECK(at(&h, "result.nextCursor") == NULL);

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\","
                   "\"params\":{\"name\":\"server_info\",\"arguments\":{}}}") == 1);
    CHECK(yyjson_is_false(at(&h, "result.isError")));
    CHECK(str_at(&h, "result.content.0.type", "text"));
    CHECK(str_at(&h, "result.structuredContent.tool", "server_info"));
    CHECK(int_at(&h, "result.structuredContent.schema_version") == 7); /* Phase 12 bump */
    CHECK(str_at(&h, "result.structuredContent.data.protocol.era", "legacy"));
    CHECK(str_at(&h, "result.structuredContent.data.protocol.version", "2025-11-25"));
    CHECK(int_at(&h, "result.structuredContent.data.process.pid") == 4242);
    CHECK(at(&h, "result.resultType") == NULL);
    /* The text block is the same JSON as structuredContent. */
    {
        yyjson_val *text = at(&h, "result.content.0.text");
        yyjson_doc *again = text ? yyjson_read(yyjson_get_str(text), yyjson_get_len(text), 0) : NULL;
        CHECK(again != NULL);
        CHECK(again != NULL && yyjson_equals(yyjson_doc_get_root(again), at(&h, "result.structuredContent")));
        yyjson_doc_free(again);
    }

    /* arguments may be omitted */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"server_info\"}}") == 1);
    CHECK(yyjson_is_false(at(&h, "result.isError")));

    /* a cursor we never issued */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/list\",\"params\":{\"cursor\":\"x\"}}") == 1);
    CHECK(is_error(&h, -32602));

    h_free(&h);
}

static void test_legacy_versions(void)
{
    harness h;
    h_init(&h);
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
                   "\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"a\",\"version\":\"1\"}}}") == 1);
    CHECK(str_at(&h, "result.protocolVersion", "2025-06-18"));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"initialize\",\"params\":{"
                   "\"protocolVersion\":\"2024-11-05\",\"capabilities\":{},\"clientInfo\":{\"name\":\"a\",\"version\":\"1\"}}}") == 1);
    CHECK(str_at(&h, "result.protocolVersion", "2025-11-25"));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"initialize\",\"params\":{}}") == 1);
    CHECK(is_error(&h, -32602));
    h_free(&h);
}

/* ---- modern sequence ---------------------------------------------------------------- */

static void test_modern(void)
{
    harness h;
    h_init(&h);

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":\"discover-1\",\"method\":\"server/discover\",\"params\":{" META "}}") == 1);
    CHECK(str_at(&h, "id", "discover-1"));
    CHECK(str_at(&h, "result.resultType", "complete"));
    CHECK(str_at(&h, "result.supportedVersions.0", "2026-07-28"));
    CHECK(yyjson_arr_size(at(&h, "result.supportedVersions")) == 1);
    CHECK(yyjson_is_obj(at(&h, "result.capabilities.tools")));
    CHECK(int_at(&h, "result.ttlMs") == 3600000);
    CHECK(str_at(&h, "result.cacheScope", "public"));
    /* this key contains dots, so look it up directly rather than with at() */
    CHECK(yyjson_equals_str(yyjson_obj_get(yyjson_obj_get(at(&h, "result._meta"),
                                                          "io.modelcontextprotocol/serverInfo"), "name"),
                            "winperf-mcp"));
    CHECK(yyjson_is_str(at(&h, "result.instructions")));

    /* No initialize needed: straight to tools/list. */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{" META "}}") == 1);
    CHECK(str_at(&h, "result.resultType", "complete"));
    CHECK(str_at(&h, "result.tools.0.name", "server_info"));
    CHECK(yyjson_is_obj(at(&h, "result.tools.0.outputSchema")));
    CHECK(int_at(&h, "result.ttlMs") == 3600000);
    CHECK(str_at(&h, "result.cacheScope", "public"));
    CHECK(yyjson_is_obj(at(&h, "result._meta")));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{"
                   "\"name\":\"server_info\",\"arguments\":{}," META "}}") == 1);
    CHECK(str_at(&h, "result.resultType", "complete"));
    CHECK(yyjson_is_false(at(&h, "result.isError")));
    CHECK(str_at(&h, "result.structuredContent.data.protocol.era", "modern"));
    CHECK(str_at(&h, "result.structuredContent.data.protocol.version", "2026-07-28"));
    CHECK(at(&h, "result.ttlMs") == NULL); /* tools/call is not cacheable */
    CHECK(yyjson_is_obj(at(&h, "result._meta")));

    /* Modern requests never depended on legacy state, and never created it. */
    CHECK(!h.server.legacy_initialized);
    h_free(&h);
}

static void test_modern_errors(void)
{
    harness h;
    h_init(&h);

    /* unsupported version: -32022 with supported/requested */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":\"1900-01-01\","
                   "\"io.modelcontextprotocol/clientCapabilities\":{}}}}") == 1);
    CHECK(is_error(&h, -32022));
    CHECK(str_at(&h, "error.data.supported.0", "2026-07-28"));
    CHECK(str_at(&h, "error.data.requested", "1900-01-01"));

    /* a legacy version in _meta is not a modern version */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":\"2025-11-25\","
                   "\"io.modelcontextprotocol/clientCapabilities\":{}}}}") == 1);
    CHECK(is_error(&h, -32022));

    /* missing clientCapabilities: -32602 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\"}}}") == 1);
    CHECK(is_error(&h, -32602));

    /* version not a string: -32602 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":20260728,"
                   "\"io.modelcontextprotocol/clientCapabilities\":{}}}}") == 1);
    CHECK(is_error(&h, -32602));

    /* server/discover without _meta: -32602 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"server/discover\"}") == 1);
    CHECK(is_error(&h, -32602));

    /* removed methods, when sent with modern _meta: -32601 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"initialize\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32601));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"ping\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32601));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"logging/setLevel\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32601));

    /* tool errors */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"nope\"," META "}}") == 1);
    CHECK(is_error(&h, -32602));
    CHECK(str_at(&h, "error.message", "Unknown tool: nope"));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"server_info\",\"arguments\":\"x\"," META "}}") == 1);
    CHECK(is_error(&h, -32602));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32602));
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"server_info\",\"arguments\":{\"x\":1}," META "}}") == 1);
    CHECK(yyjson_is_true(at(&h, "result.isError")));
    CHECK(str_at(&h, "result.resultType", "complete"));
    CHECK(at(&h, "result.structuredContent") == NULL);

    /* a hostile tool name is sanitised and truncated in the error message */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"a\\nb\\u001bc"
                   "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\"," META "}}") == 1);
    CHECK(is_error(&h, -32602));
    {
        yyjson_val *m = at(&h, "error.message");
        CHECK(m != NULL && strchr(yyjson_get_str(m), '\n') == NULL && strchr(yyjson_get_str(m), 0x1b) == NULL);
        CHECK(m != NULL && yyjson_get_len(m) <= 64 + 14);
    }
    h_free(&h);
}

/* ---- malformed input ---------------------------------------------------------------- */

static void test_malformed(void)
{
    harness h;
    h_init(&h);

    CHECK(send(&h, "this is not json") == 1);
    CHECK(is_error(&h, -32700) && yyjson_is_null(at(&h, "id")));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/li") == 1); /* truncated */
    CHECK(is_error(&h, -32700));

    CHECK(send(&h, "[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}]") == 1);
    CHECK(is_error(&h, -32600) && yyjson_is_null(at(&h, "id")));

    CHECK(send(&h, "42") == 1);
    CHECK(is_error(&h, -32600));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"ping\"}") == 1);
    CHECK(is_error(&h, -32600) && yyjson_is_null(at(&h, "id")));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1.5,\"method\":\"ping\"}") == 1);
    CHECK(is_error(&h, -32600) && yyjson_is_null(at(&h, "id")));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":{},\"method\":\"ping\"}") == 1);
    CHECK(is_error(&h, -32600));

    CHECK(send(&h, "{\"id\":7,\"method\":\"ping\"}") == 1);
    CHECK(is_error(&h, -32600) && int_at(&h, "id") == 7);

    CHECK(send(&h, "{\"jsonrpc\":\"1.0\",\"id\":7,\"method\":\"ping\"}") == 1);
    CHECK(is_error(&h, -32600));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":8}") == 1);
    CHECK(is_error(&h, -32600) && int_at(&h, "id") == 8);

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":5}") == 1);
    CHECK(is_error(&h, -32600));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"ping\",\"params\":[1]}") == 1);
    CHECK(is_error(&h, -32602));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"no/such/method\"}") == 1);
    CHECK(is_error(&h, -32601));

    /* invalid UTF-8 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"\xff\xfe\"}") == 1);
    CHECK(is_error(&h, -32700));

    /* ids are echoed with their type: big integers, negative integers, strings */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":18446744073709551615,\"method\":\"ping\"}") == 1);
    CHECK(yyjson_is_uint(at(&h, "id")) && yyjson_get_uint(at(&h, "id")) == 18446744073709551615ull);
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":-3,\"method\":\"ping\"}") == 1);
    CHECK(int_at(&h, "id") == -3);
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":\"\",\"method\":\"ping\"}") == 1);
    CHECK(str_at(&h, "id", ""));

    /* notifications never get a reply, even unknown or malformed ones */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":1}}") == 0);
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"method\":\"whatever\",\"params\":5}") == 0);
    CHECK(send(&h, "{\"jsonrpc\":\"1.0\",\"method\":\"whatever\"}") == 0);

    /* a response object from the client is ignored */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}") == 0);

    /* still healthy afterwards */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":99,\"method\":\"ping\"}") == 1);
    CHECK(yyjson_is_obj(at(&h, "result")));

    /* oversized frame reply */
    {
        size_t before = h.cap.len;
        yyjson_doc *d;
        CHECK(mcp_handle_oversized(&h.server) == WP_OK);
        d = check_reply_line(h.cap.buf + before, h.cap.len - before);
        CHECK(d != NULL);
        CHECK(d != NULL && yyjson_get_sint(yyjson_obj_get(yyjson_obj_get(yyjson_doc_get_root(d), "error"), "code")) == -32600);
        yyjson_doc_free(d);
    }
    h_free(&h);
}

/* A tiny arena forces the out-of-memory path: the reply must be -32603, not a crash. */
static void test_out_of_memory(void)
{
    harness h;
    h_init(&h);
    h.server.arena_cap = 2048;
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32603));

    /* Regression (found by fuzzing): at every arena size, valid or invalid input must
     * produce exactly one reply - including a parse error when memory is nearly gone. */
    {
        size_t cap;
        for (cap = 256; cap <= 8192; cap += 64) {
            h.server.arena_cap = cap;
            CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\",params\":{}}") == 1);
            CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{" META "}}") == 1);
        }
    }
    h_free(&h);
}

/* Each successful write is exactly one complete line. */
static void test_one_write_per_line(void)
{
    harness h;
    h_init(&h);
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":{" META "}}") == 1);
    CHECK(send(&h, "garbage") == 1);
    CHECK(h.cap.writes == 2);
    h_free(&h);
}

/*
 * Review fix 1: the version is checked before clientCapabilities. A version we do not
 * serve gets -32022 even when other required _meta fields are missing or wrong, so a
 * dual-era client probing with a future revision can always recognise the reply.
 */
static void test_version_checked_first(void)
{
    harness h;
    h_init(&h);

    /* unsupported version, clientCapabilities missing: still -32022 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":\"2099-01-01\"}}}") == 1);
    CHECK(is_error(&h, -32022));
    CHECK(str_at(&h, "error.data.requested", "2099-01-01"));

    /* unsupported version, clientCapabilities of the wrong type: still -32022 */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":\"2099-01-01\","
                   "\"io.modelcontextprotocol/clientCapabilities\":\"none\"}}}") == 1);
    CHECK(is_error(&h, -32022));

    /* supported version, clientCapabilities missing: -32602 (unchanged) */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"server/discover\",\"params\":{\"_meta\":{"
                   "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\"}}}") == 1);
    CHECK(is_error(&h, -32602));
    h_free(&h);
}

/*
 * Review fix 3: method names are compared by length and bytes. "\u0000" puts a zero
 * byte inside the JSON string; with strcmp these would have matched real methods.
 */
static void test_embedded_nul_in_method(void)
{
    harness h;
    h_init(&h);

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\\u0000x\"}") == 1);
    CHECK(is_error(&h, -32601));
    /* the echo shows the zero byte as '?', not a cut-off name */
    CHECK(str_at(&h, "error.message", "Method not found: ping?x"));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"server/discover\\u0000\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32601));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\\u0000\",\"params\":{" META "}}") == 1);
    CHECK(is_error(&h, -32601));

    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"initialize\\u0000\",\"params\":{"
                   "\"protocolVersion\":\"2025-11-25\",\"capabilities\":{},"
                   "\"clientInfo\":{\"name\":\"x\",\"version\":\"1\"}}}") == 1);
    CHECK(is_error(&h, -32601));
    CHECK(!h.server.legacy_initialized);

    /* a notification with an embedded NUL must not mark the legacy client ready */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\\u0000\"}") == 0);
    CHECK(!h.server.legacy_ready);

    /* a tool name with an embedded NUL is unknown, not server_info */
    CHECK(send(&h, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{"
                   "\"name\":\"server_info\\u0000\"," META "}}") == 1);
    CHECK(is_error(&h, -32602));
    h_free(&h);
}

int main(void)
{
    test_legacy();
    test_legacy_versions();
    test_modern();
    test_modern_errors();
    test_malformed();
    test_out_of_memory();
    test_one_write_per_line();
    test_version_checked_first();
    test_embedded_nul_in_method();
    return CHECK_DONE();
}
