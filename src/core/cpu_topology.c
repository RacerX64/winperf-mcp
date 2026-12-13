/* cpu_topology.c - the pure part of cpu_topology.h. */
#include "core/cpu_topology.h"

#include <stdlib.h>

static int cmp_lp(const void *x, const void *y)
{
    const cpu_lp *a = x, *b = y;
    if (a->group != b->group) return a->group < b->group ? -1 : 1;
    if (a->number != b->number) return a->number < b->number ? -1 : 1;
    return 0;
}

void cpu_topology_sort(cpu_topology *t)
{
    if (t->count > 1) {
        qsort(t->lps, t->count, sizeof t->lps[0], cmp_lp);
    }
}

const cpu_lp *cpu_topology_find(const cpu_topology *t, uint32_t group, uint32_t number)
{
    cpu_lp key;
    key.group = group;
    key.number = number;
    /* bsearch: the standard library's binary search over a sorted array */
    return t->lps != NULL ? bsearch(&key, t->lps, t->count, sizeof t->lps[0], cmp_lp) : NULL;
}
