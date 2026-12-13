/*
 * request.h - internal to src/mcp: the state of one message while it is handled.
 */
#ifndef WP_MCP_REQUEST_H
#define WP_MCP_REQUEST_H

#include <stdbool.h>

#include "mcp/server.h"

typedef struct mcp_request {
    mcp_server *server;
    arena *arena;
    yyjson_mut_doc *doc;     /* the reply is built here */
    yyjson_val *id;          /* request id (string or integer) */
    const char *method;      /* NOT safe to compare with strcmp: see method_len */
    size_t method_len;       /* JSON strings may contain \u0000, so the length is the truth */
    yyjson_val *params;      /* object, or NULL if the request had none */
    bool modern;             /* true: carries 2026-07-28 _meta; false: legacy */
    const char *version;     /* protocol version that applies to this request */
} mcp_request;

/* Reply helpers (server.c). They count errors and log them. */
wp_status req_result(mcp_request *r, yyjson_mut_val *result);
wp_status req_error(mcp_request *r, int code, const char *message, yyjson_mut_val *data);

/* Start a result object. For modern requests it already holds "resultType":"complete". */
yyjson_mut_val *req_new_result(mcp_request *r);

/* Add the modern-era trailer: _meta.serverInfo (and ttlMs/cacheScope if `cacheable`).
 * Does nothing for legacy requests. Returns false on out-of-memory. */
bool req_add_modern_trailer(mcp_request *r, yyjson_mut_val *result, bool cacheable);

/* serverInfo object: {"name","title","version"}. */
yyjson_mut_val *req_server_info(mcp_request *r);

/* Method handlers (handlers.c). */
wp_status handle_initialize(mcp_request *r);
wp_status handle_ping(mcp_request *r);
wp_status handle_discover(mcp_request *r);
wp_status handle_tools_list(mcp_request *r);
wp_status handle_tools_call(mcp_request *r);
wp_status handle_prompts_list(mcp_request *r); /* prompts.c */
wp_status handle_prompts_get(mcp_request *r);

#endif
