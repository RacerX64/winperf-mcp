/*
 * disk_counters.h - per-physical-disk activity from the PDH \PhysicalDisk(*) counters:
 * latency, queue, throughput and busy time. Pure, like cpu_cores.h: the paths are defined
 * here, and disk_table_build turns read results into one row per disk.
 * Sources: COLLECTOR_NOTES section 12.
 */
#ifndef WP_CORE_DISK_COUNTERS_H
#define WP_CORE_DISK_COUNTERS_H

#include <stdbool.h>
#include <stddef.h>

#include "core/arena.h"
#include "core/pdh_set.h"

typedef enum disk_metric {
    DM_SEC_PER_TRANSFER, /* Avg. Disk sec/Transfer: mean time per I/O, seconds */
    DM_SEC_PER_READ,
    DM_SEC_PER_WRITE,
    DM_QUEUE,            /* Avg. Disk Queue Length */
    DM_READ_BYTES,       /* Disk Read Bytes/sec */
    DM_WRITE_BYTES,      /* Disk Write Bytes/sec */
    DM_TRANSFERS,        /* Disk Transfers/sec */
    DM_IDLE_PCT,         /* % Idle Time: busy = 100 - idle (% Disk Time can exceed 100) */
    DM_COUNT
} disk_metric;

extern const char *const disk_counter_paths[DM_COUNT];

typedef struct disk_row {
    char name[PDH_INSTANCE_MAX]; /* the instance: "0 C:" (disk number, then its letters) */
    bool name_cut;
    double value[DM_COUNT];
    bool valid[DM_COUNT];
} disk_row;

typedef struct disk_table {
    disk_row *rows;              /* in the order the first counter listed them */
    size_t count;
    disk_row total;              /* "_Total" */
    bool has_total;
} disk_table;

/* Build the table from DM_COUNT results (in disk_metric order). A disk named by any
 * counter gets a row; a counter that does not name it leaves that value invalid. */
wp_status disk_table_build(const pdh_result *results, arena *a, disk_table *out);

#endif
