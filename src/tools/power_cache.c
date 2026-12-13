/*
 * power_cache.c - system_snapshot's power-on fields, kept between calls (power_cache.h; Phase 12
 * item 2). Pure: Windows is reached only through ops (tests/test_power_cache.c runs it on the fake).
 */
#include "tools/power_cache.h"

#include <string.h>

#include "tools/collector_ops.h"

static uint64_t gap(uint64_t a, uint64_t b)
{
    return a > b ? a - b : b - a;
}

/* Read the log and turn it into facts. False when the read failed (not to be kept). */
static wp_status read_facts(const collector_ops *ops, arena *a, uint64_t tick_ms, uint64_t boot_ft, power_facts *f,
                            bool *ok)
{
    pl_event *ev = arena_alloc(a, PL_MAX_EVENTS * sizeof *ev);
    pl_power_on *on = arena_alloc(a, PL_MAX_EVENTS * sizeof *on);
    pl_read_result res;
    const pl_power_on *last = NULL, *off = NULL;
    size_t first = 0, n;
    wp_status st;

    *ok = false;
    memset(f, 0, sizeof *f);
    if (ev == NULL || on == NULL) return WP_ERR_NOMEM;
    st = ops->power_read(tick_ms + 120000u, boot_ft, ev, PL_MAX_EVENTS, &res);
    if (st == WP_ERR_NOMEM) return st;
    if (st != WP_OK || res.error != 0u) {
        f->why_not = "the System log could not be read";
        f->win_error = res.error;
        return WP_OK; /* reported, not kept */
    }
    switch (pl_check(ev, res.count, boot_ft, res.log_oldest_ft, &first)) {
    case PL_CHECK_LOG_SHORT:
        f->why_not = "the System log does not reach back to the last full start";
        break;
    case PL_CHECK_NO_START:
        f->why_not = "the System log holds no full start at the boot time";
        break;
    default:
        n = pl_classify(ev + first, res.count - first, on, PL_MAX_EVENTS);
        pl_latest(on, n, &last, &off);
        f->known = true;
        if (last != NULL) {
            f->has_last = true;
            f->last_kind = last->kind;
            f->last_ft = last->utc_ft;
        }
        if (off != NULL) {
            f->has_off = true;
            f->off_kind = off->kind;
            f->off_ft = off->utc_ft;
        }
        break;
    }
    *ok = true;
    return WP_OK;
}

wp_status power_cache_get(power_cache *c, const collector_ops *ops, arena *a, power_facts *out)
{
    uint64_t tick_ms = 0, unbiased = 0, now_ft = 0, boot_ft, asleep_ms, unbiased_ms;
    bool same, need, ok = false;
    wp_status st;

    ops->power_clocks(&tick_ms, &unbiased, &now_ft);
    unbiased_ms = unbiased / 10000u;
    boot_ft = now_ft > tick_ms * 10000u ? now_ft - tick_ms * 10000u : 0u;
    asleep_ms = tick_ms > unbiased_ms ? tick_ms - unbiased_ms : 0u;

    same = c->valid && gap(boot_ft, c->boot_ft) <= PC_BOOT_MARGIN_100NS &&
           gap(asleep_ms, c->asleep_ms) <= PC_ASLEEP_THRESHOLD_MS;
    if (!same) {
        c->boot_ft = boot_ft;
        c->asleep_ms = asleep_ms;
        c->key_seen_ms = tick_ms;
        c->valid = false;
    }
    need = !c->valid || c->read_at_ms - c->key_seen_ms < PC_SETTLE_MS;
    if (need) {
        power_facts f;
        if ((st = read_facts(ops, a, tick_ms, boot_ft, &f, &ok)) != WP_OK) return st;
        c->reads++;
        if (ok) {
            c->kept = f;
            c->read_at_ms = tick_ms;
            c->valid = true;
        } else {
            c->valid = false; /* a failed read is not kept: the next call tries again */
            *out = f;
            out->running_s = unbiased / 10000000u;
            out->read_now = true;
            return WP_OK;
        }
    }
    *out = c->kept;
    out->running_s = unbiased / 10000000u;
    out->read_now = need;
    return WP_OK;
}
