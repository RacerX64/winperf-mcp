/*
 * json.h - yyjson plus a few helpers, all allocating from a request arena.
 *
 * yyjson has two kinds of document: immutable (yyjson_doc / yyjson_val, produced by
 * parsing) and mutable (yyjson_mut_doc / yyjson_mut_val, which we build responses in).
 */
#ifndef WP_MCP_JSON_H
#define WP_MCP_JSON_H

#include <stdbool.h>
#include <stddef.h>

#include <yyjson.h>

#include "core/arena.h"

/*
 * A yyjson allocator that takes memory from `a`. yyjson calls the function pointers
 * stored in this struct whenever it needs memory. (A function pointer is a variable that
 * holds the address of a function, so a library can call code it did not know about.)
 */
yyjson_alc json_arena_allocator(arena *a);

/* Look up `key` in object `obj`; NULL if `obj` is not an object or the key is absent. */
yyjson_val *json_get(yyjson_val *obj, const char *key);

/* True if `v` is a string equal to `text`. */
bool json_str_is(yyjson_val *v, const char *text);

/*
 * Parse a JSON text that is a compile-time constant in our own code (tool schemas).
 * The result is copied into `doc` so it can be attached to a response.
 * Returns NULL on failure (a bug in the constant).
 */
yyjson_mut_val *json_mut_from_literal(yyjson_mut_doc *doc, arena *a, const char *text);

#endif
