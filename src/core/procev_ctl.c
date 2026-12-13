/*
 * procev_ctl.c - the process-event session's state machine (procev_ctl.h). Pure.
 * Tests: tests/test_procev_ctl.c (the owner's list of 2026-12-01: no-op reload, on-off-on,
 * repeated reloads, a reload with nothing changed in the registry, failures logged once).
 */
#include "core/procev_ctl.h"
#include "core/sched.h"

#include <string.h>

void procev_ctl_init(procev_ctl *c, uint64_t now_ms)
{
    memset(c, 0, sizeof *c);
    c->state = PEV_STATE_DISABLED;
    c->since_ms = now_ms;
}

static procev_marker enter(procev_ctl *c, uint8_t state, uint32_t error, uint8_t step, uint64_t now_ms)
{
    bool same = c->state == state && (state != PEV_STATE_FAILED || (c->error == error && c->failed_step == step));
    bool was_failed = c->state == PEV_STATE_FAILED && c->next_retry_ms != 0u;
    c->state = state;
    c->error = state == PEV_STATE_FAILED ? error : 0u;
    c->failed_step = state == PEV_STATE_FAILED ? step : 0u;
    /* Retries every 10 minutes from the first failure, on that grid (core/sched.h): a retry that
     * fails again does not push the next one later by the time the attempt took. */
    c->next_retry_ms = state != PEV_STATE_FAILED ? 0u
                       : was_failed ? sched_after(c->next_retry_ms, PROCEV_RETRY_MS, now_ms)
                                    : now_ms + PROCEV_RETRY_MS;
    if (same) {
        return PEV_MARK_NONE; /* a retry that failed the same way: logged once already */
    }
    c->since_ms = now_ms;
    c->changes++;
    return state == PEV_STATE_RUNNING ? PEV_MARK_ENABLED : state == PEV_STATE_DISABLED ? PEV_MARK_DISABLED : PEV_MARK_FAILED;
}

procev_action procev_ctl_reload(procev_ctl *c, bool switch_on, uint64_t now_ms, procev_marker *marker)
{
    *marker = PEV_MARK_NONE;
    c->reloads++;
    c->switch_on = switch_on;
    if (switch_on) {
        if (c->state == PEV_STATE_RUNNING) {
            c->reload_noops++;
            return PEV_ACT_NONE;
        }
        return PEV_ACT_START; /* disabled, or failed: a reload is also a request to try now */
    }
    if (c->state == PEV_STATE_RUNNING) {
        return PEV_ACT_STOP;
    }
    if (c->state == PEV_STATE_FAILED) {
        *marker = enter(c, PEV_STATE_DISABLED, 0u, 0u, now_ms); /* nothing runs: no stop needed */
        return PEV_ACT_NONE;
    }
    c->reload_noops++;
    return PEV_ACT_NONE;
}

procev_marker procev_ctl_started(procev_ctl *c, bool ok, uint32_t error, uint8_t step, uint64_t now_ms)
{
    if (ok) {
        return enter(c, PEV_STATE_RUNNING, 0u, 0u, now_ms);
    }
    return enter(c, PEV_STATE_FAILED, error, step, now_ms);
}

procev_marker procev_ctl_stopped(procev_ctl *c, uint64_t now_ms)
{
    return enter(c, PEV_STATE_DISABLED, 0u, 0u, now_ms);
}

procev_marker procev_ctl_lost(procev_ctl *c, uint32_t error, uint8_t step, uint64_t now_ms)
{
    if (c->state != PEV_STATE_RUNNING) {
        return PEV_MARK_NONE;
    }
    return enter(c, PEV_STATE_FAILED, error, step, now_ms);
}

procev_action procev_ctl_tick(procev_ctl *c, uint64_t now_ms)
{
    if (c->state == PEV_STATE_FAILED && c->switch_on && now_ms >= c->next_retry_ms) {
        return PEV_ACT_START;
    }
    return PEV_ACT_NONE;
}

uint64_t procev_since_utc(procev_since_stamp *s, const procev_ctl *c, uint64_t now_ms, uint64_t wall_100ns)
{
    if (!s->set || s->changes != c->changes) {
        uint64_t age_100ns = (now_ms > c->since_ms ? now_ms - c->since_ms : 0u) * 10000u; /* 1 ms = 10,000 x 100 ns */
        s->since_100ns = wall_100ns > age_100ns ? wall_100ns - age_100ns : 0u;
        s->changes = c->changes;
        s->set = true;
    }
    return s->since_100ns;
}

const char *procev_state_name(uint8_t state)
{
    switch (state) {
    case PEV_STATE_RUNNING:
        return "running";
    case PEV_STATE_FAILED:
        return "failed";
    default:
        return "disabled";
    }
}

const char *procev_step_name(uint8_t step)
{
    static const char *const names[] = {"", "StartTrace", "EnableTraceEx2", "OpenTrace", "the consumer thread",
                                        "ProcessTrace (ended while running)", "the session query (session gone)"};
    return step < sizeof names / sizeof names[0] ? names[step] : "";
}

bool procev_state_from_name(const char *s, size_t len, uint8_t *state)
{
    uint8_t k;
    for (k = PEV_STATE_DISABLED; k <= PEV_STATE_FAILED; k++) {
        const char *n = procev_state_name(k);
        if (strlen(n) == len && memcmp(n, s, len) == 0) {
            *state = k;
            return true;
        }
    }
    return false;
}
