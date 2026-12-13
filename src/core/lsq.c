/*
 * lsq.c - see lsq.h.
 */
#include "core/lsq.h"

#include <string.h>

void lsq_init(lsq_fit *f)
{
    memset(f, 0, sizeof *f);
}

void lsq_add(lsq_fit *f, double t, double y)
{
    f->n += 1.0;
    f->t += t;
    f->y += y;
    f->tt += t * t;
    f->ty += t * y;
}

bool lsq_slope(const lsq_fit *f, double *slope)
{
    double den = f->n * f->tt - f->t * f->t;
    *slope = 0.0;
    if (f->n < 2.0 || !(den > 0.0)) {
        return false;
    }
    *slope = (f->n * f->ty - f->t * f->y) / den;
    return true;
}
