/* proc_find.c - see proc_find.h. */
#include "core/proc_find.h"

#include <string.h>

#include "core/hist_name.h"

void proc_find_name_form(const char *s, size_t len, char out[PROC_NAME_MAX], bool *cut)
{
    size_t n = len;
    *cut = false;
    if (n > PROC_NAME_MAX - 1u) {
        n = PROC_NAME_MAX - 1u;
        /* back up to the start of a UTF-8 character: continuation bytes are 10xxxxxx */
        while (n > 0 && ((unsigned char)s[n] & 0xC0u) == 0x80u) n--;
        *cut = true;
    }
    memcpy(out, s, n);
    out[n] = '\0';
}

bool proc_find_no_extension(const char *name)
{
    return strchr(name, '.') == NULL;
}

/* Newer first: a larger create time; for equal times the larger pid (any fixed order will do). */
static bool newer(const proc_entry *a, const proc_entry *b)
{
    return a->create_time_100ns != b->create_time_100ns ? a->create_time_100ns > b->create_time_100ns
                                                         : a->pid > b->pid;
}

wp_status proc_find(const proc_snapshot *snap, const char *name, arena *a, const proc_entry ***out, size_t *shown,
                    size_t *matches)
{
    /* `const proc_entry **` is an array of pointers into the snapshot: the rows are not copied. */
    const proc_entry **list = arena_alloc(a, PROC_FIND_MAX_ROWS * sizeof list[0]);
    size_t n = 0, i, j;

    *out = NULL;
    *shown = 0;
    *matches = 0;
    if (list == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < snap->proc_count; i++) {
        const proc_entry *p = &snap->procs[i];
        if (p->pid == 0 || !hist_name_equal(p->name, name)) continue;
        (*matches)++;
        /* keep the newest PROC_FIND_MAX_ROWS, in order: insert, dropping the oldest when full */
        if (n == PROC_FIND_MAX_ROWS && !newer(p, list[n - 1])) continue;
        if (n < PROC_FIND_MAX_ROWS) n++;
        for (j = n - 1; j > 0 && newer(p, list[j - 1]); j--) list[j] = list[j - 1];
        list[j] = p;
    }
    *out = list;
    *shown = n;
    return WP_OK;
}

size_t proc_find_rows_within(size_t base, const size_t *row_chars, size_t count, size_t budget)
{
    size_t used = base, i;
    for (i = 0; i < count; i++) {
        size_t add = row_chars[i] + (i > 0 ? 1u : 0u);
        if (i > 0 && used + add > budget) break;
        used += add;
    }
    return i;
}

const proc_entry *proc_find_parent(const proc_snapshot *snap, const proc_entry *p)
{
    const proc_entry *found = NULL;
    size_t i;
    if (p->parent_pid == 0) return NULL;
    for (i = 0; i < snap->proc_count; i++) { /* the newest with that pid, as process_detail */
        const proc_entry *c = &snap->procs[i];
        if (c->pid == p->parent_pid && (found == NULL || c->create_time_100ns > found->create_time_100ns)) found = c;
    }
    if (found == NULL || found->pid == p->pid || found->create_time_100ns > p->create_time_100ns) return NULL;
    return found;
}
