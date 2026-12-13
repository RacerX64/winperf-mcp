/*
 * powerlog.c - the rule that turns the System log's power events into power-ons (powerlog.h;
 * Phase 12 item 2). Pure: tests/test_powerlog.c.
 */
#include "core/powerlog.h"

#include <string.h>

const char *const pl_kind_names[6] = {"", "full_start", "fast_startup", "hibernate_resume", "sleep_resume", "unknown"};

/* A wake's kind from its TargetState and EffectiveState (SYSTEM_POWER_STATE, winnt.h). */
static pl_kind wake_kind(int32_t target, int32_t effective)
{
    if (target == 6 && effective == 5) return PL_FAST_STARTUP;   /* S5 asked, S4 done */
    if (target == 5 && effective == 5) return PL_HIBERNATE_RESUME;
    if (target == effective && target >= 2 && target <= 4) return PL_SLEEP_RESUME; /* S1-S3 */
    return PL_UNKNOWN;
}

size_t pl_classify(const pl_event *ev, size_t n, pl_power_on *out, size_t cap)
{
    size_t i, k = 0;
    long prev = -1; /* the power event right before this one, of any of the three kinds */
    for (i = 0; i < n; i++) {
        const pl_event *e = &ev[i];
        pl_power_on on;
        memset(&on, 0, sizeof on);
        on.event = i;
        on.entry = -1;
        if (e->source == PL_OS_STARTED) {
            on.kind = e->data_time_ft != 0u ? PL_FULL_START : PL_UNKNOWN;
            on.utc_ft = e->data_time_ft != 0u ? e->data_time_ft : e->time_ft;
        } else if (e->source == PL_WAKE) {
            const pl_event *p = prev >= 0 ? &ev[prev] : NULL;
            on.kind = PL_UNKNOWN;
            on.utc_ft = e->data_time_ft != 0u ? e->data_time_ft : e->time_ft;
            if (p != NULL && p->source == PL_POWER_ENTRY && e->data_time_ft != 0u && e->target >= 0 &&
                e->effective >= 0 && p->target == e->target && p->effective == e->effective) {
                on.kind = wake_kind(e->target, e->effective);
                on.entry = prev;
            }
        }
        if (e->source == PL_OS_STARTED || e->source == PL_WAKE) {
            if (k < cap) out[k++] = on;
        }
        prev = (long)i;
    }
    return k;
}

void pl_latest(const pl_power_on *on, size_t n, const pl_power_on **last, const pl_power_on **from_off)
{
    size_t i;
    *last = n > 0u ? &on[n - 1u] : NULL;
    *from_off = NULL;
    for (i = n; i > 0u; i--) {
        pl_kind k = on[i - 1u].kind;
        if (k == PL_FULL_START || k == PL_FAST_STARTUP || k == PL_UNKNOWN) {
            *from_off = &on[i - 1u];
            return;
        }
    }
}

static uint64_t distance(uint64_t a, uint64_t b)
{
    return a > b ? a - b : b - a;
}

pl_check_result pl_check(const pl_event *ev, size_t n, uint64_t boot_ft, uint64_t log_oldest_ft, size_t *first)
{
    size_t i;
    *first = 0;
    if (log_oldest_ft == 0u || log_oldest_ft > boot_ft + PL_START_SLACK_100NS) return PL_CHECK_LOG_SHORT;
    for (i = n; i > 0u; i--) { /* the newest full start near the boot time */
        const pl_event *e = &ev[i - 1u];
        if (e->source == PL_OS_STARTED && e->data_time_ft != 0u &&
            distance(e->data_time_ft, boot_ft) <= PL_START_SLACK_100NS) {
            *first = i - 1u;
            return PL_CHECK_OK;
        }
    }
    return PL_CHECK_NO_START;
}

/* Kernel-General 12, Kernel-Power 42, Power-Troubleshooter 1; never 107 (the trap) or Kernel-Boot 27.
 * The providers are compared after reading: other providers use the same ids. One number goes in:
 * the age in milliseconds (DESIGN.md section 7). */
const wchar_t pl_xpath_format[] =
    L"*[System[(EventID=12 or EventID=42 or EventID=1) and TimeCreated[timediff(@SystemTime) <= %llu]]]";
