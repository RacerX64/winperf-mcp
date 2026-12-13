/* privacy_text.c - see privacy_text.h. */
#include "core/privacy_text.h"

#include <string.h>

#include "core/text.h"

const char *privacy_shown(arena *a, const char *raw, size_t len, size_t max_chars, unsigned clean_flags,
                          const ev_names *names, ev_mask_stats *st, bool *cut)
{
    size_t cap = max_chars * 4u + 1u, n;
    char *work = arena_alloc(a, len + 1u), *out = arena_alloc(a, cap);
    bool c;
    if (work == NULL || out == NULL) return NULL;
    if (len > 0u) memcpy(work, raw, len);
    n = ev_mask_text(work, len, names, st); /* never longer: the copy is large enough */
    c = text_clean(out, cap, work, n, max_chars, clean_flags);
    if (cut != NULL) *cut = c;
    return out;
}
