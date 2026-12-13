/*
 * fuzz_server.c - the fuzz target: arbitrary bytes in, through the real framer and
 * dispatcher, with the stdout rules checked on every reply.
 *
 * "Fuzzing" means feeding a program huge numbers of slightly broken inputs and watching for
 * crashes or broken rules. Under AddressSanitizer any out-of-bounds read or write stops the
 * program at once, so a fuzz run finds memory bugs that ordinary tests miss.
 *
 * The entry point LLVMFuzzerTestOneInput is the standard libFuzzer interface, so this file
 * works with clang -fsanitize=fuzzer and MSVC /fsanitize=fuzzer. fuzz_main.c provides a
 * small built-in driver for builds without libFuzzer (that is what CI runs).
 *
 * Input layout: byte 0 picks how the bytes are split into reads (exercising partial
 * frames); byte 1 picks the request arena size (exercising out-of-memory paths, where
 * Phase 1's fuzzing found its bug); the rest is the stdin stream.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <yyjson.h>

#include "core/log.h"
#include "mcp/framing.h"
#include "mcp/server.h"
#include "support/collector_ops_fake.h"
#include "tools/tool_ctx.h"
#include "fuzz/fuzz_target.h"

typedef struct fuzz_input {
    const uint8_t *data;
    size_t len;
    size_t pos;
    size_t chunk;
} fuzz_input;

static wp_status fuzz_read(void *ctx, char *buf, size_t cap, size_t *got)
{
    fuzz_input *in = ctx;
    size_t n = in->len - in->pos;
    if (n > in->chunk) n = in->chunk;
    if (n > cap) n = cap;
    memcpy(buf, in->data + in->pos, n);
    in->pos += n;
    *got = n;
    return WP_OK;
}

/* Called for every reply: it must be exactly one valid JSON-RPC response line. */
static wp_status fuzz_write(void *ctx, const char *data, size_t len)
{
    yyjson_doc *doc;
    yyjson_val *root, *id, *result, *error;
    size_t *replies = ctx;

    if (len < 2 || data[len - 1] != '\n' || memchr(data, '\n', len - 1) != NULL ||
        memchr(data, '\r', len) != NULL) {
        abort(); /* not exactly one line */
    }
    doc = yyjson_read(data, len - 1, 0);
    if (doc == NULL) {
        abort(); /* not JSON */
    }
    root = yyjson_doc_get_root(doc);
    id = yyjson_obj_get(root, "id");
    result = yyjson_obj_get(root, "result");
    error = yyjson_obj_get(root, "error");
    if (!yyjson_is_obj(root) || yyjson_obj_size(root) != 3 ||
        !yyjson_equals_str(yyjson_obj_get(root, "jsonrpc"), "2.0") ||
        id == NULL || !(yyjson_is_str(id) || yyjson_is_int(id) || yyjson_is_null(id)) ||
        (result == NULL) == (error == NULL) ||
        (result != NULL && (!yyjson_is_obj(result) || yyjson_is_null(id))) ||
        (error != NULL && (!yyjson_is_int(yyjson_obj_get(error, "code")) ||
                           !yyjson_is_str(yyjson_obj_get(error, "message"))))) {
        abort(); /* not a JSON-RPC response */
    }
    yyjson_doc_free(doc);
    (*replies)++;
    return WP_OK;
}

/* Seeds for the built-in driver (fuzz_main.c): one protocol session each. */
static const char *const seeds[] = {
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\","
    "\"capabilities\":{},\"clientInfo\":{\"name\":\"f\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"server_info\",\"arguments\":{}}}\n",
    "{\"jsonrpc\":\"2.0\",\"id\":\"d\",\"method\":\"server/discover\",\"params\":{\"_meta\":{"
    "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}}}}\n",
    "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"server_info\",\"_meta\":{"
    "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{},"
    "\"io.modelcontextprotocol/clientInfo\":{\"name\":\"f\",\"version\":\"1\"}}}}\r\n",
    "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
    "\"io.modelcontextprotocol/protocolVersion\":\"1900-01-01\"}}}\n",
    "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"ping\"}\n[1,2]\n{\"jsonrpc\":\"2.0\",\"id\":null}\n",
    "{\"jsonrpc\":\"2.0\",\"id\":18446744073709551615,\"method\":\"ping\\u0000\"}\n\n   \n",
    "{\"jsonrpc\":\"2.0\",\"id\":7,\"result\":{}}\n{\"jsonrpc\":\"2.0\",\"method\":\"x\",\"params\":5}",
    /* recent_events: valid, clamped, and refused arguments (legacy era for brevity) */
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\","
    "\"capabilities\":{},\"clientInfo\":{\"name\":\"f\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"recent_events\","
    "\"arguments\":{\"minutes_back\":99999,\"severity\":\"info\",\"logs\":[\"System\",\"Application\"],"
    "\"providers\":[\"disk\"],\"top_n\":0}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"recent_events\","
    "\"arguments\":{\"logs\":[\"Security\"],\"providers\":[\"a\",\"a\"],\"x\":null}}}\n",
    /* top_processes: every input, clamped and refused values (the fake does not sleep) */
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\","
    "\"capabilities\":{},\"clientInfo\":{\"name\":\"f\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"top_processes\","
    "\"arguments\":{\"window_seconds\":99,\"top_n\":-1,\"sort_by\":\"core_peg\",\"group_by\":\"name\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{\"name\":\"top_processes\","
    "\"arguments\":{\"sort_by\":\"gpu\",\"group_by\":\"app\"}}}\n",
    /* system_snapshot: clamped and refused inputs (the fake has an empty machine) */
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\","
    "\"capabilities\":{},\"clientInfo\":{\"name\":\"f\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\",\"params\":{\"name\":\"system_snapshot\","
    "\"arguments\":{\"window_seconds\":0}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":15,\"method\":\"tools/call\",\"params\":{\"name\":\"system_snapshot\","
    "\"arguments\":{\"window_seconds\":true,\"top_n\":3}}}\n",
    /* process_detail: required pid, clamps, the opt-in flag, refused types */
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\","
    "\"capabilities\":{},\"clientInfo\":{\"name\":\"f\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"process_detail\","
    "\"arguments\":{\"pid\":4,\"window_seconds\":0,\"top_threads\":99,\"include_thread_modules\":true}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"process_detail\","
    "\"arguments\":{\"pid\":\"4\",\"include_thread_modules\":1}}}\n",
};

const size_t fuzz_seed_count = sizeof seeds / sizeof seeds[0];

size_t fuzz_seed(size_t i, const unsigned char **data)
{
    *data = (const unsigned char *)seeds[i];
    return strlen(seeds[i]);
}

static const size_t chunk_sizes[] = {1, 2, 3, 7, 64, 4096, 65536};

/* Events the fake collectors serve, so fuzzed tool calls reach real grouping and output
 * code: one ordinary, one with hostile text. */
static ev_record fuzz_events[2] = {
    {EV_LOG_SYSTEM, "disk", 153, 3, 134402226000000000ull},
    {EV_LOG_APPLICATION, "Evil\xe2\x80\xae" "x", 1000, 2, 134402225000000000ull},
};
static const char *const fuzz_messages[2] = {
    "The IO operation at logical block address 0x1 was retried.",
    "\xf3\xa0\x80\x81hidden\r\n\x1b[31m\xe2\x81\xa6",
};
static const size_t arena_caps[] = {256, 512, 1024, 2048, 4096, 8192, 65536, MCP_REQUEST_ARENA_CAP};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fuzz_input in;
    framer f;
    wp_log log;
    mcp_server server;
    tool_ctx tools;
    rpc_out out;
    size_t frames = 0;
    size_t replies = 0;

    if (size < 2) {
        return 0;
    }
    in.data = data + 2;
    in.len = size - 2;
    in.pos = 0;
    in.chunk = chunk_sizes[data[0] % (sizeof chunk_sizes / sizeof chunk_sizes[0])];

    log_init(&log, LOG_ERROR);
    log.to_stderr = 0; /* keep the fuzzer's output readable */
    out.write = fuzz_write;
    out.ctx = &replies;
    mcp_server_init(&server, &log, out);
    server.arena_cap = arena_caps[data[1] % (sizeof arena_caps / sizeof arena_caps[0])];
    /* Half the runs have a tool context (fake collectors, real tool code); the other half
     * have none, as the protocol tests do, so both paths are fuzzed. */
    fake_reset();
    fake.events = fuzz_events;
    fake.messages = fuzz_messages;
    fake.event_count = 2;
    tool_ctx_init(&tools, &collector_ops_fake, &log);
    if ((data[0] & 0x80u) != 0) {
        server.tools = &tools;
    }

    if (framer_init(&f, fuzz_read, &in) != WP_OK) {
        return 0;
    }
    for (;;) {
        const char *line = NULL;
        size_t len = 0;
        frame_kind k = framer_next(&f, &line, &len);
        wp_status st = WP_OK;
        if (k == FRAME_LINE) {
            st = mcp_handle_message(&server, line, len);
        } else if (k == FRAME_TOO_LONG) {
            st = mcp_handle_oversized(&server);
        } else {
            break;
        }
        if (st != WP_OK) {
            abort(); /* our writer never fails, so the server must not report one */
        }
        frames++;
    }
    /* Every frame gets at most one reply (notifications and client responses get none). */
    if (replies > frames) {
        abort();
    }
    tool_ctx_close(&tools);
    framer_free(&f);
    return 0;
}
