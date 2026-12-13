/*
 * mem.h - how many bytes our own code holds from the C heap right now (Phase 7; owner,
 * 2026-12-01: to tell a leak of ours from heap fragmentation, FINDINGS 2f).
 *
 * Every byte our code takes from malloc goes through one of two places, and both count it:
 *   - arena.c, for each arena block (nearly everything: requests, snapshots, the ring);
 *   - wp_mem_calloc() below, for the few objects that live outside any arena (the service's
 *     runtime, the process-event session, the framer's buffer, two short-lived strings).
 * The lint test (tests/lint.cmake, rule 7) keeps it that way: malloc, calloc, realloc and free
 * may appear only in core/arena.c and core/mem.c.
 *
 * Not counted: what Windows and libraries allocate for themselves (PDH, the event log API,
 * a GPU vendor library, the C runtime's own buffers). Private bytes include those; the
 * difference between the two figures is theirs, plus the heap's own overhead.
 *
 * The count is shared by every thread, so it changes with one atomic add (an operation the
 * processor does in one indivisible step: two threads adding at the same moment never lose
 * either addition). Pure C, unit-tested (tests/test_mem.c).
 */
#ifndef WP_CORE_MEM_H
#define WP_CORE_MEM_H

#include <stddef.h>
#include <stdint.h>

/* Add or remove `bytes` from the count (arena.c calls these around malloc and free). */
void wp_mem_counted(size_t bytes);
void wp_mem_released(size_t bytes);

/* Bytes our code holds now. */
uint64_t wp_mem_held(void);

/*
 * calloc() and free() for objects outside any arena: zero-filled, counted. The size is kept
 * in a small header in front of the block, so wp_mem_free() needs only the pointer (as free()
 * does). wp_mem_free(NULL) does nothing. Never mix these with plain malloc/free.
 */
void *wp_mem_calloc(size_t count, size_t size);
void wp_mem_free(void *p);

#endif
