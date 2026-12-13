/*
 * svc_heaps.h - every heap in the service's process, summed, for the 10-minute log line
 * (Phase 7; owner, 2026-12-01: to tell heap fragmentation from a library holding more memory,
 * COLLECTOR_NOTES 22).
 *
 * A Windows "heap" is a pool the process allocates small blocks from. Every process has a
 * default one (the C runtime's malloc uses it, so our arenas live there); a library may create
 * more of its own. For each heap Windows reports (HeapSummary, Microsoft Learn):
 *   allocated  the size of the allocated memory: blocks handed out and not yet freed;
 *   committed  the size of the committed memory: what the heap holds from the system.
 * Committed rising while allocated stays flat is fragmentation (free space the heap keeps);
 * allocated rising is someone holding more. Private bytes minus all heaps' committed is memory
 * outside any heap (a library's own VirtualAlloc, mapped images' private pages, thread stacks).
 *
 * Learn says GetProcessHeaps is "primarily useful for debugging": another part of the process
 * may destroy one of its heaps after the list is taken. The read is once per 10 minutes, and a
 * heap that fails is counted, not trusted; see svc_heaps_win.c.
 */
#ifndef WP_SVC_HEAPS_H
#define WP_SVC_HEAPS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct svc_heaps {
    bool available;              /* HeapSummary exists (Windows 10 build 20348 and later) */
    uint32_t count;              /* heaps listed */
    uint32_t read;               /* heaps summarised; count - read failed or were not read */
    bool truncated;              /* more heaps than the list holds (SVC_HEAPS_MAX) */
    uint64_t allocated;          /* summed over the heaps read */
    uint64_t committed;
    uint64_t default_allocated;  /* the default heap (GetProcessHeap): malloc's, ours included */
    uint64_t default_committed;
    uintptr_t largest_other;     /* the other heap with the most committed, by handle value */
    uint64_t largest_other_allocated;
    uint64_t largest_other_committed;
} svc_heaps;

#define SVC_HEAPS_MAX 128u

void svc_heaps_read(svc_heaps *out);

#endif
