/*
 * svc_history_win.c - see svc_history.h. Linked only into the exe (wp_svc_win): it takes
 * real readings through sampler_sys_win.c and proc_snapshot_win.c. What it does with them
 * is decided by hist_sampler.c and hist_budget.c, which the tests cover.
 */
#include "svc/svc_history.h"

#include <math.h>   /* sqrt */
#include <stdio.h>  /* snprintf */
#include <string.h>

#include "core/mem.h"
#include "core/platform.h"
#include "core/proc_snapshot.h"
#include "core/sampler_sys.h"
#include "core/sched.h"
#include "core/timefmt.h"
#include "svc/svc_heaps.h"

/* Cycles counted per microsecond of a busy loop on this thread (Learn: do not assume a
 * rate; COLLECTOR_NOTES 18). */
static double calibrate(void)
{
    uint64_t s = platform_steady_us();
    uint64_t c = sampler_thread_cycles();
    uint64_t e;
    do {
        e = platform_steady_us();
    } while (e - s < SVC_HIST_CALIBRATE_US);
    return (double)(sampler_thread_cycles() - c) / (double)(e - s);
}

void svc_history_start(svc_history *h, wp_log *log)
{
    sampler_sys first;
    uint64_t now;

    memset(h, 0, sizeof *h);
    arena_init(&h->ring_arena, SVC_HIST_RING_CAP);
    arena_init(&h->snaps[0], SVC_HIST_SNAP_CAP);
    arena_init(&h->snaps[1], SVC_HIST_SNAP_CAP);
    arena_init(&h->scratch, SVC_HIST_SCRATCH_CAP);
    if (sampler_sys_take(&first) != WP_OK) {
        log_msg(log, LOG_ERROR, "history: the first system reading failed; no history");
        return;
    }
    if (hist_ring_init(&h->ring, &h->ring_arena, first.qpc_frequency) != WP_OK) {
        log_msg(log, LOG_ERROR, "history: the ring does not fit its %u-byte cap; no history",
                (unsigned)SVC_HIST_RING_CAP);
        return;
    }
    h->cycles_per_us = calibrate();
    if (h->cycles_per_us <= 0.0) {
        log_msg(log, LOG_ERROR, "history: the thread cycle counter reads nothing; no history");
        return;
    }
    hist_sampler_init(&h->sampler, &h->ring);
    now = platform_steady_us();
    hist_budget_init(&h->budget, now);
    h->next_sys_us = now;
    h->next_proc_us = now;
    h->log_from_us = now;
    h->log_due_us = now + SVC_HIST_LOG_US;
    h->log_process_cpu_us = platform_process_cpu_us();
    h->total_from_us = now;
    h->total_process_cpu_us = h->log_process_cpu_us;
    mem_check_init(&h->mem, now);
    h->own_low = UINT64_MAX;
    h->ready = true;
    log_msg(log, LOG_INFO, "history: started; %.1f cycles/us (measured over %u ms), ring %zu bytes, "
            "system every 1 s, processes every %u s", h->cycles_per_us, SVC_HIST_CALIBRATE_US / 1000u,
            hist_ring_bytes(&h->ring), (unsigned)hist_budget_interval_s(&h->budget));
}

static double cost_us(const svc_history *h, uint64_t c0, uint64_t c1)
{
    return (double)(c1 - c0) / h->cycles_per_us;
}

/* One process snapshot into the arena not holding the previous one. */
static void take_snapshot(svc_history *h, wp_log *log)
{
    arena *mine = &h->snaps[h->snap_next];
    proc_snapshot snap;
    uint32_t interval = hist_budget_interval_s(&h->budget);
    uint64_t c0 = sampler_thread_cycles(), c1;
    wp_status st;

    arena_free(mine); /* the snapshot from two process ticks ago */
    st = proc_snapshot_take(mine, &snap);
    if (st == WP_OK) {
        st = hist_sampler_procs(&h->sampler, &snap, interval, &h->scratch);
    }
    arena_free(&h->scratch);
    c1 = sampler_thread_cycles();
    if (st != WP_OK) {
        /* The previous snapshot stays the baseline: hist_sampler keeps it, and it lives in
         * the other arena, which was not touched. A later delta spans the missed one. */
        h->log_failures++;
        log_msg(log, LOG_WARN, "history: process snapshot failed (%s)", wp_status_name(st));
        return;
    }
    h->snap_next ^= 1u; /* `^=` with 1 flips 0 <-> 1: the arenas take turns */
    hist_budget_add(&h->budget, platform_steady_us(), true, cost_us(h, c0, c1));
    h->log_sampler_us += cost_us(h, c0, c1);
    h->total_sampler_us += cost_us(h, c0, c1);
    h->log_snapshots++;
}

/*
 * Every 10 minutes: what the sampler cost by cycles, beside GetProcessTimes for the whole
 * process (tool calls included) as the cross-check (design 8.3).
 *
 * The cross-check is judged since start, not per 10 minutes, and with a noise allowance.
 * GetProcessTimes charges CPU in clock ticks of 15.625 ms, so ten minutes of sampler work
 * (about 0.5 s) is only about 30 ticks, and their count varies by roughly the square root of
 * that (about 18 %): one 10-minute window read 0.0729 % against the sampler's 0.0819 % on
 * 2026-11-29 with nothing wrong. Over hours the count grows and the allowance shrinks. WARN
 * only if the sampler alone exceeds the whole process by more than three standard
 * deviations of the tick count: then the measured cycle rate is wrong.
 */
#define TICK_US 15625.0

/* The memory clause (DESIGN.md section 4, core/mem_check.h): private bytes beside our own
 * allocations, the alarm that applies, and the growth slope over quiet windows only. */
static bool memory_clause(svc_history *h, uint64_t now, uint32_t calls, bool vendor_loaded, char *buf, size_t cap)
{
    uint64_t priv = platform_process_private_bytes();
    uint64_t own = wp_mem_held();
    uint32_t window_calls = calls - h->mem.last_calls;
    char growth[200], heaps_text[320];
    mem_verdict v;
    svc_heaps hp;

    mem_check_reading(&h->mem, now, priv, calls, vendor_loaded, &v);
    if (!v.warm) {
        (void)snprintf(growth, sizeof growth, "growth check from 90 minutes after start");
    } else if (!v.judged) {
        (void)snprintf(growth, sizeof growth, "growth not judged yet (%.0f quiet readings in %u runs; 6 needed)",
                       v.readings, (unsigned)v.runs);
    } else {
        (void)snprintf(growth, sizeof growth, "growth %+.0f KiB an hour over %.0f quiet readings in %u runs%s",
                       v.kib_per_hour, v.readings, (unsigned)v.runs,
                       v.growing ? ", GROWING beyond 256 KiB an hour" : "");
    }
    /* Every heap in the process (svc_heaps.h): allocated against committed tells fragmentation
     * from a library holding more; private bytes minus committed is memory outside heaps. */
    svc_heaps_read(&hp);
    if (!hp.available) {
        (void)snprintf(heaps_text, sizeof heaps_text, "heaps: HeapSummary not available on this Windows");
    } else {
        (void)snprintf(heaps_text, sizeof heaps_text,
                       "heaps %u of %u read%s: allocated %llu, committed %llu (default heap %llu / %llu; "
                       "largest other %llu / %llu); outside heaps %lld",
                       (unsigned)hp.read, (unsigned)hp.count, hp.truncated ? " (list truncated)" : "",
                       (unsigned long long)hp.allocated, (unsigned long long)hp.committed,
                       (unsigned long long)hp.default_allocated, (unsigned long long)hp.default_committed,
                       (unsigned long long)hp.largest_other_allocated, /* not the heap's address: no pointer in a log (D23) */
                       (unsigned long long)hp.largest_other_committed,
                       (long long)priv - (long long)hp.committed);
    }
    (void)snprintf(buf, cap,
                   "private bytes %llu, ours %llu now and %llu lowest this window; %s; %u calls this window; "
                   "alarm %llu MiB (%s)%s; %s",
                   (unsigned long long)priv, (unsigned long long)own,
                   (unsigned long long)(h->own_low == UINT64_MAX ? own : h->own_low), heaps_text,
                   (unsigned)window_calls, (unsigned long long)(v.alarm_bytes / (1024u * 1024u)),
                   v.vendor_loaded ? "a GPU vendor library is loaded" : "no GPU vendor library loaded",
                   v.over ? ", OVER the alarm" : "", growth);
    h->own_low = UINT64_MAX;
    return v.over || v.growing;
}

static void budget_line(svc_history *h, wp_log *log, uint64_t now, svc_procev *pev, uint32_t calls,
                        bool vendor_loaded)
{
    uint64_t cpu = platform_process_cpu_us();
    double span_s = (double)(now - h->log_from_us) / 1e6;
    double total_s = (double)(now - h->total_from_us) / 1e6;
    double total_cpu_us = (double)(cpu - h->total_process_cpu_us);
    double sampler_pct = span_s > 0.0 ? h->log_sampler_us / span_s / 1e4 : 0.0;
    double process_pct = span_s > 0.0 ? (double)(cpu - h->log_process_cpu_us) / span_s / 1e4 : 0.0;
    double total_sampler_pct = total_s > 0.0 ? h->total_sampler_us / total_s / 1e4 : 0.0;
    double total_process_pct = total_s > 0.0 ? total_cpu_us / total_s / 1e4 : 0.0;
    double allowance_us = 3.0 * sqrt(total_cpu_us / TICK_US + 1.0) * TICK_US;
    bool suspicious = h->total_sampler_us > total_cpu_us + allowance_us;
    bool memory_warn;
    char predicted[112], memory[800], events[768]; /* events: the clause measured 343 chars, plus up to about 250 for liveness */

    if (h->budget.predicted_pct < 0.0) {
        (void)snprintf(predicted, sizeof predicted, "first evaluated 30 minutes after start");
    } else {
        (void)snprintf(predicted, sizeof predicted, "predicted %.4f %% (process events %.4f %% of it)%s",
                       h->budget.predicted_pct, hist_budget_events_pct(&h->budget, now),
                       h->budget.over_budget ? ", OVER BUDGET at the longest interval" : "");
    }
    if (pev != NULL) {
        svc_procev_describe(pev, span_s, events, sizeof events);
    } else {
        events[0] = '\0';
    }
    memory_warn = memory_clause(h, now, calls, vendor_loaded, memory, sizeof memory);
    log_msg(log, suspicious || memory_warn ? LOG_WARN : LOG_INFO,
            "history budget: %.4f %% of one core by cycles over %.0f s (%u system readings, %u snapshots, "
            "%u failed), whole process %.4f %% by GetProcessTimes; since start (%.0f s): %.4f %% by cycles, "
            "whole process %.4f %%%s; process interval %u s, %s; events dropped %llu, ring rows overwritten %llu; "
            "%s%s%s",
            sampler_pct, span_s, (unsigned)h->log_sys_ticks, (unsigned)h->log_snapshots, (unsigned)h->log_failures,
            process_pct, total_s, total_sampler_pct, total_process_pct,
            suspicious ? " (LOWER than the sampler alone, beyond tick noise: the cycle rate may be wrong)" : "",
            (unsigned)hist_budget_interval_s(&h->budget), predicted,
            (unsigned long long)h->sampler.events_dropped,
            (unsigned long long)(h->ring.sys.overwritten + h->ring.proc.overwritten + h->ring.events.overwritten),
            memory, events[0] != '\0' ? "; " : "", events);
    h->log_from_us = now; /* the next line's span is measured from here; its due time is on the grid */
    h->log_process_cpu_us = cpu;
    h->log_sampler_us = 0.0;
    h->log_sys_ticks = 0;
    h->log_snapshots = 0;
    h->log_failures = 0;
}

/* A LOSS period opened or closed since the last tick: one line each (DISABLED and FAILED are
 * logged by svc_procev already). */
static void log_loss_periods(svc_history *h, wp_log *log)
{
    const hist_slots *ps = &h->ring.pev;
    const hist_pev_period *p = hist_slots_last(ps);
    uint64_t newest = ps->overwritten + ps->count; /* periods ever opened */
    bool open;
    if (p == NULL || (newest == h->pev_seen && h->pev_seen_open == (p->to_qpc == 0u))) {
        return;
    }
    open = p->to_qpc == 0u;
    if (p->kind == (uint8_t)HIST_PEV_LOSS) {
        if (newest != h->pev_seen && open) {
            log_msg(log, LOG_WARN, "process events: events lost (%s%s%s%s%s%s, at least %lu); history uses snapshots for this period",
                    p->why & HIST_LOSS_NOTICE ? "ETW lost notice " : "", p->why & HIST_LOSS_QUEUE ? "queue full " : "",
                    p->why & HIST_LOSS_UNSUPPORTED ? "unread version " : "", p->why & HIST_LOSS_MALFORMED ? "malformed " : "",
                    p->why & HIST_LOSS_COUNTER ? "session counter " : "", p->why & HIST_LOSS_SNAPSHOT ? "snapshot saw a start " : "",
                    (unsigned long)p->count);
        } else if (!open) {
            log_msg(log, LOG_INFO, "process events: complete again after %.0f s of loss (%lu lost at least)",
                    (double)(p->to_qpc - p->from_qpc) / (double)h->ring.qpc_frequency, (unsigned long)p->count);
        }
    }
    h->pev_seen = newest;
    h->pev_seen_open = open;
}

/* The start a failed cross-check found missing (owner, 2026-12-03), named once; and named again
 * if it then arrives from ETW, which makes it late, not lost. */
static void log_miss(svc_history *h, wp_log *log)
{
    const hist_etw_miss *m = &h->sampler.miss;
    char started[40];
    if (m->seq == 0u) return;
    if (m->seq != h->miss_logged) {
        double age = m->check_wall_100ns > m->create_100ns ? (double)(m->check_wall_100ns - m->create_100ns) / 1e7 : 0.0;
        wp_filetime_to_iso(m->create_100ns, started, sizeof started);
        log_msg(log, LOG_WARN, "process events: the snapshot found no start from the session for pid %lu %s, started %s "
                "(%.1f s before the check)%s", (unsigned long)m->pid, m->name[0] != '\0' ? m->name : "(exited before the check)",
                started, age, m->missing > 1u ? "; the first of several" : "");
        h->miss_logged = m->seq;
    }
    if (m->arrived_seq == m->seq && m->arrived_seq != h->miss_arrival_logged) {
        log_msg(log, LOG_INFO, "process events: the start of pid %lu %s arrived from the session after the check: late, "
                "not lost", (unsigned long)m->pid, m->name[0] != '\0' ? m->name : "(exited)");
        h->miss_arrival_logged = m->arrived_seq;
    }
}

/* Issue #29: a stop delivered before its start (joined, not lost), and a cross-check held back
 * after a wake. One line per tick at most, with the totals since the service started. */
static void log_order_and_wake(svc_history *h, wp_log *log)
{
    const hist_sampler *s = &h->sampler;
    if (s->reorder.count != h->reorder_logged) {
        log_msg(log, LOG_INFO, "process events: a stop arrived before its start (pid %lu %s; %llu since start); "
                "the two were joined", (unsigned long)s->reorder.pid, s->reorder.name,
                (unsigned long long)s->reorder.count);
        h->reorder_logged = s->reorder.count;
    }
    if (s->wake_deferred != h->wake_logged) {
        log_msg(log, LOG_INFO, "process events: after a wake, the cross-check waits for the next snapshot "
                "(%llu since start)", (unsigned long long)s->wake_deferred);
        h->wake_logged = s->wake_deferred;
    }
}

void svc_history_tick(svc_history *h, wp_log *log, svc_procev *pev, uint32_t calls, bool vendor_loaded)
{
    uint64_t now;
    if (!h->ready) {
        return;
    }
    /* Every schedule here counts from its previous due time and, after a stall or a sleep, runs
     * once and goes to the next point of its grid (core/sched.h; Phase 6 measured 595 readings
     * and 56-58 snapshots in 600 s when they counted from the late moment). */
    now = platform_steady_us();
    if (!sched_take(&h->next_sys_us, 1000000u, now)) {
        return;
    }
    {
        sampler_sys ss;
        uint64_t c0 = sampler_thread_cycles(), c1;
        wp_status st = sampler_sys_take(&ss);
        if (st == WP_OK) {
            hist_sampler_sys(&h->sampler, &ss);
        }
        c1 = sampler_thread_cycles();
        if (wp_mem_held() < h->own_low) {
            h->own_low = wp_mem_held();
        }
        if (st == WP_OK) {
            hist_budget_add(&h->budget, now, false, cost_us(h, c0, c1));
            h->log_sampler_us += cost_us(h, c0, c1);
            h->total_sampler_us += cost_us(h, c0, c1);
            h->log_sys_ticks++;
        } else {
            h->log_failures++;
        }
    }
    if (sched_take(&h->next_proc_us, (uint64_t)hist_budget_interval_s(&h->budget) * 1000000u, now)) {
        take_snapshot(h, log);
    }
    log_loss_periods(h, log);
    log_miss(h, log);
    log_order_and_wake(h, log);
    if (hist_budget_evaluate(&h->budget, now)) {
        log_msg(log, LOG_INFO, "history: process interval now %u s (predicted %.4f %% of one core%s)",
                (unsigned)hist_budget_interval_s(&h->budget), h->budget.predicted_pct,
                h->budget.over_budget ? ", over budget at the longest interval" : "");
    }
    if (sched_take(&h->log_due_us, SVC_HIST_LOG_US, now)) {
        budget_line(h, log, now, pev, calls, vendor_loaded);
    }
}

uint32_t svc_history_wait_ms(const svc_history *h, uint32_t cap)
{
    uint64_t now, ms;
    if (!h->ready) {
        return cap;
    }
    now = platform_steady_us();
    if (now >= h->next_sys_us) {
        return 0;
    }
    ms = (h->next_sys_us - now + 999u) / 1000u;
    return ms < cap ? (uint32_t)ms : cap;
}

void svc_history_break(svc_history *h, hist_gap_reason reason)
{
    if (h->ready) {
        hist_sampler_break(&h->sampler, reason);
    }
}

void svc_history_power(svc_history *h, bool suspending)
{
    if (!h->ready) {
        return;
    }
    if (suspending) {
        hist_sampler_suspending(&h->sampler);
    } else {
        hist_sampler_resumed(&h->sampler);
    }
}

const tool_history_view *svc_history_view(svc_history *h)
{
    if (!h->ready) {
        return NULL;
    }
    h->view.ring = &h->ring;
    h->view.budget = &h->budget;
    h->view.events_dropped = &h->sampler.events_dropped;
    h->view.now = sampler_now;
    return &h->view;
}

void svc_history_close(svc_history *h)
{
    h->ready = false;
    arena_free(&h->ring_arena);
    arena_free(&h->snaps[0]);
    arena_free(&h->snaps[1]);
    arena_free(&h->scratch);
}
