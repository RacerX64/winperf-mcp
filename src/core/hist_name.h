/*
 * hist_name.h - the `name` input of `history` metric=processes (Phase 7; owner, 2026-12-03):
 * one process's file name, checked like any identifier (D12: never clamped, a tool error on
 * anything outside the rules), then cut to the form the ring stores. Pure, unit-tested
 * (tests/test_hist_name.c).
 *
 * The rules:
 *   - 1 to HIST_NAME_IN_CHARS characters of valid UTF-8 (at most 4 bytes each);
 *   - no control characters (U+0000-U+001F, U+007F-U+009F), none of the characters Windows
 *     forbids in a file name (\ / : * ? " < > |), so no wildcards and no paths;
 *   - not ending in a space or a dot (Windows never names a file that way).
 * A valid name is then cut like the ring's names (hist_copy_name: 47 bytes at a character
 * boundary), so a longer name matches its stored, cut form.
 *
 * Matching (hist_name_equal) is exact except for case, and case is folded for A-Z only: the
 * ring keeps names as UTF-8 and this program has no Unicode case table. Other letters must
 * match exactly.
 */
#ifndef WP_CORE_HIST_NAME_H
#define WP_CORE_HIST_NAME_H

#include <stdbool.h>
#include <stddef.h>

#include "core/hist_ring.h" /* HIST_NAME_MAX */

#define HIST_NAME_IN_CHARS 255u                    /* Windows' longest file name, in characters */
#define HIST_NAME_IN_BYTES (HIST_NAME_IN_CHARS * 4u) /* ... in UTF-8 at most */

/* Check `len` bytes at `s` (not zero-terminated; a zero byte is refused) against the rules.
 * Valid: true, the stored form in `out` and *cut true if it was longer than that. Invalid:
 * false and *why a short reason ("contains a wildcard or a path character", ...). */
bool hist_name_parse(const char *s, size_t len, char out[HIST_NAME_MAX], bool *cut, const char **why);

/* Two zero-terminated names equal, A-Z folded to a-z. */
bool hist_name_equal(const char *a, const char *b);

/*
 * Exit-only names (Phase 10 item 5, Issue #39; owner's E1-E3, 2026-12-04). A row written from
 * the session's stop event alone carries the kernel's short image name, at most
 * HIST_SHORT_NAME_LEN characters. The sampler replaces it with the full name, the parent's pid
 * and the parent's name from the last process snapshot when that snapshot holds the process
 * (pid and create time); then parent_pid is not 0. So a row is "possibly cut" when it is an
 * ETW exit-only row, its parent is unknown (0), and its name is exactly at the short limit.
 */
#define HIST_SHORT_NAME_LEN 14u

/* The row's name may be the kernel's cut short form (the rule above). */
bool hist_event_name_cut(const hist_event *e);

/* `asked` (the stored form of the `name` input) selects the row: equal names, or a possibly
 * cut row whose HIST_SHORT_NAME_LEN characters equal the first ones of `asked` (A-Z folded).
 * The second is a possible match, not a certain one. */
bool hist_name_selects(const hist_event *e, const char *asked);

#endif
