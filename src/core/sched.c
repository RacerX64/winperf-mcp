/*
 * sched.c - periodic due times counted from the previous due time (sched.h).
 */
#include "core/sched.h"

uint64_t sched_after(uint64_t due, uint64_t period, uint64_t now)
{
    uint64_t steps;
    if (period == 0u) {
        return now + 1u; /* a caller bug; never loop or divide by zero */
    }
    if (now < due) {
        return due;
    }
    /* How many whole periods have passed since `due`, plus the one we are in. Integer division
     * rounds down, so this lands on the first grid point strictly after `now`. */
    steps = (now - due) / period + 1u;
    return due + steps * period;
}

bool sched_take(uint64_t *due, uint64_t period, uint64_t now)
{
    if (now < *due) {
        return false;
    }
    *due = sched_after(*due, period, now);
    return true;
}
