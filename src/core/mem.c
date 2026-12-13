/*
 * mem.c - see mem.h.
 */
#include "core/mem.h"

#include <stdlib.h>

/* The count. `volatile` tells the compiler that other threads change it, so every read goes
 * to memory; the atomic add below makes each change whole. */
static volatile int64_t held;

#if defined(_MSC_VER)
#include <intrin.h>
/* _InterlockedExchangeAdd64: MSVC's 64-bit atomic add (`__int64` is its 64-bit integer). */
static void add(int64_t delta)
{
    (void)_InterlockedExchangeAdd64((volatile __int64 *)&held, (__int64)delta);
}
static int64_t load(void)
{
    return (int64_t)_InterlockedExchangeAdd64((volatile __int64 *)&held, 0);
}
#else
static void add(int64_t delta)
{
    (void)__atomic_fetch_add(&held, delta, __ATOMIC_RELAXED);
}
static int64_t load(void)
{
    return __atomic_load_n(&held, __ATOMIC_RELAXED);
}
#endif

void wp_mem_counted(size_t bytes)
{
    add((int64_t)bytes);
}

void wp_mem_released(size_t bytes)
{
    add(-(int64_t)bytes);
}

uint64_t wp_mem_held(void)
{
    int64_t v = load();
    return v > 0 ? (uint64_t)v : 0u;
}

/* The header in front of each wp_mem_calloc block: the size asked for, padded to 16 bytes so
 * the caller's part stays aligned for any type (as malloc's is on x64). */
#define MEM_HEADER 16u

void *wp_mem_calloc(size_t count, size_t size)
{
    unsigned char *b;
    size_t bytes;
    if (size != 0 && count > (SIZE_MAX - MEM_HEADER) / size) {
        return NULL; /* count * size + header would not fit in a size_t */
    }
    bytes = count * size;
    b = calloc(1, bytes + MEM_HEADER);
    if (b == NULL) {
        return NULL;
    }
    *(size_t *)b = bytes; /* the first bytes of the header hold the size */
    wp_mem_counted(bytes + MEM_HEADER);
    return b + MEM_HEADER;
}

void wp_mem_free(void *p)
{
    unsigned char *b;
    if (p == NULL) {
        return;
    }
    b = (unsigned char *)p - MEM_HEADER; /* back to the start of the header */
    wp_mem_released(*(size_t *)b + MEM_HEADER);
    free(b);
}
