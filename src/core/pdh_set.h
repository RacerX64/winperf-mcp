/*
 * pdh_set.h - a small wrapper around the Windows performance counter library (PDH).
 *
 * PDH ("Performance Data Helper") is how Windows publishes counters such as
 * \Processor Information(*)\% DPC Time. Counters are named by paths; we always use the
 * English names (PdhAddEnglishCounterW), which work on every display language.
 *
 * Split, as for the other collectors:
 *   pdh_set_win.c  talks to PDH and copies results into the plain structs below.
 *   cpu_cores.c    (and any later user) turns those structs into tables; pure, tested.
 * Sources: docs/COLLECTOR_NOTES.md section 4.
 */
#ifndef WP_CORE_PDH_SET_H
#define WP_CORE_PDH_SET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

/* Instance names are kept up to 159 bytes. GPU engine instances are long
 * ("pid_12345_luid_0x00000000_0x0000F0A1_phys_0_eng_0_engtype_VideoProcessing" is 73);
 * until Phase 4 the limit was 64 and a longer name came back empty. */
#define PDH_INSTANCE_MAX 160u

/* One instance's value, e.g. instance "0,5" of \Processor Information(*)\% DPC Time. */
typedef struct pdh_item {
    char instance[PDH_INSTANCE_MAX]; /* UTF-8; "" for counters without instances */
    double value;
    bool valid;                      /* PDH said this value is good (CStatus) */
    uint32_t cstatus;                /* PDH's CStatus for the value (core/pdh_status.h names
                                      * it), kept so a refusal can say why (Issue #14) */
    bool instance_cut;               /* the name was longer than PDH_INSTANCE_MAX - 1 */
} pdh_item;

/* Everything read for one counter path. */
typedef struct pdh_result {
    const char *path;     /* the English path that was asked for */
    bool ok;              /* the counter was added and read */
    uint32_t pdh_status;  /* the PDH status code when !ok, for degraded[] */
    pdh_item *items;      /* from the arena; one per instance */
    size_t count;
} pdh_result;

/* An open query: opaque, because only pdh_set_win.c knows the PDH types inside. */
typedef struct pdh_set pdh_set;

/*
 * Open a query with these English counter paths (UTF-8, at most 32 of them). A path with
 * "(*)" returns one item per instance; any other path returns one item. A path that PDH
 * refuses is not an error here: it is reported per counter by pdh_set_read.
 */
wp_status pdh_set_open(arena *a, const char *const *paths, size_t count, pdh_set **out);

/* Take a sample. Rate counters (anything "per second" or "%") need two samples; the
 * values read after the second one cover the time between them. `qpc` and `filetime`
 * (may be NULL) receive the QueryPerformanceCounter midpoint and the wall clock. */
wp_status pdh_set_collect(pdh_set *s, uint64_t *qpc, uint64_t *filetime);

/* Read every counter into `results` (an array of `count` entries, same order as the
 * paths given to pdh_set_open). Item memory comes from `a`. */
wp_status pdh_set_read(pdh_set *s, arena *a, pdh_result *results);

void pdh_set_close(pdh_set *s);

#endif
