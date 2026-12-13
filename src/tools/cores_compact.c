/*
 * cores_compact.c - rows and the compact default view of cpu_core_activity (Phase 5,
 * owner-approved 2026-11-28: schema_version 3). A 24-processor PC gave about 2 500 tokens
 * of rows, most of them parked processors at 0-3%; the default view keeps the summary, one
 * line per core class, the unparked processor numbers and at most six "notable" rows
 * (CORES_NOTABLE_MAX; eight until 2026-11-28, when the owner lowered it so the worst case
 * stays under 1 000 tokens: tests/test_cpu_core_activity.c, test_worst_case_size).
 */
#include <string.h>

#include "tools/cores_parts.h"
#include "tools/proc_rows.h"

/* Output order and rounding of each counter (cpu_core_names gives the JSON name).
 * freq_mhz is the nominal frequency, the same on every core: it goes to summary only.
 * Decimals -1: a flag written as true/false (Parking Status). */
static const struct { core_metric m; int decimals; } fields[] = {
    {CM_TOTAL_PCT, 1}, {CM_USER_PCT, 1}, {CM_KERNEL_PCT, 1}, {CM_DPC_PCT, 2}, {CM_INTERRUPT_PCT, 2},
    {CM_INTERRUPTS_PER_S, 0}, {CM_DPCS_PER_S, 0}, {CM_C1_PCT, 1}, {CM_C2_PCT, 1}, {CM_C3_PCT, 1},
    {CM_PERF_PCT, 1}, {CM_UTILITY_PCT, 1}, {CM_PARKING, -1}, {CM_PERF_LIMIT_PCT, 1},
    {CM_PERF_LIMIT_FLAGS, 0},
};

static bool add_metric(yyjson_mut_doc *doc, yyjson_mut_val *o, const core_row *row, core_metric m, int decimals)
{
    const char *key = cpu_core_names[m];
    if (!row->valid[m]) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    if (decimals < 0) {
        return yyjson_mut_obj_add_bool(doc, o, key, row->value[m] != 0.0);
    }
    return proc_rows_add_rate(doc, o, key, true, row->value[m], decimals);
}

yyjson_mut_val *cores_row_json(yyjson_mut_doc *doc, const core_row *row, const cpu_topology *topo)
{
    const cpu_lp *lp = cpu_topology_find(topo, row->group, row->number);
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    size_t f;
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "group", row->group) ||
        !yyjson_mut_obj_add_uint(doc, o, "number", row->number) ||
        !(lp != NULL ? yyjson_mut_obj_add_uint(doc, o, "physical_core", lp->core)
                     : yyjson_mut_obj_add_null(doc, o, "physical_core")) ||
        !(lp != NULL ? yyjson_mut_obj_add_uint(doc, o, "efficiency_class", lp->efficiency_class)
                     : yyjson_mut_obj_add_null(doc, o, "efficiency_class"))) {
        return NULL;
    }
    for (f = 0; f < sizeof fields / sizeof fields[0]; f++) {
        if (!add_metric(doc, o, row, fields[f].m, fields[f].decimals)) {
            return NULL;
        }
    }
    return o;
}

bool cores_row_throttled(const core_row *row)
{
    return row->valid[CM_PERF_LIMIT_PCT] && row->value[CM_PERF_LIMIT_PCT] < CORES_THROTTLED_BELOW;
}

/* ---- by_class ------------------------------------------------------------------------ */

#define MAX_CLASSES 8u /* Windows reports a handful of classes at most; more fall into "other" */

typedef struct class_sum {
    bool known;          /* false: the row had no topology label (class null) */
    uint32_t cls;
    size_t count, total_n, perf_n, parked, throttled;
    double total_sum, total_max, perf_sum;
} class_sum;

static class_sum *class_for(class_sum *c, size_t *n, bool known, uint32_t cls)
{
    size_t i;
    for (i = 0; i < *n; i++) {
        if (c[i].known == known && (!known || c[i].cls == cls)) {
            return &c[i];
        }
    }
    if (*n == MAX_CLASSES) {
        return NULL;
    }
    memset(&c[*n], 0, sizeof c[*n]);
    c[*n].known = known;
    c[*n].cls = cls;
    return &c[(*n)++];
}

static wp_status add_by_class(yyjson_mut_doc *doc, yyjson_mut_val *data, const core_table *t,
                              const cpu_topology *topo)
{
    class_sum c[MAX_CLASSES];
    size_t n = 0, i, j;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);

    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < t->count; i++) {
        const core_row *r = &t->rows[i];
        const cpu_lp *lp = cpu_topology_find(topo, r->group, r->number);
        class_sum *s = class_for(c, &n, lp != NULL, lp != NULL ? lp->efficiency_class : 0u);
        if (s == NULL) {
            continue;
        }
        s->count++;
        if (r->valid[CM_TOTAL_PCT]) {
            s->total_sum += r->value[CM_TOTAL_PCT];
            s->total_max = s->total_n == 0 || r->value[CM_TOTAL_PCT] > s->total_max ? r->value[CM_TOTAL_PCT] : s->total_max;
            s->total_n++;
        }
        if (r->valid[CM_PERF_PCT]) {
            s->perf_sum += r->value[CM_PERF_PCT];
            s->perf_n++;
        }
        s->parked += r->valid[CM_PARKING] && r->value[CM_PARKING] != 0.0 ? 1u : 0u;
        s->throttled += cores_row_throttled(r) ? 1u : 0u;
    }
    /* Performance cores (higher class) first; an unlabelled group last. */
    for (i = 1; i < n; i++) {
        for (j = i; j > 0 && (!c[j - 1].known || (c[j].known && c[j].cls > c[j - 1].cls)); j--) {
            class_sum tmp = c[j];
            c[j] = c[j - 1];
            c[j - 1] = tmp;
        }
    }
    for (i = 0; i < n; i++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL ||
            !(c[i].known ? yyjson_mut_obj_add_uint(doc, o, "efficiency_class", c[i].cls)
                         : yyjson_mut_obj_add_null(doc, o, "efficiency_class")) ||
            !yyjson_mut_obj_add_uint(doc, o, "logical_count", c[i].count) ||
            !proc_rows_add_rate(doc, o, "mean_total_pct", c[i].total_n > 0,
                                c[i].total_n > 0 ? c[i].total_sum / (double)c[i].total_n : 0.0, 1) ||
            !proc_rows_add_rate(doc, o, "max_total_pct", c[i].total_n > 0, c[i].total_max, 1) ||
            !proc_rows_add_rate(doc, o, "mean_perf_pct", c[i].perf_n > 0,
                                c[i].perf_n > 0 ? c[i].perf_sum / (double)c[i].perf_n : 0.0, 1) ||
            !yyjson_mut_obj_add_uint(doc, o, "parked_count", c[i].parked) ||
            !yyjson_mut_obj_add_uint(doc, o, "throttled_count", c[i].throttled) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, data, "by_class", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* ---- unparked: [{"group": 0, "numbers": [0, 2, 4]}] ----------------------------------- */

static wp_status add_unparked(yyjson_mut_doc *doc, yyjson_mut_val *data, const core_table *t)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc), *numbers = NULL;
    bool any_known = false;
    uint32_t group = 0;
    size_t i;

    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < t->count; i++) { /* rows are sorted by group, then number */
        const core_row *r = &t->rows[i];
        if (!r->valid[CM_PARKING]) {
            continue;
        }
        any_known = true;
        if (r->value[CM_PARKING] != 0.0) {
            continue; /* parked */
        }
        if (numbers == NULL || r->group != group) {
            yyjson_mut_val *g = yyjson_mut_obj(doc);
            numbers = yyjson_mut_arr(doc);
            group = r->group;
            if (g == NULL || numbers == NULL || !yyjson_mut_obj_add_uint(doc, g, "group", group) ||
                !yyjson_mut_obj_add_val(doc, g, "numbers", numbers) || !yyjson_mut_arr_append(arr, g)) {
                return WP_ERR_NOMEM;
            }
        }
        if (!yyjson_mut_arr_add_uint(doc, numbers, r->number)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!any_known) {
        return yyjson_mut_obj_add_null(doc, data, "unparked") ? WP_OK : WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_val(doc, data, "unparked", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* ---- notable -------------------------------------------------------------------------- */

/* The reasons, in the order they are tested and written. */
enum { WHY_BUSIEST, WHY_BUSY, WHY_MAX_DPC, WHY_MAX_INTERRUPT, WHY_THROTTLED, WHY_INVALID, WHY_COUNT };
static const char *const why_names[WHY_COUNT] = {"busiest", "busy", "max_dpc", "max_interrupt", "throttled",
                                                 "invalid"};

#define BUSY_AT_LEAST 20.0   /* a "busy" row: total_pct at least this */
#define DPC_ABOVE 0.5        /* max_dpc / max_interrupt rows only above this */

/* C note: `why` holds one bit per reason for each row (bit k set = reason k applies);
 * `order` lists the rows in the order they first became notable. Both come from the
 * arena, sized by the number of rows. */
typedef struct notable_set {
    unsigned *why;
    size_t *order;
    size_t count;
} notable_set;

static void mark(notable_set *s, int row, unsigned reason)
{
    if (row < 0) {
        return;
    }
    if (s->why[row] == 0u) {
        s->order[s->count++] = (size_t)row;
    }
    s->why[row] |= 1u << reason;
}

/* A counter missing on this row while another row has it: the row's own problem, not a
 * counter this CPU lacks (that case is one degraded[] entry and not "notable"). */
static bool row_has_invalid(const core_table *t, const core_row *r)
{
    size_t m, i;
    for (m = 0; m < CM_COUNT; m++) {
        if (m == CM_FREQ_MHZ || r->valid[m]) {
            continue;
        }
        for (i = 0; i < t->count; i++) {
            if (t->rows[i].valid[m]) {
                return true;
            }
        }
    }
    return false;
}

static void pick_notable(const core_table *t, notable_set *s)
{
    size_t i, k;
    mark(s, t->busiest, WHY_BUSIEST);
    for (k = 0; k < 3u; k++) { /* the next three busiest, if busy enough */
        int best = -1;
        for (i = 0; i < t->count; i++) {
            const core_row *r = &t->rows[i];
            if (r->valid[CM_TOTAL_PCT] && r->value[CM_TOTAL_PCT] >= BUSY_AT_LEAST &&
                (s->why[i] & ((1u << WHY_BUSIEST) | (1u << WHY_BUSY))) == 0u &&
                (best < 0 || r->value[CM_TOTAL_PCT] > t->rows[(size_t)best].value[CM_TOTAL_PCT])) {
                best = (int)i;
            }
        }
        mark(s, best, WHY_BUSY);
    }
    if (t->max_dpc >= 0 && t->rows[t->max_dpc].value[CM_DPC_PCT] > DPC_ABOVE) {
        mark(s, t->max_dpc, WHY_MAX_DPC);
    }
    if (t->max_interrupt >= 0 && t->rows[t->max_interrupt].value[CM_INTERRUPT_PCT] > DPC_ABOVE) {
        mark(s, t->max_interrupt, WHY_MAX_INTERRUPT);
    }
    for (i = 0; i < t->count; i++) {
        if (cores_row_throttled(&t->rows[i])) {
            mark(s, (int)i, WHY_THROTTLED);
        }
        if (row_has_invalid(t, &t->rows[i])) {
            mark(s, (int)i, WHY_INVALID);
        }
    }
}

static wp_status add_notable(yyjson_mut_doc *doc, yyjson_mut_val *data, const core_table *t,
                             const cpu_topology *topo, arena *a)
{
    notable_set s;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i, shown;
    unsigned k;

    memset(&s, 0, sizeof s);
    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    if (t->count > 0) {
        s.why = arena_alloc(a, t->count * sizeof s.why[0]);
        s.order = arena_alloc(a, t->count * sizeof s.order[0]);
        if (s.why == NULL || s.order == NULL) {
            return WP_ERR_NOMEM;
        }
        memset(s.why, 0, t->count * sizeof s.why[0]);
        pick_notable(t, &s);
    }
    shown = s.count < CORES_NOTABLE_MAX ? s.count : CORES_NOTABLE_MAX;
    for (i = 0; i < shown; i++) {
        size_t r = s.order[i];
        yyjson_mut_val *why = yyjson_mut_arr(doc);
        yyjson_mut_val *row = cores_row_json(doc, &t->rows[r], topo);
        if (why == NULL || row == NULL) {
            return WP_ERR_NOMEM;
        }
        for (k = 0; k < WHY_COUNT; k++) {
            if ((s.why[r] & (1u << k)) != 0u && !yyjson_mut_arr_add_str(doc, why, why_names[k])) {
                return WP_ERR_NOMEM;
            }
        }
        /* "why" first, so a reader sees the reason before the numbers. */
        if (!yyjson_mut_obj_insert(row, yyjson_mut_str(doc, "why"), why, 0) || !yyjson_mut_arr_append(arr, row)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, data, "notable", arr) &&
                   yyjson_mut_obj_add_uint(doc, data, "notable_omitted", s.count - shown)
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status cores_add_compact(yyjson_mut_doc *doc, yyjson_mut_val *data, const core_table *t,
                            const cpu_topology *topo, arena *a)
{
    wp_status st;
    if ((st = add_by_class(doc, data, t, topo)) != WP_OK || (st = add_unparked(doc, data, t)) != WP_OK) {
        return st;
    }
    return add_notable(doc, data, t, topo, a);
}
