/* sys_counters.c - see sys_counters.h. */
#include "core/sys_counters.h"

#include <string.h>

#include "core/cpu_cores.h" /* cpu_core_parse_instance */

#define PI_ALL "\\Processor Information(*)\\"
#define PI_TOTAL "\\Processor Information(_Total)\\"

const char *const sys_counter_paths[SC_COUNT] = {
    PI_ALL "% Processor Time",
    PI_TOTAL "% DPC Time",
    PI_TOTAL "% Interrupt Time",
    PI_TOTAL "% Processor Performance",
    "\\System\\Context Switches/sec",
    "\\Memory\\Page Reads/sec",
    "\\Memory\\Pages Input/sec",
    "\\Memory\\Standby Cache Core Bytes",
    "\\Memory\\Standby Cache Normal Priority Bytes",
    "\\Memory\\Standby Cache Reserve Bytes",
};

static sc_value unknown(sys_counter c, uint32_t pdh_status)
{
    sc_value v;
    memset(&v, 0, sizeof v);
    v.source = c;
    v.pdh_status = pdh_status;
    return v;
}

/* A counter without instances (or a single named instance): its one value. */
static sc_value single(const pdh_result *results, sys_counter c)
{
    const pdh_result *r = &results[c];
    sc_value v;
    if (!r->ok) {
        return unknown(c, r->pdh_status);
    }
    if (r->count < 1 || !r->items[0].valid) {
        return unknown(c, 0);
    }
    v = unknown(c, 0);
    v.ok = true;
    v.value = r->items[0].value;
    return v;
}

static void busiest_core(const pdh_result *r, sys_counters *out)
{
    size_t i;
    out->max_core_pct = unknown(SC_CORE_TIME, r->ok ? 0u : r->pdh_status);
    if (!r->ok) {
        return;
    }
    for (i = 0; i < r->count; i++) {
        uint32_t group, number;
        const pdh_item *it = &r->items[i];
        if (!it->valid || !cpu_core_parse_instance(it->instance, &group, &number)) {
            continue; /* _Total, group totals, or no valid value */
        }
        if (!out->max_core_pct.ok || it->value > out->max_core_pct.value ||
            (it->value == out->max_core_pct.value &&
             (group < out->max_core_group || (group == out->max_core_group && number < out->max_core_number)))) {
            out->max_core_pct.ok = true;
            out->max_core_pct.value = it->value;
            out->max_core_group = group;
            out->max_core_number = number;
        }
    }
}

void sys_counters_build(const pdh_result *results, sys_counters *out)
{
    sys_counter lists[3] = {SC_STANDBY_CORE, SC_STANDBY_NORMAL, SC_STANDBY_RESERVE};
    size_t i;

    memset(out, 0, sizeof *out);
    busiest_core(&results[SC_CORE_TIME], out);
    out->dpc_pct = single(results, SC_DPC_PCT);
    out->interrupt_pct = single(results, SC_INTERRUPT_PCT);
    out->perf_pct = single(results, SC_PERF_PCT);
    out->ctx_switches_per_s = single(results, SC_CTX_SWITCHES);
    out->hard_faults_per_s = single(results, SC_PAGE_READS);
    out->pages_input_per_s = single(results, SC_PAGES_INPUT);

    out->standby_bytes.ok = true;
    for (i = 0; i < 3; i++) {
        sc_value v = single(results, lists[i]);
        if (!v.ok) {
            out->standby_bytes = v; /* the first missing list names the reason */
            break;
        }
        out->standby_bytes.value += v.value;
    }
}

void sys_counters_unknown(sys_counters *out)
{
    memset(out, 0, sizeof *out);
    out->max_core_pct = unknown(SC_CORE_TIME, 0);
    out->dpc_pct = unknown(SC_DPC_PCT, 0);
    out->interrupt_pct = unknown(SC_INTERRUPT_PCT, 0);
    out->perf_pct = unknown(SC_PERF_PCT, 0);
    out->ctx_switches_per_s = unknown(SC_CTX_SWITCHES, 0);
    out->hard_faults_per_s = unknown(SC_PAGE_READS, 0);
    out->pages_input_per_s = unknown(SC_PAGES_INPUT, 0);
    out->standby_bytes = unknown(SC_STANDBY_CORE, 0);
}
