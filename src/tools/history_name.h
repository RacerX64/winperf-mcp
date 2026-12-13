/*
 * history_name.h - the `name` input of `history` metric=processes and its echo in the answer
 * (owner, 2026-12-03; the rules are in core/hist_name.h). Split out of history.c to keep each
 * file short.
 */
#ifndef WP_TOOLS_HISTORY_NAME_H
#define WP_TOOLS_HISTORY_NAME_H

#include <stdbool.h>
#include <stddef.h>

#include "core/hist_ring.h" /* HIST_NAME_MAX */
#include "tools/args.h"

typedef struct history_name {
    bool given;
    bool cut;                 /* longer than the ring keeps: matched on its cut form */
    char name[HIST_NAME_MAX]; /* the stored form matched on; "" if not given */
} history_name;

/* Read `name`. WP_ERR_INVALID with r->error set: not a valid name (core/hist_name.h), or given
 * with a metric other than processes. Never clamped (D12). */
wp_status history_name_arg(arg_reader *r, bool metric_processes, history_name *n);

/* data.name_filter for metric=processes: null when no name was given; otherwise the name
 * matched on, whether it was cut, and a note when nothing matched (`matches` 0). */
yyjson_mut_val *history_name_json(yyjson_mut_doc *doc, const history_name *n, size_t matches);

#endif
