/*
 * cfg_path.c - do two spellings of a Windows path name the same file, as far as text can tell?
 * (cfg_edit.h; DESIGN.md D22.)
 *
 * An AI app that rewrites its own configuration file may spell this program's path another way
 * than this program wrote it. An entry is still this program's own then, so the comparison is
 * the one Windows makes for file names, as far as it can be made without asking the disk:
 *   - '/' and '\' are the same separator;
 *   - a run of separators counts as one (two at the very start stay two: a network path);
 *   - the letters A to Z compare without regard to case;
 *   - spaces and dots at the very end are dropped, as Windows drops them.
 * Every other character must be identical. So a path that differs in the case of a letter
 * outside A to Z, a short (8.3) name, a path with an environment variable or a "\\?\" prefix,
 * a wrapper, or another program in front, is NOT the same: the entry is then kept, never
 * removed. The rule errs toward keeping.
 *
 * Both strings are already decoded from JSON (yyjson's decoded value, or this program's own
 * record), so an escape such as \u005c has become the character it stands for.
 *
 * C note: `char` strings here are UTF-8. A letter outside A to Z is two or more bytes, each
 * 0x80 or above, so comparing bytes compares such letters exactly.
 */
#include "setup/cfg_edit.h"

#include <string.h>

#define PATH_ROOM (4u * CFG_COMMAND_MAX)

/* The normal form, in out[0..n). False when the spelling is longer than any this program
 * accepts as its own. */
static bool normal(const char *s, char *out, size_t *n)
{
    size_t len = strlen(s), i, w = 0;
    if (len == 0 || len >= PATH_ROOM) return false;
    for (i = 0; i < len; i++) {
        char c = s[i];
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == '\\' && w > 0 && out[w - 1] == '\\' && w != 1) continue; /* a run is one; "\\" at the start stays */
        out[w++] = c;
    }
    while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '.')) w--;
    *n = w;
    return w > 0;
}

bool cfg_same_path(const char *a, const char *b)
{
    char na[PATH_ROOM], nb[PATH_ROOM];
    size_t la = 0, lb = 0;
    if (a == NULL || b == NULL || !normal(a, na, &la) || !normal(b, nb, &lb)) return false;
    return la == lb && memcmp(na, nb, la) == 0;
}
