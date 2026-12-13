/*
 * pipe_proto_util.h - helpers shared by pipe_proto.c and pipe_pev.c only (not for other code).
 * pipe_proto.c holds every message but the hello's "pev", which is in pipe_pev.c so neither
 * file passes the size limit (lint rule 1).
 */
#ifndef WP_SVC_PIPE_PROTO_UTIL_H
#define WP_SVC_PIPE_PROTO_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mcp/json.h"
#include "core/procev_ctl.h"

/* Every key of `obj` is in `allowed`, none twice (keys may be absent). */
bool pipe_keys_ok(yyjson_val *obj, const char *const *allowed, size_t n);

/* An unsigned integer of at most UINT32_MAX. */
bool pipe_get_u32(yyjson_val *v, uint32_t *out);

/* Add "pev" to the hello object `o`. False when out of memory. */
bool pipe_pev_add(yyjson_mut_doc *doc, yyjson_mut_val *o, const procev_report *r);

/* Check and read a "pev" object into `r` (r->present set). False if anything is off. */
bool pipe_pev_decode(yyjson_val *v, procev_report *r);

#endif
