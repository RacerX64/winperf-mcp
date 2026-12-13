/*
 * server.h - the MCP message loop: read a line, route it, write the reply.
 *
 * Routing follows the table in docs/PROTOCOL_NOTES.md section 7. The server is dual-era:
 * it serves modern (2026-07-28, per-request _meta) and legacy (initialize handshake)
 * clients on the same process.
 */
#ifndef WP_MCP_SERVER_H
#define WP_MCP_SERVER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/log.h"
#include "core/status.h"
#include "mcp/framing.h"
#include "mcp/jsonrpc.h"

/* Memory budget for handling one message (DESIGN.md section 7: bounded everything).
 * Parsing a 1 MiB line can take several times its size, so this leaves headroom. */
#define MCP_REQUEST_ARENA_CAP (32u * 1024u * 1024u)

typedef struct mcp_server {
    wp_log *log;
    rpc_out out;
    size_t arena_cap;

    /* Legacy-era state. This is the only state kept between messages, and it is used only
     * for clients that opened with `initialize`. Modern requests never look at it. */
    bool legacy_initialized;    /* an initialize request was answered */
    bool legacy_ready;          /* notifications/initialized arrived */
    char legacy_version[16];    /* negotiated legacy protocol version */

    /* Long-lived tool state (tools/tool_ctx.h), owned by main(); handed to every tool
     * call. NULL until main() sets it (protocol tests leave it NULL). */
    struct tool_ctx *tools;

    /* Bytes waiting on the input pipe (platform_stdin_pending), or NULL. With the
     * framer's own buffer it shows a client that sent its next message before reading
     * our reply (docs/CLIENTS.md, "parallel calls"). Logged at debug level. */
    size_t (*input_pending)(void);

    /* Counters, logged at shutdown. */
    uint64_t messages;
    uint64_t errors_sent;
} mcp_server;

void mcp_server_init(mcp_server *s, wp_log *log, rpc_out out);

/*
 * Handle one complete message (one line, without the newline). Every problem with the
 * message itself is answered with a JSON-RPC error. Returns non-WP_OK only if the reply
 * could not be written (stdout is gone), in which case the caller should stop.
 */
wp_status mcp_handle_message(mcp_server *s, const char *line, size_t len);

/* Answer a line that was discarded for exceeding FRAME_MAX_BYTES. */
wp_status mcp_handle_oversized(mcp_server *s);

/* Run until end of input. WP_OK on clean EOF; WP_ERR_IO if reading or writing failed. */
wp_status mcp_run(mcp_server *s, framer *f);

#endif
