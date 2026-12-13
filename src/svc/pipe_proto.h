/*
 * pipe_proto.h - the wire format between the front-end (proxy) and the service, over the
 * named pipe (Phase 6; design build\p6-design.md section 5, DESIGN.md D15/D17).
 *
 * Pure: no Windows calls, so every rule here is unit-tested and fuzzed on any machine.
 * The Windows half (creating and connecting the pipe, overlapped I/O) is pipe_win.c.
 *
 * A frame is a 4-byte little-endian length, then that many bytes of UTF-8 JSON: one
 * object. Requests are at most 64 KiB, responses at most 1 MiB. The length is read before
 * anything is allocated, so a hostile length costs nothing.
 *
 * Messages (v is the pipe protocol, PIPE_PROTOCOL; version and build_id identify the
 * build, D17):
 *   proxy -> service  {"v":1,"type":"hello","version":"0.6.0","build_id":"0123456789abcdef"}
 *   service -> proxy  {"v":1,"type":"hello","version":"...","build_id":"...","pid":4321,
 *                      "pev":{"state":"running","win_error":0,"step":0,"since_100ns":133...,
 *                             "unread":[{"id":1,"version":5}],"unread_more":false}}
 *                     ("pev", Phase 7: the process-event state, for server_info and
 *                      --process-events; optional when decoded, so an older service's hello
 *                      is still read and reported as a version mismatch, D17)
 *   proxy -> service  {"v":1,"type":"call","id":1,"tool":"top_processes","args":{...},
 *                      "ctx":{"foreground_pid":1234}}
 *   service -> proxy  {"v":1,"type":"result","id":1,"result":{...the tool's envelope...}}
 *                 or  {"v":1,"type":"tool_error","id":1,"text":"invalid input pid: ..."}
 *                 or  {"v":1,"type":"error","id":1,"code":"bad_frame"}   (id may be absent)
 *
 * Neither side trusts the other: every message is checked for its exact keys, types and
 * ranges before any field is used (design 3.3).
 */
#ifndef WP_SVC_PIPE_PROTO_H
#define WP_SVC_PIPE_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/procev_ctl.h" /* procev_report */
#include "core/status.h"
#include "mcp/json.h" /* yyjson with the arena allocator only; no MCP protocol code */

#define PIPE_PROTOCOL 1u
#define PIPE_HEADER_BYTES 4u
#define PIPE_REQUEST_MAX (64u * 1024u)    /* bytes of JSON in a request frame */
#define PIPE_RESPONSE_MAX (1024u * 1024u) /* bytes of JSON in a response frame */
#define PIPE_TOKEN_MAX 64u                /* version and build_id strings */
#define PIPE_TOOL_MAX 64u                 /* a tool name */
#define PIPE_TEXT_MAX 1024u               /* a tool error's text (tool_call.error_text is 512) */

/* Error codes sent in {"type":"error"} frames, and the result of decoding. */
typedef enum pipe_error {
    PIPE_OK = 0,
    PIPE_ERR_BAD_FRAME,     /* not JSON, not an object, a wrong or unknown key or type */
    PIPE_ERR_VERSION,       /* `v` missing or not PIPE_PROTOCOL */
    PIPE_ERR_UNKNOWN_TOOL,  /* not a tool the service runs (svc_policy.h) */
    PIPE_ERR_TOO_LARGE,     /* a frame over its cap, or an empty frame */
    PIPE_ERR_STOPPING,      /* the service is stopping: run the call in-process */
    PIPE_ERR_BUSY,          /* no instance free */
    PIPE_ERR_ABORTED_SLEEP, /* the PC went to sleep during the window */
    PIPE_ERR_INTERNAL,      /* the service's own failure (out of memory) */
    PIPE_ERR_COUNT
} pipe_error;

/* "ok", "bad_frame", "version", ... indexed by pipe_error. */
extern const char *const pipe_error_codes[PIPE_ERR_COUNT];

/* ---- framing ---------------------------------------------------------------------------- */

/*
 * C note: "little-endian" means the lowest byte of the number comes first. The length is
 * built byte by byte with shifts (b[1] << 8 moves a byte up by 8 bits), rather than by
 * pointing a uint32_t * at the bytes, which would depend on the machine and on alignment.
 */
void pipe_header_put(uint8_t out[PIPE_HEADER_BYTES], uint32_t body_len);
uint32_t pipe_header_get(const uint8_t in[PIPE_HEADER_BYTES]);

typedef enum pipe_read_state {
    PIPE_NEED_MORE = 0,  /* feed more bytes */
    PIPE_FRAME_READY,    /* reader->buf[0 .. body_len) is one whole frame */
    PIPE_FRAME_EMPTY,    /* the length was 0: a broken peer; disconnect */
    PIPE_FRAME_TOO_LARGE /* the length was over cap: disconnect (nothing was allocated) */
} pipe_read_state;

/* An incremental frame reader over a caller-owned buffer (one per connection). */
typedef struct pipe_reader {
    uint8_t *buf;        /* body bytes; `cap` bytes long */
    size_t cap;          /* the largest body accepted */
    uint8_t header[PIPE_HEADER_BYTES];
    size_t header_have;
    bool have_len;
    uint32_t body_len;
    size_t body_have;
    pipe_read_state state;
} pipe_reader;

void pipe_reader_init(pipe_reader *r, uint8_t *buf, size_t cap);

/* Take bytes from `data`. *used says how many were taken: after PIPE_FRAME_READY the rest
 * belong to the next frame. Once a frame is ready or the stream is broken, the state is
 * returned again with *used 0 until pipe_reader_next(). */
pipe_read_state pipe_reader_feed(pipe_reader *r, const uint8_t *data, size_t len, size_t *used);

/* After a PIPE_FRAME_READY frame was handled: get ready for the next one. */
void pipe_reader_next(pipe_reader *r);

/* Parse one frame body. NULL when it is not valid JSON (UTF-8 is checked) or memory ran out. */
yyjson_doc *pipe_parse(arena *a, const uint8_t *body, size_t len);

/* Serialise `doc` and put a header in front: *frame is header + JSON, in the arena.
 * WP_ERR_TOO_BIG when the JSON is over `max_body` bytes; WP_ERR_NOMEM. */
wp_status pipe_frame_out(arena *a, yyjson_mut_doc *doc, size_t max_body, uint8_t **frame, size_t *frame_len);

/* ---- service side: requests in, replies out ---------------------------------------------- */

typedef enum pipe_msg_type { PIPE_MSG_HELLO = 0, PIPE_MSG_CALL } pipe_msg_type;

typedef struct pipe_request {
    pipe_msg_type type;
    /* hello */
    const char *version;   size_t version_len;
    const char *build_id;  size_t build_id_len;
    /* call */
    uint32_t id;
    const char *tool;      size_t tool_len;  /* [a-z0-9_], 1..PIPE_TOOL_MAX */
    yyjson_val *args;      /* an object, or NULL when absent (the tool reads {}) */
    bool has_foreground_pid;
    bool foreground_pid_invalid; /* present but not 0..4294967295: ignored, noted in degraded[] */
    uint32_t foreground_pid;
} pipe_request;

/* Check a parsed request. `v` is checked first, so a newer proxy's message gets
 * PIPE_ERR_VERSION, never a misreading. String fields point into `doc`. */
pipe_error pipe_decode_request(yyjson_doc *doc, pipe_request *out);

/* Replies, each the root of `doc` (strings are copied). */
/* `write_restricted`: 1 or 0 sends "wr" true or false (DESIGN.md D14: what the service found
 * when it looked at its own token at start); -1 sends no "wr".
 * `pev` may be NULL (no "pev" key); otherwise only fields that are set are sent (unread_n at
 * most PROCEV_REPORT_UNREAD_MAX). */
wp_status pipe_build_hello_reply(yyjson_mut_doc *doc, const char *version, const char *build_id, uint32_t pid,
                                 const procev_report *pev, int write_restricted);
wp_status pipe_build_result(yyjson_mut_doc *doc, uint32_t id, yyjson_mut_val *result);
wp_status pipe_build_tool_error(yyjson_mut_doc *doc, uint32_t id, const char *text);
wp_status pipe_build_error(yyjson_mut_doc *doc, bool has_id, uint32_t id, pipe_error code);

/* ---- proxy side: requests out, replies in ------------------------------------------------- */

wp_status pipe_build_hello(yyjson_mut_doc *doc, const char *version, const char *build_id);
/* `args` (may be NULL) is copied into `doc`. */
wp_status pipe_build_call(yyjson_mut_doc *doc, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                          bool has_foreground_pid, uint32_t foreground_pid);

typedef enum pipe_reply_type {
    PIPE_REPLY_HELLO = 0, PIPE_REPLY_RESULT, PIPE_REPLY_TOOL_ERROR, PIPE_REPLY_ERROR
} pipe_reply_type;

typedef struct pipe_reply {
    pipe_reply_type type;
    bool has_id;
    uint32_t id;
    const char *version;  size_t version_len;   /* hello */
    const char *build_id; size_t build_id_len;  /* hello */
    uint32_t pid;                               /* hello */
    procev_report pev;                          /* hello: pev.present when sent */
    int write_restricted;                       /* hello "wr" (D14): 1 the service's token is write-restricted, 0 it is not, -1 not sent */
    yyjson_val *result;                         /* result: an object */
    const char *text;     size_t text_len;      /* tool_error */
    pipe_error code;                            /* error */
} pipe_reply;

pipe_error pipe_decode_reply(yyjson_doc *doc, pipe_reply *out);

/* True when `r` is the result of call `id` to `tool`: the right type, the same id, and a
 * result object whose "tool" is that tool. Anything else is not used (the call runs
 * in-process). */
bool pipe_result_matches(const pipe_reply *r, uint32_t id, const char *tool, size_t tool_len);

#endif
