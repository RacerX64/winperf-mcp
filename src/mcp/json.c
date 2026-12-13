#include "mcp/json.h"

#include <string.h>

/* yyjson passes back the `ctx` pointer we gave it; we stored the arena there. A
 * `void *` is a pointer to "anything": we cast it back to the type we know it is. */
static void *alc_malloc(void *ctx, size_t size)
{
    return arena_alloc((arena *)ctx, size);
}

static void *alc_realloc(void *ctx, void *ptr, size_t old_size, size_t size)
{
    return arena_realloc((arena *)ctx, ptr, old_size, size);
}

static void alc_free(void *ctx, void *ptr)
{
    /* Arena memory is released all at once by arena_free(); nothing to do here. */
    (void)ctx;
    (void)ptr;
}

yyjson_alc json_arena_allocator(arena *a)
{
    yyjson_alc alc;
    alc.malloc = alc_malloc;
    alc.realloc = alc_realloc;
    alc.free = alc_free;
    alc.ctx = a;
    return alc;
}

yyjson_val *json_get(yyjson_val *obj, const char *key)
{
    if (obj == NULL || !yyjson_is_obj(obj)) {
        return NULL;
    }
    return yyjson_obj_get(obj, key);
}

bool json_str_is(yyjson_val *v, const char *text)
{
    return v != NULL && yyjson_is_str(v) && yyjson_equals_str(v, text);
}

yyjson_mut_val *json_mut_from_literal(yyjson_mut_doc *doc, arena *a, const char *text)
{
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_read_err err;
    /* yyjson_read_opts takes a non-const pointer because some flags let it parse in
     * place; without those flags it never writes to the input, so the cast is safe. */
    yyjson_doc *parsed = yyjson_read_opts((char *)text, strlen(text), YYJSON_READ_NOFLAG, &alc, &err);
    if (parsed == NULL) {
        return NULL;
    }
    return yyjson_val_mut_copy(doc, yyjson_doc_get_root(parsed));
}
