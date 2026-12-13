/* test_gpu_summary.c - the GPU summing rules (tools/gpu_summary.h) on hand-made counters. */
#include <math.h>
#include <string.h>

#include "support/check.h"
#include "tools/gpu_summary.h"

#define NV "luid_0x00000000_0x20B788AF"   /* the RTX, as measured on the owner's machine */
#define SW "luid_0x00000000_0x000140B2"   /* the Basic Render Driver */

/* Counter results built in static memory (pdh_item is 176 bytes; C6262, see test_cpu_cores). */
typedef struct fixture {
    pdh_result r[GC_COUNT];
    pdh_item items[GC_COUNT][24];
} fixture;
static fixture fx;

static void reset(void)
{
    size_t c;
    memset(&fx, 0, sizeof fx);
    for (c = 0; c < GC_COUNT; c++) {
        fx.r[c].ok = true;
        fx.r[c].path = gpu_counter_paths[c];
        fx.r[c].items = fx.items[c];
    }
}

static void add(gpu_counter c, const char *instance, double value)
{
    pdh_item *it = &fx.items[c][fx.r[c].count++];
    (void)snprintf(it->instance, sizeof it->instance, "%s", instance);
    it->value = value;
    it->valid = true;
}

static bool near(double a, double b)
{
    return fabs(a - b) < 1e-9;
}

static double type_pct(const gpu_adapter_sum *a, const char *type)
{
    size_t i;
    for (i = 0; i < a->type_count; i++) {
        if (strcmp(a->types[i].type, type) == 0) return a->types[i].pct;
    }
    return -1.0;
}

static const gpu_proc_sum *proc(const gpu_summary *s, uint32_t pid)
{
    size_t i;
    for (i = 0; i < s->proc_count; i++) {
        if (s->procs[i].pid == pid) return &s->procs[i];
    }
    return NULL;
}

/* The 4K video measured on 2026-11-28, reduced: a browser decoding and drawing, the DWM
 * drawing, System copying; six Copy engines, two of them busy. */
static void test_video(void)
{
    arena a;
    static gpu_summary s; /* about 17 KB: static, not on the stack (C6262) */
    const gpu_adapter_sum *nv;
    const gpu_proc_sum *p;

    reset();
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_2_engtype_VideoDecode", 29.05);
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_0_engtype_3D", 13.78);
    add(GC_ENGINE_UTIL, "pid_1456_" NV "_phys_0_eng_0_engtype_3D", 2.46);
    add(GC_ENGINE_UTIL, "pid_38440_" NV "_phys_0_eng_0_engtype_3D", 0.19);
    add(GC_ENGINE_UTIL, "pid_4_" NV "_phys_0_eng_9_engtype_Copy", 0.44);
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_4_engtype_Copy", 0.02);
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_3_engtype_Copy", 0.0);
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_6_engtype_VideoEncode", 0.0);
    add(GC_ENGINE_UTIL, "pid_1456_" SW "_phys_0_eng_4_engtype_3D", 0.0);
    add(GC_PROC_DEDICATED, "pid_44008_" NV "_phys_0", 500e6);
    add(GC_PROC_SHARED, "pid_44008_" NV "_phys_0", 20e6);
    add(GC_PROC_DEDICATED, "pid_9999_" NV "_phys_0", 64e6); /* memory, no engine instance */
    add(GC_ADAPTER_DEDICATED, NV "_phys_0", 3936550912.0);
    add(GC_ADAPTER_SHARED, NV "_phys_0", 135852032.0);
    add(GC_ADAPTER_DEDICATED, SW "_phys_0", 0.0);

    arena_init(&a, 1u << 20);
    CHECK(gpu_summarize(fx.r, &a, &s) == WP_OK);
    CHECK(s.adapter_count == 2 && s.engine_instances == 9 && s.memory_instances == 3 && s.unparsed == 0);
    nv = gpu_summary_adapter(&s, 0, 0x20B788AFu);
    CHECK(nv != NULL && nv->has_engines);
    CHECK(near(nv->busiest_pct, 29.05));                    /* VideoDecode: Task Manager's GPU % */
    CHECK(near(type_pct(nv, "3D"), 13.78 + 2.46 + 0.19));   /* one engine, summed over processes */
    CHECK(near(type_pct(nv, "Copy"), 0.44));                /* the busiest Copy engine, not their sum */
    CHECK(near(type_pct(nv, "VideoEncode"), 0.0));          /* idle types are listed */
    CHECK(nv->type_count == 4);
    CHECK(nv->dedicated_ok && nv->dedicated_used == 3936550912u && nv->shared_used == 135852032u);
    p = proc(&s, 44008);
    CHECK(p != NULL && near(p->gpu_pct, 29.05) && strcmp(p->engine, "VideoDecode") == 0);
    CHECK(p->mem_ok && p->dedicated == 500000000u && p->shared == 20000000u);
    CHECK(s.procs[0].pid == 44008);                          /* busiest first */
    p = proc(&s, 9999);
    CHECK(p != NULL && !p->has_engines && p->gpu_pct == 0.0 && p->dedicated == 64000000u);
    CHECK(gpu_summary_adapter(&s, 0, 0x140B2u) != NULL);    /* the caller drops software adapters */
    arena_free(&a);
}

/* An engine's sum above 100 (counter noise) is capped and the raw figure kept; a process
 * with two instances of one engine has them summed; bad names are counted, not used. */
static void test_cap_duplicates_and_bad_names(void)
{
    arena a;
    static gpu_summary s; /* about 17 KB: static, not on the stack (C6262) */
    const gpu_adapter_sum *nv;

    reset();
    add(GC_ENGINE_UTIL, "pid_1_" NV "_phys_0_eng_0_engtype_3D", 70.0);
    add(GC_ENGINE_UTIL, "pid_2_" NV "_phys_0_eng_0_engtype_3D", 33.0);
    add(GC_ENGINE_UTIL, "pid_3_" NV "_phys_0_eng_1_engtype_Copy", 20.0);
    add(GC_ENGINE_UTIL, "pid_3_" NV "_phys_0_eng_1_engtype_Copy", 15.0);  /* same engine again */
    add(GC_ENGINE_UTIL, "pid_3_" NV "_phys_0_eng_2_engtype_Copy_1", 5.0); /* another type */
    add(GC_ENGINE_UTIL, "_Total", 99.0);
    add(GC_ENGINE_UTIL, NV "_phys_0", 1.0);                              /* wrong kind */
    fx.items[GC_ENGINE_UTIL][fx.r[GC_ENGINE_UTIL].count] = fx.items[GC_ENGINE_UTIL][0];
    fx.items[GC_ENGINE_UTIL][fx.r[GC_ENGINE_UTIL].count++].valid = false; /* PDH said not valid */
    fx.r[GC_PROC_DEDICATED].ok = false;                                   /* a refused counter */

    arena_init(&a, 1u << 20);
    CHECK(gpu_summarize(fx.r, &a, &s) == WP_OK);
    CHECK(s.unparsed == 2 && s.invalid == 1 && s.engine_instances == 5);
    nv = gpu_summary_adapter(&s, 0, 0x20B788AFu);
    CHECK(nv != NULL && near(nv->busiest_pct, 100.0) && near(nv->raw_max_pct, 103.0));
    CHECK(near(type_pct(nv, "3D"), 100.0) && near(type_pct(nv, "Copy"), 35.0) && near(type_pct(nv, "Copy_1"), 5.0));
    CHECK(near(proc(&s, 1)->gpu_pct, 70.0) && near(proc(&s, 3)->gpu_pct, 35.0));
    CHECK(strcmp(proc(&s, 3)->engine, "Copy") == 0);
    CHECK(!proc(&s, 1)->mem_ok);
    CHECK(!nv->dedicated_ok);
    arena_free(&a);
}

static void test_empty(void)
{
    arena a;
    static gpu_summary s; /* about 17 KB: static, not on the stack (C6262) */
    size_t c;
    reset();
    for (c = 0; c < GC_COUNT; c++) fx.r[c].ok = false; /* PDH refused everything */
    arena_init(&a, 1u << 20);
    CHECK(gpu_summarize(fx.r, &a, &s) == WP_OK);
    CHECK(s.adapter_count == 0 && s.proc_count == 0 && s.engine_instances == 0);
    arena_free(&a);
}

int main(void)
{
    test_video();
    test_cap_duplicates_and_bad_names();
    test_empty();
    return CHECK_DONE();
}
