/* collector_ops_fake.c - see collector_ops_fake.h. */
#include "support/collector_ops_fake.h"

#include "core/eventlog_page.h"

#include <stdio.h>
#include <string.h>

fake_state fake;

/* What the fake hands out as a pdh_set. Tests never look inside; it only has to be
 * memory from the slot's arena, of a realistic size, so a leak would show. */
struct pdh_set {
    uint32_t magic;
    size_t count;
    const char *const *paths; /* which set this is: picks its results in f_pdh_read */
};
#define FAKE_MAGIC 0x50444821u /* "PDH!" */

void fake_reset(void)
{
    size_t i;
    memset(&fake, 0, sizeof fake);
    fake.now_ms = 1000000u;
    fake.open_bytes = 8u * 1024u;
    /* Phase 9: by default a file has no version information (five nulls, no degraded[]
     * entry), so tools from before item 4 see no new entries. */
    fake.version_default.tried = true;
    fake.version_default.error = FV_ERROR_NO_VERSION_TYPE;
    fake.wifi.dll_loaded = true; /* wlanapi present, no Wi-Fi interface */
    fake.dd_default.state = DD_NO_DEVICE; /* Phase 10 item 6a: no device, so driver is null */
    /* Phase 12 item 2: a day up, never asleep, one full start at the boot time. */
    fake.power_tick_ms = 86400500u;
    fake.power_unbiased_100ns = 86400500ull * 10000u;
    fake.power_now_ft = 134410000000000000ull;
    fake.power_events[0].source = PL_OS_STARTED;
    fake.power_events[0].record_id = 100u;
    fake.power_events[0].data_time_ft = fake.power_now_ft - 86400500ull * 10000u;
    fake.power_events[0].time_ft = fake.power_events[0].data_time_ft + 5000000u;
    fake.power_events[0].target = fake.power_events[0].effective = -1;
    fake.power_event_count = 1;
    fake.power_log_oldest_ft = fake.power_events[0].data_time_ft - 864000000000ull;
    for (i = 0; i < EV_LOG_COUNT; i++) {
        fake.log_results[i].ok = true;
        fake.log_results[i].reach_read = true;          /* Phase 10 item 6c: */
        fake.log_results[i].oldest_filetime = 1u;       /* tests set a time; 0 is an empty log */
    }
}

static void log_call(char letter)
{
    if (fake.call_log_len + 1u < sizeof fake.call_log) {
        fake.call_log[fake.call_log_len++] = letter; /* memset in fake_reset keeps it terminated */
    }
}

size_t fake_first_call(char letter)
{
    size_t i;
    for (i = 0; i < fake.call_log_len; i++) {
        if (fake.call_log[i] == letter) {
            return i;
        }
    }
    return SIZE_MAX;
}

static uint64_t f_now_ms(void)
{
    return fake.now_ms;
}

static void f_sleep_ms(uint32_t ms)
{
    log_call('Z');
    fake.slept_ms += ms;
    fake.now_ms += ms;
}

static wp_status f_pdh_open(arena *a, const char *const *paths, size_t count, pdh_set **out)
{
    pdh_set *s;
    log_call('O');
    fake.pdh_paths_seen = paths;
    *out = NULL;
    fake.open_calls++;
    /* Like the real one: allocate first, then fail - so a failed open leaves memory in
     * the arena that the slot must free. */
    s = arena_alloc(a, fake.open_bytes > sizeof *s ? fake.open_bytes : sizeof *s);
    if (s == NULL) {
        return WP_ERR_NOMEM;
    }
    if (fake.fail_open) {
        return WP_ERR_IO;
    }
    s->magic = FAKE_MAGIC;
    s->count = count;
    s->paths = paths;
    fake.live_sets++;
    *out = s;
    return WP_OK;
}

static wp_status f_pdh_collect(pdh_set *s, uint64_t *qpc, uint64_t *filetime)
{
    if (s == NULL || s->magic != FAKE_MAGIC) {
        return WP_ERR_INVALID;
    }
    log_call('C');
    fake.collect_calls++;
    if (qpc != NULL) {
        *qpc = fake.now_ms * 10000u;
    }
    if (filetime != NULL) {
        *filetime = fake.now_ms * 10000u;
    }
    return fake.fail_collect ? WP_ERR_IO : WP_OK;
}

static wp_status f_pdh_read(pdh_set *s, arena *a, pdh_result *results)
{
    const pdh_result *given = fake.pdh_results;
    size_t i;
    (void)a;
    if (s == NULL || s->magic != FAKE_MAGIC) {
        return WP_ERR_INVALID;
    }
    log_call('R');
    fake.read_calls++;
    for (i = 0; i < sizeof fake.pdh_for / sizeof fake.pdh_for[0]; i++) {
        if (fake.pdh_for[i].paths != NULL && fake.pdh_for[i].paths == s->paths) {
            given = fake.pdh_for[i].results;
        }
    }
    for (i = 0; i < s->count; i++) {
        if (given != NULL) {
            results[i] = given[i];
        } else {
            memset(&results[i], 0, sizeof results[i]);
            results[i].ok = true;
        }
    }
    return WP_OK;
}

static void f_pdh_close(pdh_set *s)
{
    log_call('X');
    if (s != NULL && s->magic == FAKE_MAGIC) {
        s->magic = 0; /* a second close of the same set would now be caught */
        fake.close_calls++;
        fake.live_sets--;
    }
}

static wp_status f_proc_snapshot(arena *a, proc_snapshot *out)
{
    size_t call = fake.snap_calls++;
    log_call('P');
    (void)a;
    memset(out, 0, sizeof *out);
    out->qpc_frequency = 10000000u;
    out->qpc = fake.now_ms * 10000u;
    if (fake.fail_snapshot_at != 0 && call + 1u == fake.fail_snapshot_at) {
        return WP_ERR_IO;
    }
    if (fake.snap_count == 0) {
        return WP_OK; /* an empty machine, for tests that do not care */
    }
    if (call >= fake.snap_count) {
        return WP_ERR_IO;
    }
    *out = *fake.snaps[call]; /* a struct copy: the arrays it points to stay the test's */
    return WP_OK;
}

static wp_status f_sys_snapshot(arena *a, sys_snapshot *out)
{
    size_t call = fake.sys_calls++;
    log_call('S');
    (void)a;
    memset(out, 0, sizeof *out);
    if (fake.sys_fail_at != 0 && call + 1u == fake.sys_fail_at) {
        return WP_ERR_IO;
    }
    if (call < fake.sys_count) {
        *out = fake.sys[call];
    }
    out->qpc_frequency = 10000000u;
    out->qpc = fake.now_ms * 10000u;
    return WP_OK;
}

static wp_status f_events_read(const ev_query *q, ev_grouper *g, ev_log_result results[EV_LOG_COUNT],
                               uint64_t *query_filetime)
{
    /* A fake PC name, as the real reader fills from GetComputerNameExW (Phase 12 item 3). */
    static const ev_names fake_names = {{"FAKEPC", "fakepc"}};
    size_t i;
    fake.events_calls++;
    fake.last_query = *q;
    g->names = &fake_names;
    if (q->page != NULL) q->page->names = &fake_names;
    *query_filetime = fake.now_ms * 10000u;
    for (i = 0; i < EV_LOG_COUNT; i++) {
        results[i] = fake.log_results[i];
        results[i].queried = q->logs[i];
        if (!q->logs[i]) {
            results[i].ok = false;
        }
    }
    if (fake.events_status != WP_OK) {
        return fake.events_status;
    }
    for (i = 0; i < fake.event_count; i++) {
        const ev_record *e = &fake.events[i];
        long idx = -1;
        bool is_new = false;
        wp_status st;
        size_t k;
        bool id_ok = q->event_id_count == 0;
        for (k = 0; k < q->event_id_count; k++) id_ok = id_ok || q->event_ids[k] == e->event_id;
        if (!q->logs[e->log] || !results[e->log].ok || ev_severity_of(e->level_raw) > q->severity || !id_ok) {
            continue;
        }
        if (q->page != NULL && q->page->before_record != 0u && e->record_id >= q->page->before_record) {
            continue; /* "EventRecordID < n", in Windows' query */
        }
        if (fake.apply_period && e->time_filetime + (uint64_t)q->minutes_back * 600000000u < *query_filetime) {
            continue; /* older than the period */
        }
        if (fake.enforce_read_limit && results[e->log].scanned >= q->max_events_per_log) {
            results[e->log].hit_limit = true; /* the real reader stops this log here */
            continue;
        }
        results[e->log].scanned++;
        if ((st = ev_grouper_add(g, e, &idx, &is_new)) != WP_OK) {
            return st;
        }
        if (is_new && idx >= 0 && fake.messages != NULL && fake.messages[i] != NULL) {
            st = ev_grouper_set_message(g, (size_t)idx, fake.messages[i], strlen(fake.messages[i]));
            if (st != WP_OK) {
                return st;
            }
        }
        if (idx >= 0 && q->page != NULL && ev_page_take(q->page, e->record_id, e->time_filetime)) {
            const char *m = fake.messages != NULL ? fake.messages[i] : NULL; /* Phase 12: as eventlog_win.c */
            if ((st = ev_page_add(q->page, e->record_id, e->time_filetime, e->level_raw, m, m != NULL ? strlen(m) : 0u)) !=
                WP_OK) {
                return st;
            }
        }
    }
    return WP_OK;
}

static wp_status f_services_read(arena *a, svc_list *out, uint32_t *win_error)
{
    out->items = NULL;
    out->count = 0;
    *win_error = 0;
    if (fake.services_status != WP_OK) {
        *win_error = fake.services_error;
        return fake.services_status;
    }
    out->items = arena_alloc(a, (fake.service_count + 1u) * sizeof out->items[0]);
    if (out->items == NULL) {
        return WP_ERR_NOMEM;
    }
    memcpy(out->items, fake.services, fake.service_count * sizeof out->items[0]);
    out->count = fake.service_count;
    svc_list_sort(out);
    return WP_OK;
}

static uint32_t f_foreground_pid(void)
{
    return fake.foreground;
}

static wp_status f_process_info(arena *a, uint32_t pid, uint64_t expected_create_100ns, proc_info *out)
{
    (void)a;
    fake.pinfo_calls++;
    fake.pinfo_last_pid = pid;
    fake.pinfo_last_create = expected_create_100ns;
    *out = fake.pinfo;
    return WP_OK;
}

static wp_status f_thread_modules(arena *a, uint32_t pid, uint32_t thread_access, thread_module *out,
                                  size_t count)
{
    size_t i;
    (void)a;
    (void)pid;
    fake.mod_calls++;
    fake.mod_last_access = thread_access;
    for (i = 0; i < count; i++) {
        out[i].stage = fake.mod_stage;
        out[i].error = fake.mod_error;
        out[i].module = fake.mod_stage == PI_STAGE_DONE ? (char *)fake.mod_name : NULL;
    }
    return WP_OK;
}

static wp_status f_volumes_read(arena *a, volume_list *out)
{
    (void)a;
    fake.volumes_calls++;
    *out = fake.volumes;
    return WP_OK;
}

static wp_status f_power_plan_read(arena *a, char **name, uint32_t *win_error)
{
    (void)a;
    fake.power_calls++;
    *name = (char *)fake.power_plan;
    *win_error = fake.power_plan == NULL ? fake.power_plan_error : 0u;
    return WP_OK;
}

static wp_status f_gpu_adapters_read(gpu_adapter_list *out)
{
    fake.gpu_adapters_calls++;
    *out = fake.gpu_adapters;
    return fake.gpu_adapters_status;
}

/* The fake vendor block: its state is a byte from the arena, so a leak or a read after
 * close would show in the counters. */
static bool fv_open(arena *a, void **state, char *why, size_t why_cap)
{
    fake.vendor_opens++;
    if (fake.vendor_open_fails) {
        (void)snprintf(why, why_cap, "fake vendor library refused to open");
        *state = NULL;
        return false;
    }
    *state = arena_alloc(a, 16);
    fake.vendor_live++;
    return *state != NULL;
}

static int fv_match(void *state, const gpu_adapter *g)
{
    (void)state;
    (void)g;
    return fake.vendor_match;
}

static void fv_read(void *state, int device, gpu_vendor_reading *out)
{
    (void)state;
    (void)device;
    fake.vendor_reads++;
    *out = fake.vendor_reading;
}

static const char *fv_error_name(int code)
{
    return code == 3 ? "NOT_SUPPORTED" : NULL;
}

static void fv_close(void *state)
{
    if (state != NULL) {
        fake.vendor_closes++;
        fake.vendor_live--;
    }
}

static const gpu_vendor_ops fake_vendor = {"fakevendor", 0, fv_open, fv_match, fv_read, fv_error_name, fv_close};

static const gpu_vendor_ops *f_gpu_vendor_for(uint32_t pci_vendor)
{
    return fake.gpu_vendor_pci != 0 && pci_vendor == fake.gpu_vendor_pci ? &fake_vendor : NULL;
}

static wp_status f_cpu_topology_read(arena *a, cpu_topology *out)
{
    (void)a;
    *out = fake.topology;
    return fake.topology_status;
}

static wp_status f_netif_read(arena *a, netif_list *out)
{
    (void)a;
    log_call('N');
    if (fake.netif_calls >= fake.netif_count) {
        fake.netif_calls++;
        memset(out, 0, sizeof *out);
        out->error = 50; /* ERROR_NOT_SUPPORTED */
        return WP_ERR_IO;
    }
    *out = fake.netifs[fake.netif_calls++];
    return WP_OK;
}

static wp_status f_endpoints_read(arena *a, ep_list *out)
{
    ep_row *copy;
    log_call('E');
    fake.endpoints_calls++;
    *out = fake.endpoints;
    /* a copy: the tool sorts the rows it is given */
    copy = arena_alloc(a, (out->count + 1u) * sizeof *copy);
    if (copy == NULL) {
        return WP_ERR_NOMEM;
    }
    if (out->count > 0) {
        memcpy(copy, out->rows, out->count * sizeof *copy);
    }
    out->rows = copy;
    return fake.endpoints_status;
}

/* ---- Phase 5 ---- */

static wp_status f_drive_list_read(arena *a, drive_list *out)
{
    *out = fake.drives;
    out->items = arena_alloc(a, (out->count + 1u) * sizeof out->items[0]);
    if (out->items == NULL) return WP_ERR_NOMEM;
    if (out->count > 0) memcpy(out->items, fake.drives.items, out->count * sizeof out->items[0]);
    return fake.drives_status;
}

static wp_status f_wmi_read(uint32_t minutes_back, wmi_summary *s, arena *a, wmi_read_result *r)
{
    (void)a;
    fake.wmi_last_minutes = minutes_back;
    if (fake.wmi != NULL) {
        *s = *fake.wmi;
    } else {
        memset(s, 0, sizeof *s);
    }
    *r = fake.wmi_result;
    return fake.wmi_status;
}

static wp_status f_startup_read(arena *a, bool include_tasks, startup_list *out)
{
    size_t i;
    fake.startup_calls++;
    fake.startup_last_tasks = include_tasks;
    *out = fake.startup;
    out->items = arena_alloc(a, (fake.startup.count + 1u) * sizeof out->items[0]);
    if (out->items == NULL) return WP_ERR_NOMEM;
    out->count = 0;
    for (i = 0; i < fake.startup.count; i++) {
        if (include_tasks || fake.startup.items[i].source != SRC_TASK) {
            out->items[out->count++] = fake.startup.items[i];
        }
    }
    return fake.startup_status;
}

static wp_status f_svc_cfg_read(arena *a, bool with_versions, svc_cfg_list *out)
{
    (void)with_versions;
    *out = fake.svc_cfg;
    out->items = arena_alloc(a, (out->count + 1u) * sizeof out->items[0]);
    if (out->items == NULL) return WP_ERR_NOMEM;
    if (out->count > 0) memcpy(out->items, fake.svc_cfg.items, out->count * sizeof out->items[0]);
    return fake.svc_cfg_status;
}

static wp_status f_command_line(arena *a, uint32_t pid, uint64_t expected_create_100ns, unsigned flags,
                                size_t max_chars, proc_cmdline *out)
{
    (void)expected_create_100ns;
    fake.cmd_calls++;
    fake.cmd_last_pid = pid;
    fake.cmd_last_flags = flags;
    fake.cmd_last_max = max_chars;
    memset(out, 0, sizeof *out);
    if (fake.cmd_stage != PC_STAGE_DONE) {
        out->stage = fake.cmd_stage;
        out->error = fake.cmd_error;
        return WP_OK;
    }
    return pc_finish(a, fake.cmd_units, fake.cmd_count, flags, max_chars, out);
}

static wp_status f_file_version(arena *a, const char *exe, file_version *out)
{
    size_t i;
    (void)a;
    fake.version_calls++;
    if (exe == NULL || exe[0] == '\0') { /* as the real reader: no path, not tried */
        memset(out, 0, sizeof *out);
        return WP_OK;
    }
    for (i = 0; i < fake.version_count; i++) {
        if (exe != NULL && fake.versions[i].exe != NULL && strcmp(exe, fake.versions[i].exe) == 0) {
            *out = fake.versions[i].v;
            return WP_OK;
        }
    }
    *out = fake.version_default;
    return WP_OK;
}

static wp_status f_wifi_read(wifi_list *out)
{
    fake.wifi_calls++;
    *out = fake.wifi;
    return WP_OK;
}

static wp_status f_netroute_read(arena *a, netroute_result *out)
{
    (void)a;
    fake.routes_calls++;
    *out = fake.routes;
    return fake.routes_status;
}

static wp_status f_speed_duplex_read(arena *a, const uint8_t guid[16], sd_raw *out)
{
    size_t i;
    (void)a;
    fake.sd_calls++;
    for (i = 0; i < fake.sd_count; i++) {
        if (memcmp(fake.sd[i].guid, guid, 16) == 0) {
            *out = fake.sd[i].raw;
            return WP_OK;
        }
    }
    *out = fake.sd_default;
    return WP_OK;
}

static wp_status f_driver_read(arena *a, const uint8_t guid[16], dd_info *out)
{
    size_t i;
    (void)a;
    fake.dd_calls++;
    for (i = 0; i < fake.dd_count; i++) {
        if (memcmp(fake.dd[i].guid, guid, 16) == 0) {
            *out = fake.dd[i].info;
            return WP_OK;
        }
    }
    *out = fake.dd_default;
    return WP_OK;
}

static void f_power_clocks(uint64_t *tick_ms, uint64_t *unbiased_100ns, uint64_t *now_ft)
{
    *tick_ms = fake.power_tick_ms;
    *unbiased_100ns = fake.power_unbiased_100ns;
    *now_ft = fake.power_now_ft;
}

static wp_status f_power_read(uint64_t ms_back, uint64_t stop_at_start_ft, pl_event *out, size_t cap,
                              pl_read_result *res)
{
    size_t i;
    (void)ms_back;
    (void)stop_at_start_ft;
    fake.power_reads++;
    memset(res, 0, sizeof *res);
    res->error = fake.power_error;
    res->log_oldest_ft = fake.power_log_oldest_ft;
    if (fake.power_status != WP_OK || fake.power_error != 0u) return fake.power_status;
    for (i = 0; i < fake.power_event_count && i < cap; i++) out[i] = fake.power_events[i];
    res->count = i;
    res->scanned = i;
    return WP_OK;
}

/* Phase 12a: the same invented names as the fake event reader. */
static void f_pc_names(ev_names *out)
{
    static const ev_names fake_pc = {{"FAKEPC", "fakepc", ""}};
    *out = fake_pc;
}

const collector_ops collector_ops_fake = {
    f_now_ms,
    f_sleep_ms,
    f_pdh_open,
    f_pdh_collect,
    f_pdh_read,
    f_pdh_close,
    f_proc_snapshot,
    f_sys_snapshot,
    f_events_read,
    f_services_read,
    f_foreground_pid,
    f_process_info,
    f_thread_modules,
    f_volumes_read,
    f_power_plan_read,
    f_gpu_adapters_read,
    f_gpu_vendor_for,
    f_cpu_topology_read,
    f_netif_read,
    f_endpoints_read,
    f_drive_list_read,
    f_wmi_read,
    f_startup_read,
    f_svc_cfg_read,
    f_command_line,
    f_file_version,
    f_wifi_read,
    f_netroute_read,
    f_speed_duplex_read,
    f_driver_read,
    f_power_clocks,
    f_power_read,
    f_pc_names,
};
