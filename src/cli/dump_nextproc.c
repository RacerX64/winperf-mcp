/*
 * dump_nextproc.c - `--dump nextproc` (Phase 10, item 4, Issue #43): what watching for the next
 * process with a given name would cost, and how many short-lived ones it would catch, measured
 * before any contract (owner, 2026-12-04). Run in the front-end's place: unelevated, with the
 * user's own rights; no ETW (the service's session is the service's).
 *
 * For each round: one baseline snapshot, then a snapshot every `interval_ms` for `window_ms`.
 * Every process with the name that was not in the baseline is a catch: its command line is read
 * at once through the limited right (core/proc_cmdline.h), exactly as process_detail does, and
 * reported as stage, error, length and FNV-1a hash only. The text is never printed or kept.
 * A round keeps watching to the end of its window (the tool would stop at the first catch), so
 * the share caught can be compared with history's exact count for the same minutes.
 *
 * Arguments:
 *   name         (required)  one file name, history's rules (core/hist_name.h)
 *   interval_ms  50          between snapshot starts (10-1000)
 *   window_ms    10000       per round (1000-10000)
 *   rounds       3           (1-10)
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump.h"
#include "core/arena.h"
#include "core/hist_name.h"
#include "core/platform.h"
#include "core/proc_cmdline.h"
#include "core/proc_snapshot.h"
#include "core/timefmt.h"

const char *const nextproc_keys[] = {"name", "interval_ms", "window_ms", "rounds"};
const size_t nextproc_key_count = sizeof nextproc_keys / sizeof nextproc_keys[0];

#define SEEN_MAX 4096u   /* (pid, create time) pairs already known in a round */
#define CATCH_MAX 64u    /* catches reported per round; more are counted */

typedef struct seen {
    uint32_t pid;
    uint64_t create_100ns;
} seen;

static bool known(const seen *s, size_t n, uint32_t pid, uint64_t create)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (s[i].pid == pid && s[i].create_100ns == create) return true;
    }
    return false;
}

static yyjson_mut_val *hex32(yyjson_mut_doc *doc, uint32_t v)
{
    char buf[16];
    (void)snprintf(buf, sizeof buf, "0x%08X", (unsigned)v);
    return yyjson_mut_strcpy(doc, buf);
}

static const char *stage_name(pc_stage s)
{
    switch (s) {
    case PC_STAGE_DONE: return "done";
    case PC_STAGE_UNAVAILABLE: return "unavailable";
    case PC_STAGE_OPEN: return "open";
    case PC_STAGE_NOT_SAME: return "not_same";
    case PC_STAGE_QUERY: return "query";
    default: return "malformed";
    }
}

/* One round. Its own arena for each snapshot, freed at once: the round holds at most two. */
static wp_status round_run(dump_ctx *ctx, const char *name, uint32_t interval_ms, uint32_t window_ms,
                           yyjson_mut_val *out)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *catches = yyjson_mut_arr(doc);
    seen *s = arena_alloc(ctx->arena, SEEN_MAX * sizeof *s);
    size_t n = 0, caught = 0, i;
    uint32_t polls = 0, reads_done = 0, reads_failed = 0;
    uint64_t t0, t_end, cpu0, cpu1, snap_us_total = 0, snap_us_max = 0, gap_us_max = 0, last_start = 0;
    char start_utc[32], end_utc[32];
    proc_snapshot snap;
    arena a;

    if (catches == NULL || s == NULL) return WP_ERR_NOMEM;
    /* the baseline: every process with the name already running is not "next" */
    arena_init(&a, 32u << 20);
    if (proc_snapshot_take(&a, &snap) != WP_OK) {
        arena_free(&a);
        return WP_ERR_IO;
    }
    for (i = 0; i < snap.proc_count && n < SEEN_MAX; i++) {
        if (hist_name_equal(snap.procs[i].name, name)) {
            s[n].pid = snap.procs[i].pid;
            s[n].create_100ns = snap.procs[i].create_time_100ns;
            n++;
        }
    }
    wp_filetime_to_iso(snap.system_time_100ns, start_utc, sizeof start_utc);
    arena_free(&a);

    cpu0 = platform_process_cpu_us();
    t0 = platform_steady_us();
    t_end = t0 + (uint64_t)window_ms * 1000u;
    for (;;) {
        uint64_t due = t0 + (uint64_t)polls * interval_ms * 1000u, now = platform_steady_us(), ts, te;
        if (due >= t_end) break;
        if (due > now) proc_window_sleep((uint32_t)((due - now + 999u) / 1000u));
        arena_init(&a, 32u << 20);
        ts = platform_steady_us();
        if (proc_snapshot_take(&a, &snap) != WP_OK) {
            arena_free(&a);
            return WP_ERR_IO;
        }
        te = platform_steady_us();
        if (last_start != 0 && ts - last_start > gap_us_max) gap_us_max = ts - last_start;
        last_start = ts;
        polls++;
        snap_us_total += te - ts;
        if (te - ts > snap_us_max) snap_us_max = te - ts;
        for (i = 0; i < snap.proc_count; i++) {
            const proc_entry *p = &snap.procs[i];
            proc_cmdline c;
            uint64_t r0, r1;
            char created[32], detected[32];
            yyjson_mut_val *o;
            if (!hist_name_equal(p->name, name) || known(s, n, p->pid, p->create_time_100ns)) continue;
            if (n < SEEN_MAX) {
                s[n].pid = p->pid;
                s[n].create_100ns = p->create_time_100ns;
                n++;
            }
            caught++;
            r0 = platform_steady_us();
            if (proc_cmdline_read(&a, p->pid, p->create_time_100ns, 0u, 0u, &c) != WP_OK) {
                arena_free(&a);
                return WP_ERR_NOMEM;
            }
            r1 = platform_steady_us();
            if (c.stage == PC_STAGE_DONE) reads_done++;
            else reads_failed++;
            if (caught > CATCH_MAX) continue;
            wp_filetime_to_iso(p->create_time_100ns, created, sizeof created);
            wp_filetime_to_iso(snap.system_time_100ns, detected, sizeof detected);
            o = yyjson_mut_obj(doc);
            if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", p->pid) ||
                !yyjson_mut_obj_add_uint(doc, o, "parent_pid", p->parent_pid) ||
                !yyjson_mut_obj_add_strcpy(doc, o, "created_utc", created) ||
                !yyjson_mut_obj_add_strcpy(doc, o, "seen_utc", detected) ||
                !yyjson_mut_obj_add_int(doc, o, "seen_after_ms",
                                        snap.system_time_100ns >= p->create_time_100ns
                                            ? (int64_t)((snap.system_time_100ns - p->create_time_100ns) / 10000u)
                                            : -1) ||
                !yyjson_mut_obj_add_str(doc, o, "command_line_stage", stage_name(c.stage)) ||
                !yyjson_mut_obj_add_val(doc, o, "command_line_error", hex32(doc, c.error)) ||
                !(c.stage == PC_STAGE_DONE ? yyjson_mut_obj_add_uint(doc, o, "command_line_chars", c.chars)
                                           : yyjson_mut_obj_add_null(doc, o, "command_line_chars")) ||
                !yyjson_mut_obj_add_val(doc, o, "command_line_fnv32",
                                        c.stage == PC_STAGE_DONE ? hex32(doc, c.fnv32) : yyjson_mut_null(doc)) ||
                !yyjson_mut_obj_add_uint(doc, o, "read_us", r1 - r0) || !yyjson_mut_arr_append(catches, o)) {
                arena_free(&a);
                return WP_ERR_NOMEM;
            }
        }
        wp_filetime_to_iso(snap.system_time_100ns, end_utc, sizeof end_utc);
        arena_free(&a);
    }
    cpu1 = platform_process_cpu_us();
    {
        uint64_t wall = platform_steady_us() - t0;
        double cpu_ms = (double)(cpu1 - cpu0) / 1000.0;
        if (!yyjson_mut_obj_add_strcpy(doc, out, "start_utc", start_utc) ||
            !yyjson_mut_obj_add_strcpy(doc, out, "end_utc", polls > 0 ? end_utc : start_utc) ||
            !yyjson_mut_obj_add_uint(doc, out, "already_running", n - caught) ||
            !yyjson_mut_obj_add_uint(doc, out, "polls", polls) ||
            !yyjson_mut_obj_add_real(doc, out, "interval_ms_mean", polls > 1 ? (double)wall / 1000.0 / polls : 0.0) ||
            !yyjson_mut_obj_add_real(doc, out, "interval_ms_max", (double)gap_us_max / 1000.0) ||
            !yyjson_mut_obj_add_real(doc, out, "snapshot_ms_mean", polls > 0 ? (double)snap_us_total / 1000.0 / polls : 0.0) ||
            !yyjson_mut_obj_add_real(doc, out, "snapshot_ms_max", (double)snap_us_max / 1000.0) ||
            !yyjson_mut_obj_add_real(doc, out, "cpu_ms", cpu_ms) ||
            !yyjson_mut_obj_add_real(doc, out, "cpu_pct_of_one_core", wall > 0 ? cpu_ms * 100000.0 / (double)wall : 0.0) ||
            !yyjson_mut_obj_add_uint(doc, out, "caught", caught) ||
            !yyjson_mut_obj_add_uint(doc, out, "reads_done", reads_done) ||
            !yyjson_mut_obj_add_uint(doc, out, "reads_failed", reads_failed) ||
            !yyjson_mut_obj_add_val(doc, out, "catches", catches)) {
            return WP_ERR_NOMEM;
        }
    }
    return WP_OK;
}

wp_status dump_nextproc(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *rounds_arr = yyjson_mut_arr(doc);
    char **names = NULL, stored[HIST_NAME_MAX];
    size_t count = 0;
    uint32_t interval_ms, window_ms, rounds, k;
    const char *why = NULL;
    bool cut = false;
    wp_status st;

    if ((st = dump_arg_list(ctx, "name", 1, &names, &count)) != WP_OK) return st;
    if (count != 1 || !hist_name_parse(names[0], strlen(names[0]), stored, &cut, &why)) {
        (void)snprintf(ctx->error, sizeof ctx->error, "name: one process file name, e.g. name=cuepkg.exe%s%s",
                       why != NULL ? ": " : "", why != NULL ? why : "");
        return WP_ERR_INVALID;
    }
    if ((st = dump_arg_uint(ctx, "interval_ms", 50, 10, 1000, &interval_ms)) != WP_OK ||
        (st = dump_arg_uint(ctx, "window_ms", 10000, 1000, 10000, &window_ms)) != WP_OK ||
        (st = dump_arg_uint(ctx, "rounds", 3, 1, 10, &rounds)) != WP_OK) {
        return st;
    }
    if (rounds_arr == NULL || !yyjson_mut_obj_add_strcpy(doc, ctx->root, "name", names[0]) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "interval_ms", interval_ms) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms", window_ms)) {
        return WP_ERR_NOMEM;
    }
    for (k = 0; k < rounds; k++) {
        yyjson_mut_val *r = yyjson_mut_obj(doc);
        if (r == NULL) return WP_ERR_NOMEM;
        if ((st = round_run(ctx, names[0], interval_ms, window_ms, r)) != WP_OK) return st;
        if (!yyjson_mut_arr_append(rounds_arr, r)) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "rounds", rounds_arr) ? WP_OK : WP_ERR_NOMEM;
}
