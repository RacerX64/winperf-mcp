/*
 * hist_etw_index.h - the index of the newest ETW rows in the history ring (Phase 7, D20), split
 * out of hist_etw.c (Phase 8: that file passed the 420-line limit). For hist_etw.c only: the
 * index lives in hist_sampler (etw_recent_*, etw_hash) so that an exit finds its start, and a
 * snapshot can ask whether the session delivered a start, without searching the ring.
 *
 * C note: a header like this one declares functions that another .c file defines; the
 * declarations let hist_etw.c call them, and the linker joins the two files. Functions marked
 * `static` stay private to their own file, which is why these three lost that word here.
 */
#ifndef WP_CORE_HIST_ETW_INDEX_H
#define WP_CORE_HIST_ETW_INDEX_H

#include <stdint.h>

#include "core/hist_sampler.h"

/* A row by its absolute number (rows pushed before it): NULL once it was overwritten. */
hist_event *hist_etw_row_at_abs(const hist_ring *r, uint64_t abs);

/* The ETW row of this process among the recent ones (HIST_ETW_RECENT), or NULL. */
hist_event *hist_etw_find_recent(const hist_sampler *s, uint32_t pid, uint64_t create);

/* A new ETW row, indexed (the oldest index entry is reused when full); source, pid and create
 * time are set, everything else is zero. */
hist_event *hist_etw_push_row(hist_sampler *s, uint32_t pid, uint64_t create);

#endif
