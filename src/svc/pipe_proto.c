/*
 * pipe_proto.c - the pipe's wire format (pipe_proto.h). Pure: no Windows.
 * Tests: tests/test_pipe_proto.c; fuzzing: tests/fuzz/fuzz_pipe.c.
 */
#include "svc/pipe_proto.h"
#include "svc/pipe_proto_util.h"

#include <string.h>

const char *const pipe_error_codes[PIPE_ERR_COUNT] = {
    "ok", "bad_frame", "version", "unknown_tool", "too_large", "stopping", "busy", "aborted_sleep", "internal",
};

/* ---- framing ---------------------------------------------------------------------------- */

void pipe_header_put(uint8_t out[PIPE_HEADER_BYTES], uint32_t body_len)
{
    out[0] = (uint8_t)(body_len & 0xFFu);
    out[1] = (uint8_t)((body_len >> 8) & 0xFFu);
    out[2] = (uint8_t)((body_len >> 16) & 0xFFu);
    out[3] = (uint8_t)((body_len >> 24) & 0xFFu);
}

uint32_t pipe_header_get(const uint8_t in[PIPE_HEADER_BYTES])
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) | ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

void pipe_reader_init(pipe_reader *r, uint8_t *buf, size_t cap)
{
    memset(r, 0, sizeof *r);
    r->buf = buf;
    r->cap = cap;
    r->state = PIPE_NEED_MORE;
}

void pipe_reader_next(pipe_reader *r)
{
    if (r->state != PIPE_FRAME_READY) {
        return; /* a broken stream stays broken: the connection is closed */
    }
    r->header_have = 0;
    r->have_len = false;
    r->body_len = 0;
    r->body_have = 0;
    r->state = PIPE_NEED_MORE;
}

pipe_read_state pipe_reader_feed(pipe_reader *r, const uint8_t *data, size_t len, size_t *used)
{
    size_t i = 0, n;
    *used = 0;
    if (r->state != PIPE_NEED_MORE) {
        return r->state;
    }
    while (r->header_have < PIPE_HEADER_BYTES && i < len) {
        r->header[r->header_have++] = data[i++];
    }
    if (r->header_have < PIPE_HEADER_BYTES) {
        *used = i;
        return PIPE_NEED_MORE;
    }
    if (!r->have_len) {
        r->have_len = true;
        r->body_len = pipe_header_get(r->header);
        if (r->body_len == 0) {
            r->state = PIPE_FRAME_EMPTY;
        } else if (r->body_len > r->cap) {
            r->state = PIPE_FRAME_TOO_LARGE; /* checked before a single body byte is kept */
        }
        if (r->state != PIPE_NEED_MORE) {
            *used = i;
            return r->state;
        }
    }
    n = len - i;
    if (n > r->body_len - r->body_have) {
        n = r->body_len - r->body_have;
    }
    memcpy(r->buf + r->body_have, data + i, n);
    r->body_have += n;
    *used = i + n;
    if (r->body_have == r->body_len) {
        r->state = PIPE_FRAME_READY;
    }
    return r->state;
}

yyjson_doc *pipe_parse(arena *a, const uint8_t *body, size_t len)
{
    yyjson_alc alc = json_arena_allocator(a);
    /* yyjson_read_opts takes a non-const pointer because some flags parse in place; with
     * no flags it only reads. YYJSON_READ_NOFLAG also rejects invalid UTF-8, NaN, comments. */
    return yyjson_read_opts((char *)body, len, YYJSON_READ_NOFLAG, &alc, NULL);
}

wp_status pipe_frame_out(arena *a, yyjson_mut_doc *doc, size_t max_body, uint8_t **frame, size_t *frame_len)
{
    yyjson_alc alc = json_arena_allocator(a);
    size_t n = 0;
    char *text = yyjson_mut_write_opts(doc, YYJSON_WRITE_NOFLAG, &alc, &n, NULL);
    uint8_t *f;
    *frame = NULL;
    *frame_len = 0;
    if (text == NULL) {
        return WP_ERR_NOMEM;
    }
    if (n == 0 || n > max_body || n > UINT32_MAX) {
        return WP_ERR_TOO_BIG;
    }
    if ((f = arena_alloc(a, n + PIPE_HEADER_BYTES)) == NULL) {
        return WP_ERR_NOMEM;
    }
    pipe_header_put(f, (uint32_t)n);
    memcpy(f + PIPE_HEADER_BYTES, text, n);
    *frame = f;
    *frame_len = n + PIPE_HEADER_BYTES;
    return WP_OK;
}

/* ---- checking helpers ---------------------------------------------------------------------- */

/* The position of `key` in `allowed`, or `n` when it is not there. */
static size_t key_index(yyjson_val *key, const char *const *allowed, size_t n)
{
    size_t k;
    for (k = 0; k < n; k++) {
        if (yyjson_equals_str(key, allowed[k])) {
            break;
        }
    }
    return k;
}

/*
 * Every key of `obj` must be in `allowed`, and none twice. C note: `seen` is a bit mask, one
 * bit per allowed key: `1u << k` is a number with only bit k set, `|=` sets it and `&` tests
 * it. (yyjson keeps duplicate keys; a duplicate could make the two sides read different
 * values, so it is refused.)
 */
bool pipe_keys_ok(yyjson_val *obj, const char *const *allowed, size_t n)
{
    yyjson_val *key, *val;
    size_t idx, max, k;
    unsigned seen = 0;
    yyjson_obj_foreach(obj, idx, max, key, val) {
        (void)val;
        k = key_index(key, allowed, n);
        if (k == n || (seen & (1u << k)) != 0u) {
            return false;
        }
        seen |= 1u << k;
    }
    return true;
}

bool pipe_get_u32(yyjson_val *v, uint32_t *out)
{
    if (!yyjson_is_uint(v) || yyjson_get_uint(v) > UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)yyjson_get_uint(v);
    return true;
}

/* A string of 1..max bytes: tool names [a-z0-9_]; other tokens printable ASCII, no space. */
static bool get_token(yyjson_val *v, size_t max, bool tool_name, const char **s, size_t *len)
{
    const char *p;
    size_t n, i;
    if (!yyjson_is_str(v)) {
        return false;
    }
    p = yyjson_get_str(v);
    n = yyjson_get_len(v);
    if (n == 0 || n > max) {
        return false;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        bool ok = tool_name ? ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') : (c > 0x20u && c < 0x7Fu);
        if (!ok) {
            return false;
        }
    }
    *s = p;
    *len = n;
    return true;
}

/* `v` must be present and equal PIPE_PROTOCOL; checked before anything else in a message. */
static bool version_ok(yyjson_val *root)
{
    uint32_t v;
    return pipe_get_u32(yyjson_obj_get(root, "v"), &v) && v == PIPE_PROTOCOL;
}

/* ---- service side ----------------------------------------------------------------------- */

pipe_error pipe_decode_request(yyjson_doc *doc, pipe_request *out)
{
    static const char *const hello_keys[] = {"v", "type", "version", "build_id"};
    static const char *const call_keys[] = {"v", "type", "id", "tool", "args", "ctx"};
    static const char *const ctx_keys[] = {"foreground_pid"};
    yyjson_val *root = yyjson_doc_get_root(doc), *type, *ctx, *fp;

    memset(out, 0, sizeof *out);
    if (!yyjson_is_obj(root)) return PIPE_ERR_BAD_FRAME;
    if (!version_ok(root)) return PIPE_ERR_VERSION;
    type = yyjson_obj_get(root, "type");
    if (yyjson_equals_str(type, "hello")) {
        out->type = PIPE_MSG_HELLO;
        if (!pipe_keys_ok(root, hello_keys, sizeof hello_keys / sizeof hello_keys[0]) ||
            !get_token(yyjson_obj_get(root, "version"), PIPE_TOKEN_MAX, false, &out->version, &out->version_len) ||
            !get_token(yyjson_obj_get(root, "build_id"), PIPE_TOKEN_MAX, false, &out->build_id, &out->build_id_len)) {
            return PIPE_ERR_BAD_FRAME;
        }
        return PIPE_OK;
    }
    if (!yyjson_equals_str(type, "call")) return PIPE_ERR_BAD_FRAME;
    out->type = PIPE_MSG_CALL;
    if (!pipe_keys_ok(root, call_keys, sizeof call_keys / sizeof call_keys[0]) ||
        !pipe_get_u32(yyjson_obj_get(root, "id"), &out->id) ||
        !get_token(yyjson_obj_get(root, "tool"), PIPE_TOOL_MAX, true, &out->tool, &out->tool_len)) {
        return PIPE_ERR_BAD_FRAME;
    }
    out->args = yyjson_obj_get(root, "args");
    if (out->args != NULL && !yyjson_is_obj(out->args)) return PIPE_ERR_BAD_FRAME;
    ctx = yyjson_obj_get(root, "ctx");
    if (ctx != NULL) {
        if (!yyjson_is_obj(ctx) || !pipe_keys_ok(ctx, ctx_keys, sizeof ctx_keys / sizeof ctx_keys[0])) {
            return PIPE_ERR_BAD_FRAME;
        }
        fp = yyjson_obj_get(ctx, "foreground_pid");
        if (fp != NULL) {
            out->has_foreground_pid = true;
            if (!pipe_get_u32(fp, &out->foreground_pid)) {
                out->foreground_pid_invalid = true;
                out->foreground_pid = 0;
            }
        }
    }
    return PIPE_OK;
}

/* A new root object with "v" and "type". */
static yyjson_mut_val *begin(yyjson_mut_doc *doc, const char *type)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "v", PIPE_PROTOCOL) || !yyjson_mut_obj_add_str(doc, o, "type", type)) {
        return NULL;
    }
    yyjson_mut_doc_set_root(doc, o);
    return o;
}

wp_status pipe_build_hello_reply(yyjson_mut_doc *doc, const char *version, const char *build_id, uint32_t pid,
                                 const procev_report *pev, int write_restricted)
{
    yyjson_mut_val *o = begin(doc, "hello");
    return o != NULL && yyjson_mut_obj_add_strcpy(doc, o, "version", version) &&
                   yyjson_mut_obj_add_strcpy(doc, o, "build_id", build_id) && yyjson_mut_obj_add_uint(doc, o, "pid", pid) &&
                   (pev == NULL || pipe_pev_add(doc, o, pev)) &&
                   (write_restricted < 0 || yyjson_mut_obj_add_bool(doc, o, "wr", write_restricted != 0))
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status pipe_build_result(yyjson_mut_doc *doc, uint32_t id, yyjson_mut_val *result)
{
    yyjson_mut_val *o = begin(doc, "result");
    if (result == NULL || !yyjson_mut_is_obj(result)) return WP_ERR_INVALID;
    return o != NULL && yyjson_mut_obj_add_uint(doc, o, "id", id) && yyjson_mut_obj_add_val(doc, o, "result", result)
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status pipe_build_tool_error(yyjson_mut_doc *doc, uint32_t id, const char *text)
{
    yyjson_mut_val *o = begin(doc, "tool_error");
    size_t n = strlen(text);
    if (n > PIPE_TEXT_MAX) n = PIPE_TEXT_MAX; /* tool texts are server-written and shorter */
    return o != NULL && yyjson_mut_obj_add_uint(doc, o, "id", id) && yyjson_mut_obj_add_strncpy(doc, o, "text", text, n)
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status pipe_build_error(yyjson_mut_doc *doc, bool has_id, uint32_t id, pipe_error code)
{
    yyjson_mut_val *o = begin(doc, "error");
    if (code <= PIPE_OK || code >= PIPE_ERR_COUNT) code = PIPE_ERR_INTERNAL;
    return o != NULL && (!has_id || yyjson_mut_obj_add_uint(doc, o, "id", id)) &&
                   yyjson_mut_obj_add_str(doc, o, "code", pipe_error_codes[code])
               ? WP_OK
               : WP_ERR_NOMEM;
}

/* ---- proxy side ------------------------------------------------------------------------- */

wp_status pipe_build_hello(yyjson_mut_doc *doc, const char *version, const char *build_id)
{
    yyjson_mut_val *o = begin(doc, "hello");
    return o != NULL && yyjson_mut_obj_add_strcpy(doc, o, "version", version) &&
                   yyjson_mut_obj_add_strcpy(doc, o, "build_id", build_id)
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status pipe_build_call(yyjson_mut_doc *doc, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                          bool has_foreground_pid, uint32_t foreground_pid)
{
    yyjson_mut_val *o = begin(doc, "call"), *a = NULL, *ctx;
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "id", id) || !yyjson_mut_obj_add_strncpy(doc, o, "tool", tool, tool_len)) {
        return WP_ERR_NOMEM;
    }
    if (args != NULL) {
        if (!yyjson_is_obj(args)) return WP_ERR_INVALID;
        if ((a = yyjson_val_mut_copy(doc, args)) == NULL || !yyjson_mut_obj_add_val(doc, o, "args", a)) return WP_ERR_NOMEM;
    }
    if (has_foreground_pid) {
        if ((ctx = yyjson_mut_obj(doc)) == NULL || !yyjson_mut_obj_add_uint(doc, ctx, "foreground_pid", foreground_pid) ||
            !yyjson_mut_obj_add_val(doc, o, "ctx", ctx)) {
            return WP_ERR_NOMEM;
        }
    }
    return WP_OK;
}

static pipe_error code_from(yyjson_val *v, pipe_error *out)
{
    size_t i;
    for (i = PIPE_ERR_BAD_FRAME; i < PIPE_ERR_COUNT; i++) {
        if (yyjson_equals_str(v, pipe_error_codes[i])) {
            *out = (pipe_error)i;
            return PIPE_OK;
        }
    }
    return PIPE_ERR_BAD_FRAME; /* an unknown code: a different protocol, not to be guessed at */
}

pipe_error pipe_decode_reply(yyjson_doc *doc, pipe_reply *out)
{
    static const char *const hello_keys[] = {"v", "type", "version", "build_id", "pid", "pev", "wr"};
    static const char *const result_keys[] = {"v", "type", "id", "result"};
    static const char *const tool_error_keys[] = {"v", "type", "id", "text"};
    static const char *const error_keys[] = {"v", "type", "id", "code"};
    yyjson_val *root = yyjson_doc_get_root(doc), *type, *v;

    memset(out, 0, sizeof *out);
    out->write_restricted = -1;
    if (!yyjson_is_obj(root)) return PIPE_ERR_BAD_FRAME;
    if (!version_ok(root)) return PIPE_ERR_VERSION;
    type = yyjson_obj_get(root, "type");
    if (yyjson_equals_str(type, "hello")) {
        yyjson_val *wr = yyjson_obj_get(root, "wr"); /* D14: the service's own token, as it found it */
        out->type = PIPE_REPLY_HELLO;
        if (wr != NULL && !yyjson_is_bool(wr)) return PIPE_ERR_BAD_FRAME;
        if (wr != NULL) out->write_restricted = yyjson_get_bool(wr) ? 1 : 0;
        return pipe_keys_ok(root, hello_keys, sizeof hello_keys / sizeof hello_keys[0]) &&
                       get_token(yyjson_obj_get(root, "version"), PIPE_TOKEN_MAX, false, &out->version, &out->version_len) &&
                       get_token(yyjson_obj_get(root, "build_id"), PIPE_TOKEN_MAX, false, &out->build_id, &out->build_id_len) &&
                       pipe_get_u32(yyjson_obj_get(root, "pid"), &out->pid) &&
                       (yyjson_obj_get(root, "pev") == NULL || pipe_pev_decode(yyjson_obj_get(root, "pev"), &out->pev))
                   ? PIPE_OK
                   : PIPE_ERR_BAD_FRAME;
    }
    if (yyjson_equals_str(type, "result")) {
        out->type = PIPE_REPLY_RESULT;
        out->result = yyjson_obj_get(root, "result");
        out->has_id = pipe_get_u32(yyjson_obj_get(root, "id"), &out->id);
        return pipe_keys_ok(root, result_keys, sizeof result_keys / sizeof result_keys[0]) && out->has_id &&
                       yyjson_is_obj(out->result)
                   ? PIPE_OK
                   : PIPE_ERR_BAD_FRAME;
    }
    if (yyjson_equals_str(type, "tool_error")) {
        out->type = PIPE_REPLY_TOOL_ERROR;
        v = yyjson_obj_get(root, "text");
        out->has_id = pipe_get_u32(yyjson_obj_get(root, "id"), &out->id);
        if (!pipe_keys_ok(root, tool_error_keys, sizeof tool_error_keys / sizeof tool_error_keys[0]) || !out->has_id ||
            !yyjson_is_str(v) || yyjson_get_len(v) == 0 || yyjson_get_len(v) > PIPE_TEXT_MAX) {
            return PIPE_ERR_BAD_FRAME;
        }
        out->text = yyjson_get_str(v);
        out->text_len = yyjson_get_len(v);
        return PIPE_OK;
    }
    if (yyjson_equals_str(type, "error")) {
        out->type = PIPE_REPLY_ERROR;
        v = yyjson_obj_get(root, "id");
        if (v != NULL) {
            out->has_id = pipe_get_u32(v, &out->id);
        }
        if (!pipe_keys_ok(root, error_keys, sizeof error_keys / sizeof error_keys[0]) || (v != NULL && !out->has_id)) {
            return PIPE_ERR_BAD_FRAME;
        }
        return code_from(yyjson_obj_get(root, "code"), &out->code);
    }
    return PIPE_ERR_BAD_FRAME;
}

bool pipe_result_matches(const pipe_reply *r, uint32_t id, const char *tool, size_t tool_len)
{
    return r->type == PIPE_REPLY_RESULT && r->has_id && r->id == id && yyjson_is_obj(r->result) &&
           yyjson_equals_strn(yyjson_obj_get(r->result, "tool"), tool, tool_len);
}
