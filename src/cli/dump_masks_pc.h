/*
 * dump_masks_pc.h - `--dump masks`, the part for rule A5, this PC's name (Phase 12a item 1;
 * dump_masks_pc.c). Counts only: the names are kept to search with, never printed.
 */
#ifndef WP_CLI_DUMP_MASKS_PC_H
#define WP_CLI_DUMP_MASKS_PC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/eventlog.h"
#include "mcp/json.h"

#define MASKS_PC_PARTS 64u
#define MASKS_PC_PART_MAX 64u

typedef struct masks_pc {
    bool ready;                                  /* the names were known */
    ev_names names;
    char part[MASKS_PC_PARTS][MASKS_PC_PART_MAX];
    size_t part_count;
    uint64_t messages, place_messages[EV_PC_PLACES], place_replacements[EV_PC_PLACES];
    uint64_t form_replacements[EV_NAME_COUNT];
    uint64_t found_before, left_after, left_messages, lookalikes_before, lookalikes_after;
} masks_pc;

/* Set up once, with the names of the first message (the reader passes the same names to each). */
void masks_pc_init(masks_pc *p, const ev_names *names);
/* One message: its text before and after every mask, and what the masks reported. */
void masks_pc_add(masks_pc *p, const ev_mask_stats *st, const char *before, size_t nb, const char *after,
                  size_t na);
/* Adds "pc_name": {...} to the dump's root. */
bool masks_pc_json(yyjson_mut_doc *doc, yyjson_mut_val *root, const masks_pc *p);

#endif
