#include "mcp/jsonrpc.h"

/* Serialise the document's root as one compact line and hand it to the writer. */
static wp_status send_root(const rpc_out *out, arena *a, yyjson_mut_doc *doc)
{
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_write_err err;
    size_t len = 0;
    /* Compact output (no pretty-printing) never contains a raw newline: newlines inside
     * strings are written as the two characters \n. That is what stdio framing needs. */
    char *text = yyjson_mut_write_opts(doc, YYJSON_WRITE_NOFLAG, &alc, &len, &err);
    if (text == NULL) {
        return WP_ERR_NOMEM;
    }
    /* yyjson allocated len + 1 bytes (the text plus a terminating zero). We replace that
     * zero with the newline that ends the message, so it goes out in one write. */
    text[len] = '\n';
    return out->write(out->ctx, text, len + 1);
}

static yyjson_mut_val *copy_id(yyjson_mut_doc *doc, yyjson_val *id)
{
    if (id == NULL) {
        return yyjson_mut_null(doc);
    }
    return yyjson_val_mut_copy(doc, id);
}

wp_status rpc_send_result(const rpc_out *out, arena *a, yyjson_mut_doc *doc,
                          yyjson_val *id, yyjson_mut_val *result)
{
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_val *id_copy = copy_id(doc, id);

    if (root == NULL || id_copy == NULL || result == NULL ||
        !yyjson_mut_obj_add_str(doc, root, "jsonrpc", "2.0") ||
        !yyjson_mut_obj_add_val(doc, root, "id", id_copy) ||
        !yyjson_mut_obj_add_val(doc, root, "result", result)) {
        return WP_ERR_NOMEM;
    }
    yyjson_mut_doc_set_root(doc, root);
    return send_root(out, a, doc);
}

wp_status rpc_send_error(const rpc_out *out, arena *a, yyjson_mut_doc *doc,
                         yyjson_val *id, int code, const char *message,
                         yyjson_mut_val *data)
{
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_val *id_copy = copy_id(doc, id);
    yyjson_mut_val *error = yyjson_mut_obj(doc);

    if (root == NULL || id_copy == NULL || error == NULL ||
        !yyjson_mut_obj_add_int(doc, error, "code", code) ||
        !yyjson_mut_obj_add_strcpy(doc, error, "message", message) ||
        (data != NULL && !yyjson_mut_obj_add_val(doc, error, "data", data)) ||
        !yyjson_mut_obj_add_str(doc, root, "jsonrpc", "2.0") ||
        !yyjson_mut_obj_add_val(doc, root, "id", id_copy) ||
        !yyjson_mut_obj_add_val(doc, root, "error", error)) {
        return WP_ERR_NOMEM;
    }
    yyjson_mut_doc_set_root(doc, root);
    return send_root(out, a, doc);
}
