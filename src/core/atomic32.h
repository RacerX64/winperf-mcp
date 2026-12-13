/*
 * atomic32.h - the two operations the event queue's indexes need (Phase 7, D18), the same on
 * MSVC and GCC, without <windows.h> so the queue stays a pure, testable module.
 *
 *   wp_load_acquire_u32(p)    read *p; later reads by this thread cannot move before it
 *   wp_store_release_u32(p,v) write v; earlier writes by this thread cannot move after it
 *   wp_fetch_or_u32(p,v)      *p |= v in one step; returns the old value (the SCM handler's flags)
 *   wp_exchange_u32(p,v)      *p = v in one step; returns the old value (taking the flags)
 *
 * Why it matters: one thread fills a slot and then advances an index; the other thread reads
 * the index and then the slot. Without these orderings the compiler or the processor could
 * let the reader see the new index before the slot's bytes, and read a half-written slot.
 *
 * MSVC: the Interlocked intrinsics (`_InterlockedOr` with 0 as the load, `_InterlockedExchange`
 * as the store), the family D18 already uses; each is a full barrier, more than needed but
 * cheap at a few hundred events a second. `long` is 32 bits on Windows. GCC/Clang: the
 * __atomic builtins with acquire and release.
 */
#ifndef WP_CORE_ATOMIC32_H
#define WP_CORE_ATOMIC32_H

#include <stdint.h>

#if defined(_MSC_VER)
#include <intrin.h>
#define WP_INLINE __inline /* MSVC's C spelling of `inline` */

static __inline uint32_t wp_load_acquire_u32(volatile uint32_t *p)
{
    return (uint32_t)_InterlockedOr((volatile long *)p, 0);
}

static __inline void wp_store_release_u32(volatile uint32_t *p, uint32_t v)
{
    (void)_InterlockedExchange((volatile long *)p, (long)v);
}

static __inline uint32_t wp_fetch_or_u32(volatile uint32_t *p, uint32_t v)
{
    return (uint32_t)_InterlockedOr((volatile long *)p, (long)v);
}

static __inline uint32_t wp_exchange_u32(volatile uint32_t *p, uint32_t v)
{
    return (uint32_t)_InterlockedExchange((volatile long *)p, (long)v);
}
#else
#define WP_INLINE inline
static inline uint32_t wp_load_acquire_u32(volatile uint32_t *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

static inline void wp_store_release_u32(volatile uint32_t *p, uint32_t v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}

static inline uint32_t wp_fetch_or_u32(volatile uint32_t *p, uint32_t v)
{
    return __atomic_fetch_or(p, v, __ATOMIC_ACQ_REL);
}

static inline uint32_t wp_exchange_u32(volatile uint32_t *p, uint32_t v)
{
    return __atomic_exchange_n(p, v, __ATOMIC_ACQ_REL);
}
#endif

#endif
