/*
 * power_cache.h - system_snapshot's last_power_on and last_start_from_off, kept between calls
 * (Phase 12 item 2; build\p12-batch4.md C1-C3, approved 2026-12-05 with the jitter condition).
 *
 * Reading the System log costs about 36 ms (M4), all of it Windows' own search inside EvtNext, so the
 * result is kept in the tool's long-lived state (tool_ctx, like the PDH sets, D9) and read again only
 * when a power change may have happened. The key is two numbers from documented clocks, read on every
 * call at no cost:
 *   boot   now minus GetTickCount64: moves only at a full start (and by a clock step);
 *   asleep GetTickCount64 minus QueryUnbiasedInterruptTime: grows by the length of every sleep,
 *          hibernation or Fast Startup "off", and by nothing else.
 * The two clocks tick at different resolutions, so `asleep` moves a little with no power change: at
 * most 16.3 ms in 2 400 samples over 2 minutes awake on the owner's PC (M5; one 15.6 ms tick). The
 * threshold is 1 000 ms: about 60 times that, and 36 times below the shortest real gap seen in 30
 * days (a 36 s sleep). A clock step moves `boot`; a 2 s margin absorbs small ones, and a larger one
 * costs one extra read, never a wrong answer.
 *
 * Read again when the key changed; and while the kept read is less than 120 s younger than the
 * moment this key was first seen (Windows logs the wake event about a second after the wake, so a
 * call in that second would otherwise keep the previous power-on until the next sleep). Otherwise the
 * kept result. A read that failed is never kept.
 */
#ifndef WP_TOOLS_POWER_CACHE_H
#define WP_TOOLS_POWER_CACHE_H

#include <stdbool.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/powerlog.h"
#include "core/status.h"

struct collector_ops;

#define PC_ASLEEP_THRESHOLD_MS 1000u      /* M5: the largest movement awake was 16.3 ms */
#define PC_BOOT_MARGIN_100NS (2ull * 10000000ull) /* 2 s */
#define PC_SETTLE_MS 120000u              /* read again for 120 s after a new key is first seen */

/* What the call reports. */
typedef struct power_facts {
    uint64_t running_s;                   /* QueryUnbiasedInterruptTime, in seconds */
    bool known;                           /* the two power-on fields can be given (else null) */
    const char *why_not;                  /* !known: the degraded[] reason (static text) */
    uint32_t win_error;                   /* !known after a failed read: the Win32 error, else 0 */
    bool has_last, has_off;
    pl_kind last_kind, off_kind;
    uint64_t last_ft, off_ft;             /* FILETIME UTC */
    bool read_now;                        /* this call read the log (for the log line and tests) */
} power_facts;

/* The kept state. Zero (tool_ctx_init) is "nothing kept": a new process reads on its first call. */
typedef struct power_cache {
    bool valid;
    uint64_t boot_ft, asleep_ms;          /* the key */
    uint64_t key_seen_ms;                 /* GetTickCount64 when this key was first seen */
    uint64_t read_at_ms;                  /* ... when the kept result was read */
    power_facts kept;                     /* running_s and read_now are filled per call */
    uint32_t reads;                       /* reads of the log, for tests */
} power_cache;

/* Fill *out for this call, reading the log through ops when the rule above says so. Scratch memory
 * from `a` (the call's arena). Never fails but for memory: a failed read gives known = false. */
wp_status power_cache_get(power_cache *c, const struct collector_ops *ops, arena *a, power_facts *out);

#endif
