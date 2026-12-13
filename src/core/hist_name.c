/*
 * hist_name.c - see hist_name.h.
 */
#include "core/hist_name.h"

#include <string.h>

/* The length of the UTF-8 character starting at s[i] (1-4), or 0 if it is not valid there:
 * a bad lead byte, a missing or bad continuation byte, an overlong form, a surrogate, or a
 * value above U+10FFFF. *cp gets the code point. */
static size_t utf8_char(const unsigned char *s, size_t len, size_t i, unsigned long *cp)
{
    unsigned char c = s[i];
    size_t n, k;
    unsigned long v, min;
    if (c < 0x80u) {
        *cp = c;
        return 1u;
    }
    if ((c & 0xE0u) == 0xC0u) {
        n = 2u; v = c & 0x1Fu; min = 0x80u;
    } else if ((c & 0xF0u) == 0xE0u) {
        n = 3u; v = c & 0x0Fu; min = 0x800u;
    } else if ((c & 0xF8u) == 0xF0u) {
        n = 4u; v = c & 0x07u; min = 0x10000u;
    } else {
        return 0u;
    }
    if (i + n > len) return 0u;
    for (k = 1u; k < n; k++) {
        if ((s[i + k] & 0xC0u) != 0x80u) return 0u;
        v = (v << 6) | (s[i + k] & 0x3Fu);
    }
    if (v < min || v > 0x10FFFFul || (v >= 0xD800u && v <= 0xDFFFu)) return 0u;
    *cp = v;
    return n;
}

bool hist_name_parse(const char *s, size_t len, char out[HIST_NAME_MAX], bool *cut, const char **why)
{
    /* A local copy, zero-terminated, for hist_copy_name: the input may be up to 1 020 bytes. */
    char whole[HIST_NAME_IN_BYTES + 1u];
    const unsigned char *u = (const unsigned char *)s;
    size_t i = 0, chars = 0, n;
    unsigned long cp = 0;
    out[0] = '\0';
    *cut = false;
    if (s == NULL || len == 0u) {
        *why = "empty";
        return false;
    }
    if (len > HIST_NAME_IN_BYTES) {
        *why = "longer than 255 characters";
        return false;
    }
    while (i < len) {
        n = utf8_char(u, len, i, &cp);
        if (n == 0u) {
            *why = "not valid UTF-8";
            return false;
        }
        if (cp < 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu)) {
            *why = "contains a control character";
            return false;
        }
        if (cp < 0x80u && strchr("\\/:*?\"<>|", (int)cp) != NULL) {
            *why = "contains a wildcard or a path character (\\ / : * ? \" < > |): give one file name, e.g. spinner.exe";
            return false;
        }
        i += n;
        chars++;
    }
    if (chars > HIST_NAME_IN_CHARS) {
        *why = "longer than 255 characters";
        return false;
    }
    if (cp == (unsigned long)' ' || cp == (unsigned long)'.') {
        *why = "ends in a space or a dot";
        return false;
    }
    memcpy(whole, s, len);
    whole[len] = '\0';
    hist_copy_name(out, whole);
    *cut = strlen(out) < len;
    return true;
}

bool hist_name_equal(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y - 'A' + 'a');
        if (x != y) return false;
        if (x == '\0') return true;
    }
}

bool hist_event_name_cut(const hist_event *e)
{
    return e->kind == (uint8_t)HIST_EV_EXITED && e->source == (uint8_t)HIST_SRC_ETW && e->parent_pid == 0u &&
           strlen(e->name) == HIST_SHORT_NAME_LEN;
}

bool hist_name_selects(const hist_event *e, const char *asked)
{
    size_t i;
    if (hist_name_equal(e->name, asked)) return true;
    if (!hist_event_name_cut(e)) return false;
    for (i = 0; i < HIST_SHORT_NAME_LEN; i++) { /* a shorter `asked` ends here: its 0 differs */
        unsigned char x = (unsigned char)e->name[i], y = (unsigned char)asked[i];
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}
