/*
 * privacy_text.h - text from other software shown with the masks first (rule P1, Phase 12a item 2:
 * owner and engineering team, 2026-12-06, build\p12a-batch3.md). Pure: tests/test_privacy_text.c.
 *
 * Phase 12's order for event text is: remove what hides text, mask, clean, cut. Paths and command
 * lines keep their invisible characters as '?', so here it is: mask (ev_mask_text), clean
 * (text_clean), cut. Masking before the cut means a name, address or SID that crosses the cut is
 * masked whole; masking before cleaning means a tab between "user" and an account still counts as
 * the separator A2 looks for.
 */
#ifndef WP_CORE_PRIVACY_TEXT_H
#define WP_CORE_PRIVACY_TEXT_H

#include <stdbool.h>
#include <stddef.h>

#include "core/arena.h"
#include "core/eventlog.h"

/* The text to show for raw[0..len): masked, cleaned with `clean_flags` (core/text.h), cut at
 * `max_chars` characters. raw is copied, never changed; `names` may be NULL (A1 and A5 skipped);
 * st may be NULL. NULL only when the arena is full. *cut (may be NULL) is set when text was cut. */
const char *privacy_shown(arena *a, const char *raw, size_t len, size_t max_chars, unsigned clean_flags,
                          const ev_names *names, ev_mask_stats *st, bool *cut);

#endif
