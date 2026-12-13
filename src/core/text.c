/*
 * text.c - cleaning text that came from other software (text.h; COLLECTOR_NOTES section 6).
 */
#include "core/text.h"

#include <string.h>

/* A closed range of code points, lo..hi. */
typedef struct cp_range {
    uint32_t lo;
    uint32_t hi;
} cp_range;

/*
 * Invisible characters: Unicode general category Cf (Format), Unicode 18.0.0, plus the
 * four Hangul fillers (U+115F-U+1160, U+3164, U+FFA0; category Lo but drawn as nothing).
 * Generated from DerivedGeneralCategory-18.0.0.txt; see COLLECTOR_NOTES section 6. Sorted
 * by `lo` and not overlapping, which is what the binary search below relies on.
 */
static const cp_range invisible[] = {
    {0x000ADu, 0x000ADu},
    {0x00600u, 0x00605u},
    {0x0061Cu, 0x0061Cu},
    {0x006DDu, 0x006DDu},
    {0x0070Fu, 0x0070Fu},
    {0x00890u, 0x00891u},
    {0x008E2u, 0x008E2u},
    {0x0115Fu, 0x01160u},
    {0x0180Eu, 0x0180Eu},
    {0x0200Bu, 0x0200Fu},
    {0x0202Au, 0x0202Eu},
    {0x02060u, 0x02064u},
    {0x02066u, 0x0206Fu},
    {0x03164u, 0x03164u},
    {0x0FEFFu, 0x0FEFFu},
    {0x0FFA0u, 0x0FFA0u},
    {0x0FFF9u, 0x0FFFBu},
    {0x110BDu, 0x110BDu},
    {0x110CDu, 0x110CDu},
    {0x13430u, 0x1343Fu},
    {0x1BCA0u, 0x1BCA3u},
    {0x1D173u, 0x1D17Au},
    {0xE0001u, 0xE0001u},
    {0xE0020u, 0xE007Fu},
};

bool text_is_invisible(uint32_t cp)
{
    /* Binary search: look at the middle range; if cp is below it, keep the lower half,
     * if above, the upper half. Each step halves what is left. */
    size_t lo = 0;
    size_t hi = sizeof invisible / sizeof invisible[0]; /* search invisible[lo .. hi-1] */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (cp < invisible[mid].lo) {
            hi = mid;
        } else if (cp > invisible[mid].hi) {
            lo = mid + 1u;
        } else {
            return true;
        }
    }
    return false;
}

/* How decode() describes the bytes at the current position. */
typedef enum utf8_kind { UTF8_OK, UTF8_INVALID, UTF8_INCOMPLETE } utf8_kind;

/*
 * Decode one UTF-8 character from s[0 .. avail-1]. On UTF8_OK, *cp is the code point and
 * *seq its length in bytes (1-4). UTF8_INVALID means the first byte cannot start a valid
 * character here (the caller writes '?' and moves on by one byte). UTF8_INCOMPLETE means a
 * valid start whose remaining bytes are cut off by the end of the input.
 *
 * Rules (RFC 3629): the first byte says the length (0xxxxxxx 1, 110xxxxx 2, 1110xxxx 3,
 * 11110xxx 4); every following byte is 10xxxxxx; the shortest form must be used
 * ("overlong" forms such as C0 80 for U+0000 are invalid); U+D800-U+DFFF (UTF-16
 * surrogates) and anything above U+10FFFF are invalid.
 */
static utf8_kind decode(const unsigned char *s, size_t avail, uint32_t *cp, size_t *seq)
{
    unsigned char b0 = s[0];
    uint32_t min;
    size_t n, k;

    if (b0 < 0x80u) {
        *cp = b0;
        *seq = 1;
        return UTF8_OK;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        n = 2; *cp = b0 & 0x1Fu; min = 0x80u;
    } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
        n = 3; *cp = b0 & 0x0Fu; min = 0x800u;
    } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
        n = 4; *cp = b0 & 0x07u; min = 0x10000u;
    } else {
        return UTF8_INVALID; /* 80-BF (a lone continuation), C0, C1, F5-FF */
    }
    for (k = 1; k < n; k++) {
        if (k >= avail) {
            return UTF8_INCOMPLETE;
        }
        if ((s[k] & 0xC0u) != 0x80u) {
            return UTF8_INVALID;
        }
        *cp = (*cp << 6) | (s[k] & 0x3Fu);
    }
    if (*cp < min || *cp > 0x10FFFFu || (*cp >= 0xD800u && *cp <= 0xDFFFu)) {
        return UTF8_INVALID;
    }
    *seq = n;
    return UTF8_OK;
}

static bool is_control(uint32_t cp)
{
    return cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu);
}

static bool is_collapsible_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool text_clean(char *dst, size_t cap, const char *src, size_t len, size_t max_chars, unsigned flags)
{
    const unsigned char *s = (const unsigned char *)src;
    const bool collapse = (flags & TEXT_KEEP_SPACES) == 0u;
    size_t out = 0;   /* bytes written to dst */
    size_t chars = 0; /* characters written to dst */
    size_t i = 0;
    bool pending_space = false; /* a run of spaces seen; write one before the next character */

    if (cap == 0) {
        return len > 0;
    }
    while (i < len) {
        uint32_t cp = 0;
        size_t seq = 1;
        const unsigned char *bytes;
        size_t nbytes;
        size_t space;
        utf8_kind kind;

        if (collapse && is_collapsible_space(s[i])) {
            pending_space = out > 0; /* collapse runs; drop leading spaces */
            i++;
            continue;
        }
        kind = decode(s + i, len - i, &cp, &seq);
        if (kind == UTF8_INCOMPLETE) {
            break; /* the input was cut inside a character: drop the fragment */
        }
        if (kind == UTF8_INVALID || is_control(cp) || text_is_invisible(cp)) {
            bytes = (const unsigned char *)"?";
            nbytes = 1;
            if (kind == UTF8_INVALID) {
                seq = 1; /* one '?' per bad byte; resynchronise on the next one */
            }
        } else {
            bytes = s + i;
            nbytes = seq;
        }
        space = pending_space ? 1u : 0u;
        if (chars + space + 1u > max_chars || out + space + nbytes + 1u > cap) {
            dst[out] = '\0';
            return true; /* no room for this character (and its leading space) */
        }
        if (pending_space) {
            dst[out++] = ' ';
            chars++;
            pending_space = false;
        }
        (void)memcpy(dst + out, bytes, nbytes);
        out += nbytes;
        chars++;
        i += seq;
    }
    dst[out] = '\0';
    return false;
}

bool text_sanitize(char *dst, size_t cap, const char *src, size_t len, size_t max_bytes)
{
    /* At most max_bytes bytes plus the terminating zero. */
    size_t limit = cap;
    if (max_bytes < cap - (cap > 0 ? 1u : 0u)) {
        limit = max_bytes + 1u;
    }
    return text_clean(dst, limit, src, len, SIZE_MAX, TEXT_KEEP_SPACES);
}
