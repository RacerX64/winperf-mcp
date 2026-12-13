/* disk_counters.c - the pure part of disk_counters.h. */
#include "core/disk_counters.h"

#include <string.h>

#define PD "\\PhysicalDisk(*)\\"

const char *const disk_counter_paths[DM_COUNT] = {
    PD "Avg. Disk sec/Transfer", PD "Avg. Disk sec/Read", PD "Avg. Disk sec/Write",
    PD "Avg. Disk Queue Length", PD "Disk Read Bytes/sec", PD "Disk Write Bytes/sec",
    PD "Disk Transfers/sec",     PD "% Idle Time",
};

static disk_row *row_for(disk_table *t, size_t cap, const pdh_item *it)
{
    size_t i;
    if (strcmp(it->instance, "_Total") == 0) {
        if (!t->has_total) {
            (void)memcpy(t->total.name, "_Total", sizeof "_Total");
            t->has_total = true;
        }
        return &t->total;
    }
    for (i = 0; i < t->count; i++) {
        if (strcmp(t->rows[i].name, it->instance) == 0) {
            return &t->rows[i];
        }
    }
    if (t->count == cap) {
        return NULL;
    }
    (void)memcpy(t->rows[t->count].name, it->instance, sizeof it->instance);
    t->rows[t->count].name_cut = it->instance_cut;
    return &t->rows[t->count++];
}

wp_status disk_table_build(const pdh_result *results, arena *a, disk_table *out)
{
    size_t cap = 0, m, i;
    memset(out, 0, sizeof *out);
    for (m = 0; m < DM_COUNT; m++) {
        cap += results[m].ok ? results[m].count : 0u; /* every name at most once per counter */
    }
    out->rows = arena_alloc(a, (cap > 0 ? cap : 1u) * sizeof out->rows[0]);
    if (out->rows == NULL) {
        return WP_ERR_NOMEM;
    }
    for (m = 0; m < DM_COUNT; m++) {
        for (i = 0; results[m].ok && i < results[m].count; i++) {
            const pdh_item *it = &results[m].items[i];
            disk_row *r = row_for(out, cap, it);
            if (r != NULL && it->valid) {
                r->value[m] = it->value;
                r->valid[m] = true;
            }
        }
    }
    return WP_OK;
}
