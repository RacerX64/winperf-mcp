/*
 * proc_rows.h - process rows for the tools: from two snapshots (core/proc_delta.h) to the
 * sorted, optionally grouped rows that top_processes returns and system_snapshot's top
 * lists are cut from (docs/TOOLS.md sections 1 and 2).
 *
 * Pure: no Windows calls; tests/test_top_processes.c drives it with hand-made snapshots.
 */
#ifndef WP_TOOLS_PROC_ROWS_H
#define WP_TOOLS_PROC_ROWS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "core/services.h"
#include "mcp/json.h"
#include "tools/gpu_summary.h"

#define ROW_MAX_PIDS 16u       /* pids listed for a grouped row */
#define ROW_MAX_SERVICES 32u   /* service names listed for one row */

typedef enum row_sort {
    ROW_SORT_CPU,              /* cpu_pct_of_one_core (same order as cpu_pct_total) */
    ROW_SORT_CORE_PEG,         /* hottest_thread_pct: one saturated thread at a low total */
    ROW_SORT_MEMORY,           /* private_ws_bytes */
    ROW_SORT_IO,               /* read + write bytes per second */
    ROW_SORT_CONTEXT_SWITCHES, /* ctx_switches_per_s */
    ROW_SORT_GPU               /* gpu_pct */
} row_sort;

/* One row: a process, or (grouped) every process with the same image name. */
typedef struct proc_row {
    const proc_rate *lead;     /* the process the row is named after: the busiest member */
    uint32_t pids[ROW_MAX_PIDS];
    size_t pid_count;          /* how many of pids[] are filled */
    size_t members;            /* processes in the row (1 unless grouped) */
    bool rates_known;          /* at least one member has a baseline and the window is valid */
    bool has_hottest;
    bool suspended;            /* every member suspended */
    bool is_foreground;        /* any member owns the foreground window */
    bool is_self;              /* any member is this server */
    double cpu_pct_total, cpu_pct_of_one_core, hottest_thread_pct, ctx_switches_per_s;
    double io_read_bytes_per_s, io_write_bytes_per_s;
    uint64_t private_ws_bytes, commit_bytes, handles, threads;
    bool gpu_known;            /* the GPU counters were read this call */
    double gpu_pct;            /* busiest engine of any member on any adapter, 0-100 */
    uint64_t gpu_dedicated_bytes; /* dedicated GPU memory, summed over members and adapters */
} proc_row;

typedef struct row_facts {
    const proc_snapshot *after;    /* the second snapshot (for suspended) */
    uint32_t self_pid;
    uint32_t foreground_pid;       /* 0 = none */
    const gpu_summary *gpu;        /* NULL: GPU figures unknown (gpu_pct null) */
} row_facts;

/*
 * Build one row per process (group_by_name false) or per image name; the System Idle
 * Process (pid 0) gets no row (true; names compared
 * without regard to ASCII case, as Windows does). Rows come from `a`.
 */
wp_status proc_rows_build(const proc_delta *d, const row_facts *f, bool group_by_name, arena *a,
                          proc_row **rows, size_t *count);

/* Largest first; rows whose value is unknown go last; ties by pid. Scratch memory comes
 * from `a`; WP_ERR_NOMEM if it is full (the rows are then left unsorted). */
wp_status proc_rows_sort(proc_row *rows, size_t count, row_sort by, arena *a);

/* The sort value of a row (for system_snapshot's {pid, name, value} lists). */
double proc_row_value(const proc_row *r, row_sort by);

/* The row as JSON (docs/TOOLS.md section 2). `services` may be NULL (none known). */
yyjson_mut_val *proc_row_json(yyjson_mut_doc *doc, const proc_row *r, const svc_list *services,
                              bool grouped);

/* Add `key`: `v` rounded to `decimals` places, or null when not `known`. Every tool rounds
 * rates the same way: cpu_pct_total 3, cpu_pct_of_one_core 2, ctx_switches_per_s 1,
 * bytes per second 0. */
bool proc_rows_add_rate(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool known, double v,
                        int decimals);

/* The row's display name: the lead process's name, cleaned again (core/text.h). */
void proc_row_name(const proc_row *r, char *dst, size_t cap);

/* True when proc_row_json would cut this row at a server cap: more than ROW_MAX_SERVICES
 * service names, or (grouped) more than ROW_MAX_PIDS member pids. That, not the top_n cut,
 * is what `truncated` reports (TOOLS.md, schema_version 2). */
bool proc_row_capped(const proc_row *r, const svc_list *services, bool grouped);

#endif
