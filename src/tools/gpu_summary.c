/* gpu_summary.c - see gpu_summary.h. */
#include "tools/gpu_summary.h"

#include <stdlib.h>
#include <string.h>

typedef struct inst {
    gpu_instance g;
    double value;
} inst;

/* Parse one counter's instances of kind `want` into a new array; count the rest. */
static wp_status collect(const pdh_result *r, gpu_inst_kind want, arena *a, gpu_summary *s, inst **out, size_t *n)
{
    size_t i;
    *n = 0;
    *out = arena_alloc(a, (r->count > 0 ? r->count : 1u) * sizeof **out);
    if (*out == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; r->ok && i < r->count; i++) {
        inst *x = &(*out)[*n];
        if (!r->items[i].valid) {
            s->invalid++;
        } else if (!gpu_parse_instance(r->items[i].instance, &x->g) || x->g.kind != want || r->items[i].instance_cut) {
            s->unparsed++;
        } else {
            x->value = r->items[i].value > 0.0 ? r->items[i].value : 0.0;
            (*n)++;
        }
    }
    return WP_OK;
}

static int cmp_u32(uint32_t a, uint32_t b)
{
    return a < b ? -1 : (a > b ? 1 : 0);
}

/* By adapter, then engine, then pid: one engine's instances are side by side. */
static int cmp_by_engine(const void *x, const void *y)
{
    const gpu_instance *a = &((const inst *)x)->g, *b = &((const inst *)y)->g;
    int c;
    if ((c = cmp_u32(a->luid_high, b->luid_high)) != 0) return c;
    if ((c = cmp_u32(a->luid_low, b->luid_low)) != 0) return c;
    if ((c = cmp_u32(a->phys, b->phys)) != 0) return c;
    if ((c = cmp_u32(a->eng, b->eng)) != 0) return c;
    return cmp_u32(a->pid, b->pid);
}

/* By pid, then adapter, then engine: one process's instances on one adapter together. */
static int cmp_by_process(const void *x, const void *y)
{
    const gpu_instance *a = &((const inst *)x)->g, *b = &((const inst *)y)->g;
    int c;
    if ((c = cmp_u32(a->pid, b->pid)) != 0) return c;
    if ((c = cmp_u32(a->luid_high, b->luid_high)) != 0) return c;
    if ((c = cmp_u32(a->luid_low, b->luid_low)) != 0) return c;
    if ((c = cmp_u32(a->phys, b->phys)) != 0) return c;
    return cmp_u32(a->eng, b->eng);
}

static int cmp_proc_pct(const void *x, const void *y)
{
    const gpu_proc_sum *a = x, *b = y;
    if (a->gpu_pct != b->gpu_pct) return a->gpu_pct > b->gpu_pct ? -1 : 1;
    return cmp_u32(a->pid, b->pid);
}

static bool same_engine(const gpu_instance *a, const gpu_instance *b)
{
    return a->luid_high == b->luid_high && a->luid_low == b->luid_low && a->phys == b->phys && a->eng == b->eng;
}

static gpu_adapter_sum *adapter_for(gpu_summary *s, uint32_t high, uint32_t low)
{
    size_t i;
    for (i = 0; i < s->adapter_count; i++) {
        if (s->adapters[i].luid_high == high && s->adapters[i].luid_low == low) {
            return &s->adapters[i];
        }
    }
    if (s->adapter_count == GPU_SUM_ADAPTERS) {
        s->adapters_cut = true;
        return NULL;
    }
    s->adapters[s->adapter_count].luid_high = high;
    s->adapters[s->adapter_count].luid_low = low;
    return &s->adapters[s->adapter_count++];
}

/* Record one engine's summed percentage on its adapter. */
static void add_engine(gpu_summary *s, const gpu_instance *g, double sum)
{
    gpu_adapter_sum *ad = adapter_for(s, g->luid_high, g->luid_low);
    double pct = sum > 100.0 ? 100.0 : sum;
    size_t t;
    if (ad == NULL) {
        return;
    }
    ad->has_engines = true;
    if (sum > ad->raw_max_pct) ad->raw_max_pct = sum;
    if (pct > ad->busiest_pct) ad->busiest_pct = pct;
    for (t = 0; t < ad->type_count; t++) {
        size_t n = strlen(g->engtype);
        /* exact string ("Copy" and "Copy_1" differ), compared with lengths (tests/lint.cmake) */
        if (strlen(ad->types[t].type) == n && memcmp(ad->types[t].type, g->engtype, n) == 0) {
            if (pct > ad->types[t].pct) ad->types[t].pct = pct;
            return;
        }
    }
    if (ad->type_count == GPU_SUM_TYPES) {
        ad->types_cut = true;
        return;
    }
    (void)memcpy(ad->types[ad->type_count].type, g->engtype, sizeof g->engtype);
    ad->types[ad->type_count++].pct = pct;
}

static gpu_proc_sum *proc_for(gpu_summary *s, const gpu_instance *g)
{
    size_t i;
    for (i = s->proc_count; i-- > 0;) { /* newest first: callers add in pid order */
        gpu_proc_sum *p = &s->procs[i];
        if (p->pid == g->pid && p->luid_high == g->luid_high && p->luid_low == g->luid_low) {
            return p;
        }
        if (p->pid != g->pid) {
            break;
        }
    }
    s->procs[s->proc_count].pid = g->pid;
    s->procs[s->proc_count].luid_high = g->luid_high;
    s->procs[s->proc_count].luid_low = g->luid_low;
    return &s->procs[s->proc_count++];
}

wp_status gpu_summarize(const pdh_result *results, arena *a, gpu_summary *out)
{
    inst *eng = NULL, *ded = NULL, *sh = NULL, *ad_ded = NULL, *ad_sh = NULL;
    size_t ne = 0, nd = 0, ns = 0, nad = 0, nas = 0, i, j;
    wp_status st;

    memset(out, 0, sizeof *out);
    if ((st = collect(&results[GC_ENGINE_UTIL], GPU_INST_ENGINE, a, out, &eng, &ne)) != WP_OK ||
        (st = collect(&results[GC_PROC_DEDICATED], GPU_INST_PROCESS, a, out, &ded, &nd)) != WP_OK ||
        (st = collect(&results[GC_PROC_SHARED], GPU_INST_PROCESS, a, out, &sh, &ns)) != WP_OK ||
        (st = collect(&results[GC_ADAPTER_DEDICATED], GPU_INST_ADAPTER, a, out, &ad_ded, &nad)) != WP_OK ||
        (st = collect(&results[GC_ADAPTER_SHARED], GPU_INST_ADAPTER, a, out, &ad_sh, &nas)) != WP_OK) {
        return st;
    }
    out->engine_instances = ne;
    out->memory_instances = nd + ns;
    /* at most one process row per engine instance, plus one per memory instance */
    out->procs = arena_alloc(a, (ne + nd + ns + 1u) * sizeof *out->procs);
    if (out->procs == NULL) {
        return WP_ERR_NOMEM;
    }

    /* 1. engines: sum each engine over processes */
    qsort(eng, ne, sizeof *eng, cmp_by_engine);
    for (i = 0; i < ne; i = j) {
        double sum = 0.0;
        for (j = i; j < ne && same_engine(&eng[j].g, &eng[i].g); j++) {
            sum += eng[j].value;
        }
        add_engine(out, &eng[i].g, sum);
    }

    /* 2. processes: each one's busiest engine per adapter (a process may hold several
     * instances of one engine: summed first, like the engine total) */
    qsort(eng, ne, sizeof *eng, cmp_by_process);
    for (i = 0; i < ne; i = j) {
        double sum = 0.0;
        gpu_proc_sum *p;
        for (j = i; j < ne && eng[j].g.pid == eng[i].g.pid && same_engine(&eng[j].g, &eng[i].g); j++) {
            sum += eng[j].value;
        }
        p = proc_for(out, &eng[i].g);
        if (sum > 100.0) sum = 100.0;
        if (!p->has_engines || sum > p->gpu_pct) {
            p->gpu_pct = sum;
            (void)memcpy(p->engine, eng[i].g.engtype, sizeof p->engine);
        }
        p->has_engines = true;
    }

    /* 3. process memory, summed over physical adapters; a process with memory but no
     * engine instance gets a row of its own (gpu_pct 0) */
    for (i = 0; i < nd + ns; i++) {
        const inst *m = i < nd ? &ded[i] : &sh[i - nd];
        gpu_proc_sum *p = NULL;
        for (j = 0; j < out->proc_count && p == NULL; j++) {
            if (out->procs[j].pid == m->g.pid && out->procs[j].luid_high == m->g.luid_high &&
                out->procs[j].luid_low == m->g.luid_low) {
                p = &out->procs[j];
            }
        }
        if (p == NULL) {
            p = &out->procs[out->proc_count++];
            p->pid = m->g.pid;
            p->luid_high = m->g.luid_high;
            p->luid_low = m->g.luid_low;
        }
        p->mem_ok = true;
        if (i < nd) p->dedicated += (uint64_t)m->value;
        else p->shared += (uint64_t)m->value;
    }

    /* 4. adapter memory, summed over physical adapters */
    for (i = 0; i < nad + nas; i++) {
        const inst *m = i < nad ? &ad_ded[i] : &ad_sh[i - nad];
        gpu_adapter_sum *ad = adapter_for(out, m->g.luid_high, m->g.luid_low);
        if (ad == NULL) continue;
        if (i < nad) { ad->dedicated_ok = true; ad->dedicated_used += (uint64_t)m->value; }
        else { ad->shared_ok = true; ad->shared_used += (uint64_t)m->value; }
    }

    qsort(out->procs, out->proc_count, sizeof *out->procs, cmp_proc_pct);
    return WP_OK;
}

const gpu_adapter_sum *gpu_summary_adapter(const gpu_summary *s, uint32_t luid_high, uint32_t luid_low)
{
    size_t i;
    for (i = 0; i < s->adapter_count; i++) {
        if (s->adapters[i].luid_high == luid_high && s->adapters[i].luid_low == luid_low) {
            return &s->adapters[i];
        }
    }
    return NULL;
}
