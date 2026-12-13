/*
 * proc_find.h - every running process with one file name, for `find_processes` (Phase 10, item
 * 2, Issue #37; owner's C1 (b) and C2, 2026-12-04). Pure: works on a process snapshot
 * (core/proc_snapshot.h), which opens no process. Tests: tests/test_find_processes.c.
 *
 * The name is checked like `history`'s (core/hist_name.h: the same rules and errors, D12), then
 * cut like the snapshot's names (at most PROC_NAME_MAX - 1 bytes, at a character boundary), and
 * matched exactly apart from A-Z case (hist_name_equal). Never a loose match: "cmd" does not
 * find cmd.exe (owner); the answer's note says names include the extension.
 */
#ifndef WP_CORE_PROC_FIND_H
#define WP_CORE_PROC_FIND_H

#include <stdbool.h>
#include <stddef.h>

#include "core/arena.h"
#include "core/proc_snapshot.h"
#include "core/status.h"

#define PROC_FIND_MAX_ROWS 40u        /* owner's C2: more sets truncated, `matches` counts them all */
#define PROC_FIND_BUDGET_CHARS 20000u /* owner's (a): rows stop before the answer passes this */

/* The name in the form snapshot names are kept in: `len` bytes at `s` (already checked by
 * hist_name_parse) cut to PROC_NAME_MAX - 1 bytes without splitting a UTF-8 character.
 * *cut is true when it was longer. */
void proc_find_name_form(const char *s, size_t len, char out[PROC_NAME_MAX], bool *cut);

/* True when the name has no '.', so it cannot carry an extension (the note's hint). */
bool proc_find_no_extension(const char *name);

/* The processes named `name` in `snap`, newest first (by create time; equal times by pid), in
 * `*out` (from `a`, at most PROC_FIND_MAX_ROWS of them); *matches counts every one. The System
 * Idle Process (pid 0) is never a match. WP_ERR_NOMEM if the arena is full. */
wp_status proc_find(const proc_snapshot *snap, const char *name, arena *a, const proc_entry ***out, size_t *shown,
                    size_t *matches);

/* How many rows fit the budget (owner's (a), 2026-12-04): `base` is the answer's size without
 * rows, `row_chars[i]` each row's written size; a row after the first also costs its comma. Rows
 * are taken in order while the total stays at or under `budget`, and the first is always taken,
 * even alone over it (owner's condition). 0 only when `count` is 0. */
size_t proc_find_rows_within(size_t base, const size_t *row_chars, size_t count, size_t budget);

/* The parent of `p` in `snap`, by the rule parent_chain uses: NULL when its parent pid is 0, is
 * not in the snapshot, is `p` itself, or belongs to a process created after `p` (the pid was
 * reused and the real parent has exited). */
const proc_entry *proc_find_parent(const proc_snapshot *snap, const proc_entry *p);

#endif
