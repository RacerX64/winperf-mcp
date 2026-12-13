/*
 * timefmt.h - format a Windows FILETIME as ISO-8601 UTC, without calling Windows.
 *
 * A FILETIME counts 100-nanosecond ticks since 1601-01-01 00:00 UTC. Converting it to a
 * calendar date is plain arithmetic, so it lives here (pure, unit-tested in test_core.c)
 * rather than in the platform layer.
 */
#ifndef WP_CORE_TIMEFMT_H
#define WP_CORE_TIMEFMT_H

#include <stddef.h>
#include <stdint.h>

/* "2026-11-26T22:30:09.248Z" (24 characters + zero byte); `cap` should be at least 25. */
void wp_filetime_to_iso(uint64_t filetime_100ns, char *buf, size_t cap);

#endif
