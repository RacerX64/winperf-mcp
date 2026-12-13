/*
 * svc_dispatch.h - run one call the service accepted, through the same tool handlers the
 * stdio server uses, and build its reply frame (design 3.3, 5.2). Pure apart from what the
 * tools themselves reach through ctx->ops, so it is tested with the fake collectors.
 */
#ifndef WP_SVC_DISPATCH_H
#define WP_SVC_DISPATCH_H

#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/log.h"
#include "core/status.h"
#include "svc/pipe_proto.h"
#include "tools/tool_ctx.h"

/*
 * Run `q` (a decoded call) and give the reply frame (header + JSON) in *frame, in `a`:
 *   - result      {"type":"result",...} with the tool's envelope (via_service true);
 *   - tool_error  the tool refused its arguments (they are validated again here: D15);
 *   - error       unknown_tool when the routing keeps the tool in the front-end or no such
 *                 tool exists, too_large over PIPE_RESPONSE_MAX, internal on a server fault.
 * Returns WP_OK whenever a frame was built (any of the above), WP_ERR_NOMEM when not even an
 * error frame fits. For the call only: ctx->foreground_* from q, and the D16 rule for
 * `caller_session` (the pipe client's session as the kernel reports it; 0xFFFFFFFF when it
 * could not be read, which withholds every user session).
 */
wp_status svc_dispatch(tool_ctx *ctx, wp_log *log, arena *a, const pipe_request *q, uint32_t caller_session,
                       uint8_t **frame, size_t *frame_len);

/* An error frame on its own (also used by the loop). */
wp_status svc_error_frame(arena *a, bool has_id, uint32_t id, pipe_error code, uint8_t **frame, size_t *frame_len);

#endif
