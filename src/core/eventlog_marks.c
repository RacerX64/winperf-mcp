/*
 * eventlog_marks.c - the three direction marks dropped from event message text (eventlog.h,
 * ev_drop_direction_marks; Phase 12 item 4: owner and engineering team, 2026-12-05,
 * build\p12-batch7.md with the refinement to F1). Pure: tests/test_eventlog_privacy.c and
 * tests/fuzz/fuzz_privacy.c.
 *
 * Windows puts U+200E LEFT-TO-RIGHT MARK around the parts of a date when it formats one into a
 * message ("<LRM>2026<LRM>-<LRM>11<LRM>-<LRM>29"); text_clean would show each as '?'. In the
 * owner's 30 days: 4 717 marks in 853 messages, all U+200E, all at the edge of a word (M9, M10).
 *
 * The rule: a mark (U+200E, U+200F, U+061C) is removed when at least one of its neighbours is
 * not part of a word: the start or end of the text, or an ASCII character that is not a letter,
 * a digit or '*' (a mask). A neighbour is the nearest character on that side that is not itself a mark, so a run
 * of marks is judged as one. Any non-ASCII neighbour counts as part of a word (the rule does not
 * look up Unicode letter classes, so it errs towards keeping the mark). A mark between two word
 * characters is kept, and text_clean shows it as '?': dropping it would make "sv<mark>chost.exe"
 * read as "svchost.exe".
 *
 * In place, from the left; the result is never longer. Runs first in ev_mask_message, before the
 * masks, so that "address<LRM> 192.0.2.1" is masked (B1 sees the text as the reader will).
 */
#include "core/eventlog.h"

/* UTF-8: U+200E is E2 80 8E, U+200F is E2 80 8F, U+061C is D8 9C. Returns the mark's length in
 * bytes at s[i], or 0. */
static size_t mark_at(const char *s, size_t i, size_t len)
{
    const unsigned char *u = (const unsigned char *)s;
    if (i + 3u <= len && u[i] == 0xE2u && u[i + 1u] == 0x80u && (u[i + 2u] == 0x8Eu || u[i + 2u] == 0x8Fu)) {
        return 3u;
    }
    if (i + 2u <= len && u[i] == 0xD8u && u[i + 1u] == 0x9Cu) return 2u;
    return 0u;
}

/* Does a mark end at s[end] (exclusive)? Its length, or 0. */
static size_t mark_before(const char *s, size_t end)
{
    if (end >= 3u && mark_at(s, end - 3u, end) == 3u) return 3u;
    if (end >= 2u && mark_at(s, end - 2u, end) == 2u) return 2u;
    return 0u;
}

/* '*' counts as part of a word too: it is what a mask leaves where a word was. A mark kept between
 * "27" and "2.0.2.29" then stays kept once the address became "*.*.*.*", so masking twice changes
 * nothing (found by fuzz_privacy). */
static bool is_word_byte(unsigned char c)
{
    return c >= 0x80u || c == '*' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

size_t ev_drop_direction_marks(char *s, size_t len, ev_mask_stats *st)
{
    size_t r = 0, w = 0; /* read and write positions; w <= r always */
    while (r < len) {
        size_t n = mark_at(s, r, len);
        if (n > 0u) {
            size_t left = w, right = r + n, k;
            bool word_left, word_right;
            /* The left neighbour: what was written, past the marks that were kept. */
            while ((k = mark_before(s, left)) > 0u) left -= k;
            /* The right neighbour: what is still to read, past this run of marks. */
            while ((k = mark_at(s, right, len)) > 0u) right += k;
            word_left = left > 0u && is_word_byte((unsigned char)s[left - 1u]);
            word_right = right < len && is_word_byte((unsigned char)s[right]);
            if (!word_left || !word_right) {
                r += n; /* dropped */
                if (st != NULL) st->marks_dropped++;
                continue;
            }
            if (st != NULL) st->marks_kept++;
            for (k = 0; k < n; k++) s[w++] = s[r++]; /* kept: text_clean shows it as '?' */
            continue;
        }
        s[w++] = s[r++];
    }
    return w;
}
