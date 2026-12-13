/*
 * test_procev_ctl.c - the process-event switch's state machine (src/core/procev_ctl.h), against the
 * owner's list of 2026-12-01: a reload with the value unchanged is a no-op; on, off, on; repeated
 * reloads in quick succession; a reload sent by anyone (it can change the state only through the
 * registry value); each change of state reported once.
 *
 * The Windows parts (the control code reaching the service, the ring kept across off and on, the
 * unelevated sender) are tested on the PC (build\p7-design.md section 12, item 5).
 */
#include "core/procev_ctl.h"
#include "support/check.h"

#define STEP_START 1u

static void test_noop_and_on_off_on(void)
{
    procev_ctl c;
    procev_marker m;
    procev_ctl_init(&c, 0);
    CHECK(c.state == PEV_STATE_DISABLED);

    /* the service's first read finds the switch off: nothing to do, nothing to log */
    CHECK(procev_ctl_reload(&c, false, 10, &m) == PEV_ACT_NONE && m == PEV_MARK_NONE);
    CHECK(c.reloads == 1u && c.reload_noops == 1u);

    /* on */
    CHECK(procev_ctl_reload(&c, true, 20, &m) == PEV_ACT_START && m == PEV_MARK_NONE);
    CHECK(procev_ctl_started(&c, true, 0, 0, 25) == PEV_MARK_ENABLED);
    CHECK(c.state == PEV_STATE_RUNNING && c.since_ms == 25u);

    /* a reload with the value unchanged: a no-op, whoever sent it */
    CHECK(procev_ctl_reload(&c, true, 30, &m) == PEV_ACT_NONE && m == PEV_MARK_NONE);
    CHECK(c.state == PEV_STATE_RUNNING && c.reload_noops == 2u && c.since_ms == 25u);

    /* off */
    CHECK(procev_ctl_reload(&c, false, 40, &m) == PEV_ACT_STOP && m == PEV_MARK_NONE);
    CHECK(procev_ctl_stopped(&c, 45) == PEV_MARK_DISABLED);
    CHECK(c.state == PEV_STATE_DISABLED);
    CHECK(procev_ctl_reload(&c, false, 50, &m) == PEV_ACT_NONE && m == PEV_MARK_NONE);

    /* on again */
    CHECK(procev_ctl_reload(&c, true, 60, &m) == PEV_ACT_START);
    CHECK(procev_ctl_started(&c, true, 0, 0, 61) == PEV_MARK_ENABLED);
    CHECK(c.state == PEV_STATE_RUNNING && c.reloads == 6u && c.reload_noops == 3u);
}

static void test_repeated_reloads(void)
{
    procev_ctl c;
    procev_marker m;
    int i, starts = 0;
    procev_ctl_init(&c, 0);
    CHECK(procev_ctl_reload(&c, true, 1, &m) == PEV_ACT_START);
    CHECK(procev_ctl_started(&c, true, 0, 0, 2) == PEV_MARK_ENABLED);
    for (i = 0; i < 1000; i++) {
        if (procev_ctl_reload(&c, true, 3, &m) != PEV_ACT_NONE || m != PEV_MARK_NONE) starts++;
    }
    CHECK(starts == 0 && c.state == PEV_STATE_RUNNING && c.reload_noops == 1000u);
}

static void test_failure_logged_once_and_retried(void)
{
    procev_ctl c;
    procev_marker m;
    procev_ctl_init(&c, 0);
    CHECK(procev_ctl_reload(&c, true, 100, &m) == PEV_ACT_START);
    CHECK(procev_ctl_started(&c, false, 5u, STEP_START, 101) == PEV_MARK_FAILED);
    CHECK(c.state == PEV_STATE_FAILED && c.error == 5u && c.failed_step == STEP_START);
    CHECK(c.next_retry_ms == 101u + PROCEV_RETRY_MS);

    CHECK(procev_ctl_tick(&c, 102) == PEV_ACT_NONE);
    CHECK(procev_ctl_tick(&c, 101u + PROCEV_RETRY_MS) == PEV_ACT_START);
    /* the same failure again: no second marker, no second log line */
    CHECK(procev_ctl_started(&c, false, 5u, STEP_START, 200000) == PEV_MARK_NONE);
    CHECK(c.since_ms == 101u);
    CHECK(c.next_retry_ms == 101u + PROCEV_RETRY_MS); /* a failure before the due time moves nothing */
    /* the retry at its due time fails again 40 ms later: the next is one period on, not 40 ms more */
    CHECK(procev_ctl_started(&c, false, 5u, STEP_START, 101u + PROCEV_RETRY_MS + 40u) == PEV_MARK_NONE);
    CHECK(c.next_retry_ms == 101u + 2u * PROCEV_RETRY_MS);
    /* a different error is a change of state: reported */
    CHECK(procev_ctl_started(&c, false, 1450u, STEP_START, 300000) == PEV_MARK_FAILED);
    /* a reload while failing is a request to try now */
    CHECK(procev_ctl_reload(&c, true, 300001, &m) == PEV_ACT_START);
    CHECK(procev_ctl_started(&c, true, 0, 0, 300002) == PEV_MARK_ENABLED);

    /* switched off while failing: no stop to make, the period is labelled disabled */
    procev_ctl_init(&c, 0);
    (void)procev_ctl_reload(&c, true, 1, &m);
    (void)procev_ctl_started(&c, false, 5u, STEP_START, 2);
    CHECK(procev_ctl_reload(&c, false, 3, &m) == PEV_ACT_NONE && m == PEV_MARK_DISABLED);
    CHECK(c.state == PEV_STATE_DISABLED && c.error == 0u);
    CHECK(procev_ctl_tick(&c, 10u * PROCEV_RETRY_MS) == PEV_ACT_NONE); /* no retry when off */
}

static void test_lost_session(void)
{
    procev_ctl c;
    procev_marker m;
    procev_ctl_init(&c, 0);
    CHECK(procev_ctl_lost(&c, 4201u, 2, 1) == PEV_MARK_NONE); /* not running: nothing to lose */
    (void)procev_ctl_reload(&c, true, 1, &m);
    (void)procev_ctl_started(&c, true, 0, 0, 2);
    CHECK(procev_ctl_lost(&c, 4201u, 2, 3) == PEV_MARK_FAILED);
    CHECK(procev_ctl_tick(&c, 3u + PROCEV_RETRY_MS) == PEV_ACT_START);
}

/* P4-2 (owner, 2026-12-03): the wall-clock start is recorded once per state. Identical across two
 * greetings, and across a simulated correction of the wall clock; new when the state changes. */
#define W0 134000000000000000ull /* a FILETIME in 2025: any large value */
#define MS 10000ull              /* one millisecond in 100 ns units */
static void test_since_recorded_once(void)
{
    procev_ctl c;
    procev_since_stamp s = {0};
    procev_marker m;
    uint64_t first;
    procev_ctl_init(&c, 0);
    (void)procev_ctl_reload(&c, true, 900, &m);
    CHECK(procev_ctl_started(&c, true, 0, 0, 1000) == PEV_MARK_ENABLED);

    /* recorded at the first call: the wall clock now, less the state's age (500 ms) */
    first = procev_since_utc(&s, &c, 1500, W0);
    CHECK(first == W0 - 500u * MS);

    /* two greetings later, the two clocks having drifted 7 ms apart: the same value */
    CHECK(procev_since_utc(&s, &c, 2000, W0 + 507u * MS) == first);
    CHECK(procev_since_utc(&s, &c, 2016, W0 + 509u * MS) == first);

    /* the wall clock corrected by +4.5 s (a wake), then by -0.7 s: still the same value */
    CHECK(procev_since_utc(&s, &c, 60000, W0 + 59000u * MS + 4500u * MS) == first);
    CHECK(procev_since_utc(&s, &c, 61000, W0 + 60000u * MS - 700u * MS) == first);

    /* a reload that changes nothing keeps it */
    CHECK(procev_ctl_reload(&c, true, 62000, &m) == PEV_ACT_NONE);
    CHECK(procev_since_utc(&s, &c, 62000, W0 + 61000u * MS) == first);

    /* the state changes: recorded again, from the new state's age (100 ms) */
    CHECK(procev_ctl_lost(&c, 0u, 5, 70000) == PEV_MARK_FAILED);
    CHECK(procev_since_utc(&s, &c, 70100, W0 + 80000u * MS) == W0 + 80000u * MS - 100u * MS);
    CHECK(procev_since_utc(&s, &c, 71000, W0 + 99999u * MS) == W0 + 80000u * MS - 100u * MS);

    /* two changes in the same millisecond (on, then failed) still count as a change */
    {
        procev_ctl d;
        procev_since_stamp t = {0};
        procev_ctl_init(&d, 0);
        (void)procev_ctl_reload(&d, true, 5, &m);
        (void)procev_ctl_started(&d, true, 0, 0, 10);
        CHECK(procev_since_utc(&t, &d, 10, W0) == W0);
        CHECK(procev_ctl_lost(&d, 0u, 5, 10) == PEV_MARK_FAILED);
        CHECK(procev_since_utc(&t, &d, 10, W0 + 3u * MS) == W0 + 3u * MS);
    }

    /* a wall time smaller than the age: unknown (0), not a wrapped number */
    {
        procev_since_stamp u = {0};
        CHECK(procev_since_utc(&u, &c, 70000u + 2000u, 5u * MS) == 0u);
    }
}

static void test_names(void)
{
    CHECK(procev_state_name(PEV_STATE_RUNNING)[0] == 'r');
    CHECK(procev_state_name(PEV_STATE_FAILED)[0] == 'f');
    CHECK(procev_state_name(PEV_STATE_DISABLED)[0] == 'd');
    CHECK(procev_state_name(99)[0] == 'd');
}

int main(void)
{
    test_noop_and_on_off_on();
    test_repeated_reloads();
    test_failure_logged_once_and_retried();
    test_lost_session();
    test_since_recorded_once();
    test_names();
    return CHECK_DONE();
}
