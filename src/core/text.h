/*
 * text.h - handling text that came from other software (DESIGN.md section 7).
 *
 * Strings in C are arrays of `char` ending in a zero byte ('\0'). The array does not
 * know its own length, which is why every buffer in this code base travels with its
 * size (`cap`), and why we never use strcpy/strcat: they write until they find the zero
 * byte, however small the destination is.
 *
 * Every string that comes from other software (process, service, module and volume
 * names, paths, event providers and messages, PDH instance names) goes through
 * text_clean before it is stored or written out. The rules are in
 * docs/COLLECTOR_NOTES.md section 6.
 */
#ifndef WP_CORE_TEXT_H
#define WP_CORE_TEXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Flags for text_clean. */
#define TEXT_KEEP_SPACES 0x1u /* paths: keep spaces as they are; CR, LF and tab become '?' */

/* Unicode version the invisible-character table was generated from. */
#define TEXT_UNICODE_VERSION "18.0.0"

/*
 * Clean the UTF-8 text `src` (length `len` bytes; it may contain zero bytes) into `dst`
 * (capacity `cap` bytes including the terminating zero; cap 0 writes nothing).
 *
 *  - Invalid UTF-8 (a stray continuation byte, a bad or overlong sequence, a surrogate,
 *    anything above U+10FFFF) becomes '?', one '?' per bad byte.
 *  - Control characters (U+0000-U+001F, U+007F, U+0080-U+009F) become '?'.
 *  - Invisible characters (text_is_invisible) become '?'.
 *  - Without TEXT_KEEP_SPACES: CR, LF, tab and space runs become one space, and leading and
 *    trailing spaces go. With it: spaces are kept and CR, LF, tab become '?'.
 *  - At most `max_chars` characters are written (pass SIZE_MAX for no limit), and never a
 *    partial character: the output is always valid UTF-8.
 *  - A multi-byte sequence cut off by the end of `src` is dropped (the caller's buffer
 *    was cut there, not the text).
 *
 * Returns true if the output was cut short (by `max_chars` or by `cap`).
 */
bool text_clean(char *dst, size_t cap, const char *src, size_t len, size_t max_chars, unsigned flags);

/* True for code points drawn as nothing: Unicode general category Cf, plus the Hangul
 * fillers U+115F, U+1160, U+3164, U+FFA0. */
bool text_is_invisible(uint32_t cp);

/*
 * The older interface, kept for short protocol echoes: text_clean with TEXT_KEEP_SPACES,
 * cut to at most `max_bytes` bytes. Returns true if the text was cut short.
 */
bool text_sanitize(char *dst, size_t cap, const char *src, size_t len, size_t max_bytes);

#endif
