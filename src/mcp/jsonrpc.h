/*
 * jsonrpc.h - JSON-RPC 2.0 error codes and response writing.
 */
#ifndef WP_MCP_JSONRPC_H
#define WP_MCP_JSONRPC_H

#include "core/arena.h"
#include "core/status.h"
#include "mcp/json.h"

/* Standard JSON-RPC 2.0 codes. */
#define RPC_PARSE_ERROR (-32700)
#define RPC_INVALID_REQUEST (-32600)
#define RPC_METHOD_NOT_FOUND (-32601)
#define RPC_INVALID_PARAMS (-32602)
#define RPC_INTERNAL_ERROR (-32603)

/* MCP 2026-07-28 code. */
#define MCP_UNSUPPORTED_PROTOCOL_VERSION (-32022)

/* Where finished response lines go. The function receives one complete line,
 * newline included. */
typedef wp_status (*rpc_write_fn)(void *ctx, const char *data, size_t len);

typedef struct rpc_out {
    rpc_write_fn write;
    void *ctx;
} rpc_out;

/*
 * Send {"jsonrpc":"2.0","id":<id>,"result":<result>}.
 * `id` is the request's id as parsed (string or integer) and is copied as-is.
 */
wp_status rpc_send_result(const rpc_out *out, arena *a, yyjson_mut_doc *doc,
                          yyjson_val *id, yyjson_mut_val *result);

/*
 * Send {"jsonrpc":"2.0","id":<id or null>,"error":{"code":..,"message":..,"data"?:..}}.
 * `id` may be NULL, which writes "id":null. `data` may be NULL (omitted).
 * `message` is copied, so it may point to a temporary buffer.
 */
wp_status rpc_send_error(const rpc_out *out, arena *a, yyjson_mut_doc *doc,
                         yyjson_val *id, int code, const char *message,
                         yyjson_mut_val *data);

#endif
