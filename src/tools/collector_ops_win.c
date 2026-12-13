/*
 * collector_ops_win.c - the real collector_ops: each member is the Win32 collector of the
 * same name. The only file under src/tools that is built into the Windows-only library.
 */
#include "tools/collector_ops.h"

#include <windows.h>

#include "core/desktop.h"

static uint64_t win_now_ms(void)
{
    /* GetTickCount64: milliseconds since boot, steady (not moved by clock changes). */
    return GetTickCount64();
}

/* No callback: only --dump link announces its calls. */
static wp_status win_wifi_read(wifi_list *out)
{
    return wifi_read(out, NULL, NULL);
}

static void win_sleep_ms(uint32_t ms)
{
    proc_window_sleep(ms);
}

/* `const` table: the addresses are fixed when the program loads and never change. */
const collector_ops collector_ops_win = {
    win_now_ms,
    win_sleep_ms,
    pdh_set_open,
    pdh_set_collect,
    pdh_set_read,
    pdh_set_close,
    proc_snapshot_take,
    sys_snapshot_take,
    ev_read,
    services_read,
    desktop_foreground_pid,
    proc_info_read,
    proc_thread_modules,
    volumes_read,
    power_plan_read,
    gpu_adapters_read,
    gpu_vendor_for,
    cpu_topology_read,
    netif_read,
    ep_read,
    drive_list_read,
    wmi_read,
    startup_read,
    svc_cfg_read,
    proc_cmdline_read,
    file_version_read,
    win_wifi_read,
    netroute_read,
    speed_duplex_read,
    devdriver_read_for,
    pl_clocks,
    pl_read,
    ev_this_pc_names,
};
