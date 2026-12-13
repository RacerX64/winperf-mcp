/* services.c - the pure half of services.h. */
#include "core/services.h"

#include <stdlib.h>
#include <string.h>

static int cmp_entry(const void *pa, const void *pb)
{
    const svc_entry *a = pa;
    const svc_entry *b = pb;
    if (a->pid != b->pid) {
        return a->pid < b->pid ? -1 : 1;
    }
    return strcmp(a->name, b->name);
}

void svc_list_sort(svc_list *l)
{
    if (l->count > 1) {
        qsort(l->items, l->count, sizeof l->items[0], cmp_entry);
    }
}

size_t svc_find(const svc_list *l, uint32_t pid, size_t *first)
{
    size_t lo = 0, hi = l->count, n = 0;
    *first = 0;
    /* Binary search for the first entry with this pid (lower bound). */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (l->items[mid].pid < pid) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    *first = lo;
    while (lo + n < l->count && l->items[lo + n].pid == pid) {
        n++;
    }
    return n;
}
