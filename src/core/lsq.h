/*
 * lsq.h - a least-squares straight line through readings, kept as five running sums, so a
 * slope can be had at any time without storing the readings. Used by the service's memory
 * growth check (DESIGN.md section 4: less than 256 KiB an hour once warm).
 *
 * Pass values relative to a first reading (hours since it, KiB above it). The slope's
 * formula subtracts two nearly equal sums, n*sum(ty) - sum(t)*sum(y); relative values keep
 * both small. Measured 2026-11-30 (tests/test_lsq.c and the Phase 6 notes): a week of
 * 10-minute readings is fitted correctly even from raw FILETIME ticks and bytes, with about
 * six significant digits left; relative values leave about fifteen.
 *
 * Pure C, unit-tested (tests/test_lsq.c).
 */
#ifndef WP_CORE_LSQ_H
#define WP_CORE_LSQ_H

#include <stdbool.h>

typedef struct lsq_fit {
    double n;   /* readings */
    double t;   /* sum of t */
    double y;   /* sum of y */
    double tt;  /* sum of t*t */
    double ty;  /* sum of t*y */
} lsq_fit;

void lsq_init(lsq_fit *f);
void lsq_add(lsq_fit *f, double t, double y);

/* The slope (y units per t unit). False with fewer than two readings, or when every reading
 * has the same t (no line through them is defined); *slope is then 0. */
bool lsq_slope(const lsq_fit *f, double *slope);

#endif
