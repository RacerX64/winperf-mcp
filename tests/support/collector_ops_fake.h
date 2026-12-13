/*
 * collector_ops_fake.h - a collector_ops for unit tests: a clock the test moves by hand,
 * PDH sets that are plain memory, and switches to make an open or collect fail.
 *
 * The fake keeps its state in one global struct. That is fine in a test program (one
 * test at a time, nothing else running) and is the one place globals are allowed:
 * DESIGN.md §9 is about the server.
 */
#ifndef WP_TESTS_COLLECTOR_OPS_FAKE_H
#define WP_TESTS_COLLECTOR_OPS_FAKE_H

#include <stdbool.h>
#include <stdint.h>

#include "tools/collector_ops.h"

typedef struct fake_state {
    uint64_t now_ms;          /* the fake clock; tests advance it */
    uint64_t slept_ms;        /* total asked of sleep_ms */
    bool fail_open;           /* next pdh_open calls fail with WP_ERR_IO */
    bool fail_collect;        /* next pdh_collect calls fail with WP_ERR_IO */
    uint32_t open_calls;
    uint32_t close_calls;
    uint32_t live_sets;       /* opened and not yet closed */
    uint32_t open_bytes;      /* bytes each fake open allocates from the slot arena */

    /* Event logs: events_read feeds these, newest first, through the real grouper, and
     * applies the query's log and severity filter as the real XPath query would. */
    const ev_record *events;
    const char *const *messages;  /* one per event, or NULL entries: no message text */
    size_t event_count;
    ev_log_result log_results[EV_LOG_COUNT]; /* ok / error / hit_limit / unreadable to report */
    wp_status events_status;      /* returned by events_read */
    ev_query last_query;          /* what the tool asked for */
    /* Phase 12 item 2: the power clocks, and the System log's power events (power_read copies them,
     * oldest first; ms_back and the stop are not applied). fake_reset: one full start at the boot
     * time, no sleep, the log reaching a day further back. */
    uint64_t power_tick_ms, power_unbiased_100ns, power_now_ft;
    pl_event power_events[16];
    size_t power_event_count;
    uint64_t power_log_oldest_ft;
    wp_status power_status;       /* returned by power_read */
    uint32_t power_error;         /* res->error: the log could not be queried */
    uint32_t power_reads;
    bool enforce_read_limit;      /* Phase 12a item 4: stop a log at q->max_events_per_log and set
                                   * its hit_limit, as eventlog_win.c does */
    bool apply_period;            /* Phase 12: also leave out events older than minutes_back
                                   * before the query time (now_ms), as Windows' query does */
    uint32_t events_calls;

    /* Services and the foreground window. services_read copies `services` (sorted). */
    svc_entry services[40];      /* room for more than ROW_MAX_SERVICES (32) on one pid */
    size_t service_count;
    wp_status services_status;    /* WP_ERR_IO: the list is unavailable */
    uint32_t services_error;      /* the Win32 error reported with it */
    uint32_t foreground;          /* pid of the foreground window, 0 = none */

    /* Process snapshots: proc_snapshot hands out snaps[0], snaps[1], ... in order, and
     * fails with WP_ERR_IO past snap_count (or at call fail_snapshot_at, if nonzero). */
    const proc_snapshot *snaps[4];
    size_t snap_count;
    size_t snap_calls;
    size_t fail_snapshot_at;      /* 1-based call number that fails; 0 = none */

    /* process_info returns `pinfo` for every pid (copied; the tests fill it), and records
     * what it was asked. thread_modules gives `mod_stage` / `mod_error` / `mod_name` to
     * every thread and records the right it was asked to use. */
    proc_info pinfo;
    uint32_t pinfo_calls, pinfo_last_pid;
    uint64_t pinfo_last_create;
    pi_stage mod_stage;
    uint32_t mod_error;
    const char *mod_name;
    uint32_t mod_calls, mod_last_access;

    /* PDH: when pdh_results is set, pdh_read copies pdh_results[0 .. count) (each set's
     * own count) instead of empty "ok" results. pdh_paths_seen: the last paths opened. */
    const pdh_result *pdh_results;
    /* Per set: a set opened with exactly `paths` reads `results` instead of pdh_results
     * (tools that sample several sets in one window give each its own data). */
    struct { const char *const *paths; const pdh_result *results; } pdh_for[4];
    const char *const *pdh_paths_seen;
    uint32_t collect_calls, read_calls;

    /* System snapshots: sys_snapshot copies sys[call] when call < sys_count (its qpc and
     * frequency still come from the fake clock), and fails at call sys_fail_at (1-based). */
    sys_snapshot sys[2];
    size_t sys_count, sys_calls, sys_fail_at;

    /* Volumes and the power plan, returned as given. */
    volume_list volumes;
    const char *power_plan;       /* NULL: refused with power_plan_error */
    uint32_t power_plan_error;
    uint32_t volumes_calls, power_calls;

    /* The order of the calls that open or sample, one letter each (the first 127 calls):
     * O pdh_open, C pdh_collect, R pdh_read, X pdh_close, S sys_snapshot, P proc_snapshot,
     * Z sleep_ms, N netif_read, E endpoints_read. Tests check that a slot is opened before a window's first sample. */
    char call_log[128];
    size_t call_log_len;

    /* GPU: gpu_adapters_read copies `gpu_adapters` and returns gpu_adapters_status;
     * gpu_vendor_for returns the fake vendor block for PCI vendor gpu_vendor_pci, else NULL.
     * The fake block opens unless vendor_open_fails, matches every adapter to device
     * `vendor_match` (0 after fake_reset; -1 = no match) and reads `vendor_reading`.
     * vendor_live counts blocks opened and not yet closed. */
    gpu_adapter_list gpu_adapters;
    wp_status gpu_adapters_status;
    uint32_t gpu_adapters_calls;
    uint32_t gpu_vendor_pci;          /* 0 = no vendor block for anything */
    bool vendor_open_fails;
    int vendor_match;
    gpu_vendor_reading vendor_reading;
    uint32_t vendor_opens, vendor_reads, vendor_closes, vendor_live;

    /* CPU topology: cpu_topology_read copies `topology` (sorted) and returns topology_status. */
    cpu_topology topology;
    wp_status topology_status;

    /* Network: netif_read copies netifs[call] while call < netif_count, else fails with
     * WP_ERR_IO and error 50; endpoints_read copies `endpoints` and returns endpoints_status. */
    netif_list netifs[2];
    size_t netif_count, netif_calls;
    ep_list endpoints;
    wp_status endpoints_status;
    uint32_t endpoints_calls;

    /* Phase 5. Each read copies what the test set (the list arrays are copied, so tools may
     * sort them) and returns its status. startup_read leaves out SRC_TASK items unless asked
     * for tasks, as the real one does; the last arguments are recorded. */
    drive_list drives;
    wp_status drives_status;
    const wmi_summary *wmi;           /* NULL: an empty summary */
    wmi_read_result wmi_result;
    wp_status wmi_status;
    uint32_t wmi_last_minutes;
    startup_list startup;
    wp_status startup_status;
    bool startup_last_tasks;
    uint32_t startup_calls;
    svc_cfg_list svc_cfg;
    wp_status svc_cfg_status;

    /* Phase 9: command_line. With cmd_stage PC_STAGE_DONE (the value after fake_reset) the
     * fake runs the real pc_finish over cmd_units[0 .. cmd_count), NULs included, so the
     * tests exercise the NUL rule and the cut; any other stage is returned with cmd_error.
     * The last flags, limit and pid asked for are recorded. */
    pc_stage cmd_stage;
    uint32_t cmd_error;
    const uint16_t *cmd_units;
    size_t cmd_count;
    uint32_t cmd_calls, cmd_last_pid;
    unsigned cmd_last_flags;
    size_t cmd_last_max;

    /* Phase 9 item 4: file_version returns versions[i].v for the first versions[i].exe equal to
     * the path asked for, else `version_default`; every path asked for is counted. */
    struct { const char *exe; file_version v; } versions[8];
    size_t version_count;
    file_version version_default;
    uint32_t version_calls;

    /* Phase 9 item 2: wifi_read copies `wifi` (fake_reset: wlanapi loaded, no Wi-Fi
     * interface) and counts the calls. */
    wifi_list wifi;
    uint32_t wifi_calls;

    /* Phase 10 item 1: netroute_read copies `routes` (fake_reset: read, no default route) and
     * returns routes_status; speed_duplex_read copies sd[i].raw for the first sd[i].guid equal to
     * the one asked for, else `sd_default` (fake_reset: read, no *SpeedDuplex). Calls counted. */
    netroute_result routes;
    wp_status routes_status;
    uint32_t routes_calls;
    struct { uint8_t guid[16]; sd_raw raw; } sd[4];
    size_t sd_count;
    sd_raw sd_default;
    uint32_t sd_calls;

    /* Phase 10 item 6a: driver_read copies dd[i].info for the first dd[i].guid equal to the one
     * asked for, else `dd_default` (fake_reset: no device). Calls counted. */
    struct { uint8_t guid[16]; dd_info info; } dd[4];
    size_t dd_count;
    dd_info dd_default;
    uint32_t dd_calls;
} fake_state;

extern fake_state fake;
extern const collector_ops collector_ops_fake;

/* Put the fake back to its starting state. */
void fake_reset(void);

/* Position of the first `letter` in fake.call_log, or SIZE_MAX if it is not there. */
size_t fake_first_call(char letter);

#endif
