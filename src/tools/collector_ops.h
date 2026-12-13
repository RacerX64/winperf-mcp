/*
 * collector_ops.h - the table of functions through which tools reach Windows.
 *
 * New C idea: a *function pointer*. A function has an address in memory just as a
 * variable does, and a variable can hold that address. Declared like
 *
 *     wp_status (*proc_snapshot)(arena *a, proc_snapshot *out);
 *
 * it reads "proc_snapshot is a pointer to a function taking (arena *, proc_snapshot *)
 * and returning wp_status", and it is called like an ordinary function:
 * `ops->proc_snapshot(a, &snap)`. A struct full of them is how C says "an interface":
 * the tools call through the table and never know which implementation is behind it.
 *
 *   collector_ops_win.c                 the real one: calls the Win32 collectors.
 *   tests/support/collector_ops_fake.c  for unit tests: hand-made data, a fake clock.
 *
 * Members are added as tools need them; every implementation fills every member.
 */
#ifndef WP_TOOLS_COLLECTOR_OPS_H
#define WP_TOOLS_COLLECTOR_OPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/cpu_topology.h"
#include "core/devdriver.h"
#include "core/drive_health.h"
#include "core/file_version.h"
#include "core/endpoints.h"
#include "core/eventlog.h"
#include "core/gpu_adapters.h"
#include "core/gpu_vendor.h"
#include "core/netif.h"
#include "core/netroute.h"
#include "core/speed_duplex.h"
#include "core/wifi.h"
#include "core/pdh_set.h"
#include "core/power_plan.h"
#include "core/powerlog.h"
#include "core/proc_cmdline.h"
#include "core/proc_info.h"
#include "core/volumes.h"
#include "core/proc_snapshot.h"
#include "core/services.h"
#include "core/services_cfg.h"
#include "core/startup.h"
#include "core/status.h"
#include "core/sys_snapshot.h"
#include "core/wmi_activity.h"

typedef struct collector_ops {
    /* A steady clock in milliseconds (never goes backwards; not the wall clock). */
    uint64_t (*now_ms)(void);
    /* Sleep about `ms` milliseconds; window lengths are always measured, never assumed. */
    void (*sleep_ms)(uint32_t ms);

    /* PDH (core/pdh_set.h). `paths` must stay valid while the set is open. */
    wp_status (*pdh_open)(arena *a, const char *const *paths, size_t count, pdh_set **out);
    wp_status (*pdh_collect)(pdh_set *s, uint64_t *qpc, uint64_t *filetime);
    wp_status (*pdh_read)(pdh_set *s, arena *a, pdh_result *results);
    void (*pdh_close)(pdh_set *s);

    /* Snapshots (core/proc_snapshot.h, core/sys_snapshot.h). */
    wp_status (*proc_snapshot)(arena *a, proc_snapshot *out);
    wp_status (*sys_snapshot)(arena *a, sys_snapshot *out);

    /* Event logs (core/eventlog.h, ev_read): read newest first into the grouper. */
    wp_status (*events_read)(const ev_query *q, ev_grouper *g, ev_log_result results[EV_LOG_COUNT],
                             uint64_t *query_filetime);

    /* Services per process (core/services.h) and the foreground window's pid (core/desktop.h). */
    wp_status (*services_read)(arena *a, svc_list *out, uint32_t *win_error);
    uint32_t (*foreground_pid)(void);

    /* One process's handle-based facts, and opt-in thread start modules (core/proc_info.h). */
    wp_status (*process_info)(arena *a, uint32_t pid, uint64_t expected_create_100ns, proc_info *out);
    wp_status (*thread_modules)(arena *a, uint32_t pid, uint32_t thread_access, thread_module *out,
                                size_t count);

    /* Fixed volumes and the active power plan (core/volumes.h, core/power_plan.h). */
    wp_status (*volumes_read)(arena *a, volume_list *out);
    wp_status (*power_plan_read)(arena *a, char **name, uint32_t *win_error);

    /* GPU adapters from DXGI with their PCI locations (core/gpu_adapters.h), and the vendor
     * block for a PCI vendor id, NULL when there is none (core/gpu_vendor.h). */
    wp_status (*gpu_adapters_read)(gpu_adapter_list *out);
    const gpu_vendor_ops *(*gpu_vendor_for)(uint32_t pci_vendor);

    /* Logical processor to physical core and efficiency class (core/cpu_topology.h). */
    wp_status (*cpu_topology_read)(arena *a, cpu_topology *out);

    /* Network interfaces with their byte counters, and the TCP/UDP endpoint tables with
     * owning pids (core/netif.h, core/endpoints.h). Neither opens a process. */
    wp_status (*netif_read)(arena *a, netif_list *out);
    wp_status (*endpoints_read)(arena *a, ep_list *out);

    /* Phase 5: disks opened with no access (core/drive_health.h), the WMI-Activity log
     * (core/wmi_activity.h), startup entries (core/startup.h), services with their
     * configuration (core/services_cfg.h). */
    wp_status (*drive_list_read)(arena *a, drive_list *out);
    wp_status (*wmi_read)(uint32_t minutes_back, wmi_summary *s, arena *a, wmi_read_result *r);
    wp_status (*startup_read)(arena *a, bool include_tasks, startup_list *out);
    wp_status (*svc_cfg_read)(arena *a, bool with_versions, svc_cfg_list *out);

    /* Phase 9: one process's command line, limited right only, visible part up to the first
     * NUL (core/proc_cmdline.h). Only ever called in the front-end (svc_policy.c). */
    wp_status (*command_line)(arena *a, uint32_t pid, uint64_t expected_create_100ns, unsigned flags,
                              size_t max_chars, proc_cmdline *out);

    /* Phase 9 item 4: a program's version resource, local fixed drives only
     * (core/file_version.h). */
    wp_status (*file_version)(arena *a, const char *exe, file_version *out);

    /* Phase 9 item 2: the Wi-Fi interfaces and the four allowed WLAN queries (core/wifi.h;
     * never current_connection). Never fails as a whole: every refusal is in `out`. */
    wp_status (*wifi_read)(wifi_list *out);

    /* Phase 10 item 1 (Issue #42): the default routes and interface metrics, computed into which
     * route Windows prefers (core/netroute.h); no address kept. And an Ethernet adapter's
     * *SpeedDuplex setting and offered list, from its driver's registry key only, never its device
     * (core/speed_duplex.h); `guid` is the interface's GUID (netif_row.guid). */
    wp_status (*netroute_read)(arena *a, netroute_result *out);
    wp_status (*speed_duplex_read)(arena *a, const uint8_t guid[16], sd_raw *out);

    /* Phase 10 item 6a: the driver installed for the interface's device, from its device
     * properties (core/devdriver.h; no device opened). Never fails but for memory. */
    wp_status (*driver_read)(arena *a, const uint8_t guid[16], dd_info *out);

    /* Phase 12 item 2: the two power clocks (GetTickCount64, QueryUnbiasedInterruptTime) and the
     * wall clock, and the System log's power events (core/powerlog.h). */
    void (*power_clocks)(uint64_t *tick_ms, uint64_t *unbiased_100ns, uint64_t *now_ft);
    wp_status (*power_read)(uint64_t ms_back, uint64_t stop_at_start_ft, pl_event *out, size_t cap,
                            pl_read_result *res);

    /* Phase 12a item 2: this PC's names (NetBIOS, DNS host, fully qualified), read locally, for
     * the masks of paths and command lines (rule P1; core/privacy_text.h). The same reader as event
     * text (ev_this_pc_names), so both routes, front-end and service, mask with the same names. */
    void (*pc_names)(ev_names *out);
} collector_ops;

/* The real implementation (collector_ops_win.c). */
extern const collector_ops collector_ops_win;

#endif
