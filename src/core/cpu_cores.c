#include "core/cpu_cores.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI "\\Processor Information(*)\\"

const char *const cpu_core_paths[CM_COUNT] = {
    PI "% Processor Time",   PI "% User Time",      PI "% Privileged Time",
    PI "% DPC Time",         PI "% Interrupt Time", PI "Interrupts/sec",
    PI "DPCs Queued/sec",    PI "% C1 Time",        PI "% C2 Time",
    PI "% C3 Time",          PI "% Processor Performance",
    PI "Processor Frequency", PI "% Processor Utility", PI "Parking Status",
    PI "% Performance Limit", PI "Performance Limit Flags",
};

const char *const cpu_core_names[CM_COUNT] = {
    "total_pct", "user_pct", "kernel_pct", "dpc_pct", "interrupt_pct", "interrupts_per_s",
    "dpcs_per_s", "c1_pct", "c2_pct", "c3_pct", "perf_pct", "freq_mhz", "utility_pct",
    "parked", "perf_limit_pct", "perf_limit_flags",
};

/* Read a decimal number of at most 9 digits; advances *p. */
static bool read_uint(const char **p, uint32_t *out)
{
    uint32_t v = 0;
    int digits = 0;
    while (**p >= '0' && **p <= '9' && digits < 9) {
        v = v * 10u + (uint32_t)(**p - '0');
        (*p)++;
        digits++;
    }
    *out = v;
    return digits > 0;
}

bool cpu_core_parse_instance(const char *name, uint32_t *group, uint32_t *number)
{
    const char *p = name;
    if (!read_uint(&p, group) || *p != ',') {
        return false;
    }
    p++;
    return read_uint(&p, number) && *p == '\0';
}

static int cmp_row(const void *pa, const void *pb)
{
    const core_row *a = pa;
    const core_row *b = pb;
    if (a->group != b->group) {
        return a->group < b->group ? -1 : 1;
    }
    return a->number < b->number ? -1 : (a->number > b->number ? 1 : 0);
}

/* The row for (group, number), or NULL. Rows are few (one per logical processor). */
static core_row *find_row(core_table *t, uint32_t group, uint32_t number)
{
    size_t i;
    for (i = 0; i < t->count; i++) {
        if (t->rows[i].group == group && t->rows[i].number == number) {
            return &t->rows[i];
        }
    }
    return NULL;
}

/* Index of the row with the largest valid value of metric m, or -1. */
static int argmax(const core_table *t, core_metric m)
{
    int best = -1;
    size_t i;
    for (i = 0; i < t->count; i++) {
        if (t->rows[i].valid[m] && (best < 0 || t->rows[i].value[m] > t->rows[(size_t)best].value[m])) {
            best = (int)i;
        }
    }
    return best;
}

wp_status cpu_cores_build(const pdh_result *results, arena *a, core_table *out)
{
    size_t cap = 0;
    size_t m, i;

    memset(out, 0, sizeof *out);
    out->busiest = out->max_dpc = out->max_interrupt = -1;
    (void)memcpy(out->total.id, "_Total", sizeof "_Total");

    /* Room for the largest instance list any counter returned. */
    for (m = 0; m < CM_COUNT; m++) {
        if (results[m].ok && results[m].count > cap) {
            cap = results[m].count;
        }
    }
    out->rows = arena_alloc(a, (cap > 0 ? cap : 1u) * sizeof out->rows[0]);
    if (out->rows == NULL) {
        return WP_ERR_NOMEM;
    }

    for (m = 0; m < CM_COUNT; m++) {
        if (!results[m].ok) {
            continue; /* the whole counter is missing: every row keeps valid[m] = false */
        }
        for (i = 0; i < results[m].count; i++) {
            const pdh_item *it = &results[m].items[i];
            uint32_t g, n;
            core_row *row;
            if (strcmp(it->instance, "_Total") == 0) {
                out->has_total = true;
                out->total.value[m] = it->value;
                out->total.valid[m] = it->valid;
                continue;
            }
            if (!cpu_core_parse_instance(it->instance, &g, &n)) {
                continue; /* "0,_Total" (a group total) or something unexpected */
            }
            row = find_row(out, g, n);
            if (row == NULL) {
                if (out->count >= cap) {
                    continue; /* more processors than the largest list: cannot happen */
                }
                row = &out->rows[out->count++];
                row->group = g;
                row->number = n;
                /* Built from the parsed numbers with a bounded write, never copied from the
                 * instance text, so the id can never overflow its buffer. */
                (void)snprintf(row->id, sizeof row->id, "%u,%u", (unsigned)g, (unsigned)n);
            }
            row->value[m] = it->value;
            row->valid[m] = it->valid;
            row->cstatus[m] = it->cstatus;
        }
    }
    if (out->count > 1) {
        qsort(out->rows, out->count, sizeof out->rows[0], cmp_row);
    }
    out->busiest = argmax(out, CM_TOTAL_PCT);
    out->max_dpc = argmax(out, CM_DPC_PCT);
    out->max_interrupt = argmax(out, CM_INTERRUPT_PCT);
    return WP_OK;
}
