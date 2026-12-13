/*
 * mem_check.c - see mem_check.h.
 */
#include "core/mem_check.h"

#include <string.h>

void mem_check_init(mem_check *m, uint64_t start_us)
{
    memset(m, 0, sizeof *m);
    m->start_us = start_us;
    lsq_init(&m->run);
}

/* A run's centred sums from its five running sums: S_tt = sum t^2 - (sum t)^2 / n, and
 * S_ty = sum ty - sum t * sum y / n. */
static void centred(const lsq_fit *f, double *tt, double *ty)
{
    *tt = 0.0;
    *ty = 0.0;
    if (f->n >= 2.0) {
        *tt = f->tt - f->t * f->t / f->n;
        *ty = f->ty - f->t * f->y / f->n;
    }
}

/* A call ran: the current run ends. Runs of one reading carry no slope and are dropped. */
static void end_run(mem_check *m)
{
    double tt, ty;
    if (m->run.n >= 2.0) {
        centred(&m->run, &tt, &ty);
        m->pooled_tt += tt;
        m->pooled_ty += ty;
        m->pooled_n += m->run.n;
        m->runs++;
    }
    lsq_init(&m->run);
}

void mem_check_reading(mem_check *m, uint64_t now_us, uint64_t private_bytes, uint32_t calls,
                       bool vendor_loaded, mem_verdict *out)
{
    double tt, ty;
    memset(out, 0, sizeof *out);
    out->vendor_loaded = vendor_loaded;
    out->alarm_bytes = vendor_loaded ? MEM_ALARM_VENDOR_BYTES : MEM_ALARM_BYTES;
    out->over = private_bytes > out->alarm_bytes;
    out->quiet = calls == m->last_calls;
    m->last_calls = calls;

    if (!m->warm && now_us - m->start_us >= MEM_WARM_US) {
        m->warm = true;
        m->warm_bytes = private_bytes;
        m->warm_at_us = now_us;
    }
    out->warm = m->warm;
    if (!m->warm) {
        return;
    }
    if (out->quiet) {
        /* Relative values (hours since warm-up, KiB above the warm-up reading) keep the sums
         * small: core/lsq.h. */
        lsq_add(&m->run, (double)(now_us - m->warm_at_us) / 3.6e9,
                ((double)private_bytes - (double)m->warm_bytes) / 1024.0);
    } else {
        end_run(m);
    }

    centred(&m->run, &tt, &ty);
    tt += m->pooled_tt;
    ty += m->pooled_ty;
    out->readings = m->pooled_n + (m->run.n >= 2.0 ? m->run.n : 0.0);
    out->runs = m->runs + (m->run.n >= 2.0 ? 1u : 0u);
    out->judged = out->readings >= MEM_GROWTH_MIN_READINGS && tt > 0.0;
    if (out->judged) {
        out->kib_per_hour = ty / tt;
        out->growing = out->kib_per_hour > MEM_GROWTH_MAX_KIB_PER_HOUR;
    }
}
