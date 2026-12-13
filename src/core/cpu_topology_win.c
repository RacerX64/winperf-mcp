/*
 * cpu_topology_win.c - cpu_topology.h on GetLogicalProcessorInformationEx. Sources
 * (Microsoft Learn, read 2026-11-28): GetLogicalProcessorInformationEx,
 * SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, PROCESSOR_RELATIONSHIP ("EfficiencyClass
 * specifies the intrinsic tradeoff between performance and power ... A core with a higher
 * value ... has intrinsically greater performance and less efficiency"; Windows 10 and
 * later), GROUP_AFFINITY.
 *
 * The records have variable length: walk them by each record's Size, as sys_snapshot_win.c
 * does for the physical core count.
 */
#include "core/cpu_topology.h"

#include <windows.h>

#include <stddef.h> /* offsetof */
#include <string.h>

/* How many bits are set in a 64-bit mask: one logical processor per bit. */
static size_t bits(KAFFINITY m)
{
    size_t n = 0;
    while (m != 0) {
        m &= m - 1u; /* clears the lowest set bit */
        n++;
    }
    return n;
}

wp_status cpu_topology_read(arena *a, cpu_topology *out)
{
    DWORD len = 0, off;
    unsigned char *buf;
    size_t total = 0, k;
    WORD g;

    memset(out, 0, sizeof *out);
    if (GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) {
        out->error = GetLastError();
        return WP_ERR_IO;
    }
    buf = arena_alloc(a, len);
    if (buf == NULL) {
        return WP_ERR_NOMEM;
    }
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
        out->error = GetLastError();
        return WP_ERR_IO;
    }
    /* Two passes: count the logical processors, then fill the list. */
    for (k = 0; k < 2u; k++) {
        uint32_t core = 0;
        if (k == 1u) {
            out->lps = arena_alloc(a, (total > 0 ? total : 1u) * sizeof out->lps[0]);
            if (out->lps == NULL) {
                return WP_ERR_NOMEM;
            }
        }
        for (off = 0; off + offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor) <= len;) {
            const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *rec = (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *)(buf + off);
            if (rec->Size == 0 || off + rec->Size > len) {
                break; /* malformed: stop rather than read past the end */
            }
            if (rec->Relationship == RelationProcessorCore) {
                const PROCESSOR_RELATIONSHIP *p = &rec->Processor;
                for (g = 0; g < p->GroupCount; g++) {
                    KAFFINITY m = p->GroupMask[g].Mask;
                    uint32_t bit;
                    if (k == 0u) {
                        total += bits(m);
                        continue;
                    }
                    for (bit = 0; bit < 64u; bit++) {
                        if ((m >> bit) & 1u) {
                            cpu_lp *lp = &out->lps[out->count++];
                            lp->group = p->GroupMask[g].Group;
                            lp->number = bit;
                            lp->core = core;
                            lp->efficiency_class = p->EfficiencyClass;
                            lp->smt = (p->Flags & LTP_PC_SMT) != 0;
                            if (lp->efficiency_class > out->max_class) {
                                out->max_class = lp->efficiency_class;
                            }
                        }
                    }
                }
                core++;
            }
            off += rec->Size;
        }
        out->core_count = core;
    }
    cpu_topology_sort(out);
    return WP_OK;
}
