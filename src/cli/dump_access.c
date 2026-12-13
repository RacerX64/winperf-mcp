/*
 * dump_access.c - `--dump access`: what Windows lets this server read about each process
 * with PROCESS_QUERY_LIMITED_INFORMATION, and a probe of the opt-in thread-module path.
 * The measurement behind process_detail's degraded[] (COLLECTOR_NOTES section 7).
 *
 * Phase 9 (Issue #4): each process's command line through the same right, reported only as
 * its length and an FNV-1a 32 hash, never as text, so the output can be compared with
 * Win32_Process (tests/oracle/compare_cmdline.ps1) without a password or token landing in a
 * file. Length and hash cover the visible part only: up to the first NUL (proc_cmdline.h).
 *
 * Arguments:
 *   pid          0   one process only (0 = every process)
 *   probe_pid    0   the process whose threads the start-module probe uses (0 = this server)
 *   units_pid    0   one pid whose raw UTF-16 units are listed (0 = none). Only for a process
 *                    the owner names, whose command line is known not to be secret: the units
 *                    ARE the text, including anything after a NUL.
 *   units_from   0   first unit listed
 *   units_count  64  how many (1-128)
 *
 * No sampling window: one process snapshot, then one OpenProcess per process.
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump.h"
#include "core/platform.h"
#include "core/proc_cmdline.h"
#include "core/proc_info.h"
#include "core/proc_snapshot.h"

const char *const access_keys[] = {"pid", "probe_pid", "units_pid", "units_from", "units_count"};
const size_t access_key_count = sizeof access_keys / sizeof access_keys[0];

#define PROBE_THREADS 6u
#define MAX_ERROR_KINDS 16u

/* A small tally of Win32 error codes, for the summary. */
typedef struct tally {
    uint32_t ok;
    uint32_t codes[MAX_ERROR_KINDS];
    uint32_t counts[MAX_ERROR_KINDS];
    size_t kinds;
    uint32_t other;  /* codes beyond MAX_ERROR_KINDS distinct ones */
} tally;

static void count(tally *t, const pi_field *f)
{
    size_t i;
    if (f->ok) {
        t->ok++;
        return;
    }
    for (i = 0; i < t->kinds; i++) {
        if (t->codes[i] == f->error) {
            t->counts[i]++;
            return;
        }
    }
    if (t->kinds < MAX_ERROR_KINDS) {
        t->codes[t->kinds] = f->error;
        t->counts[t->kinds++] = 1;
    } else {
        t->other++;
    }
}

static yyjson_mut_val *tally_json_fmt(yyjson_mut_doc *doc, const tally *t, const char *fmt)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    yyjson_mut_val *errors = yyjson_mut_obj(doc);
    size_t i;
    char key[16];
    if (o == NULL || errors == NULL) {
        return NULL;
    }
    for (i = 0; i < t->kinds; i++) {
        yyjson_mut_val *k;
        (void)snprintf(key, sizeof key, fmt, (unsigned)t->codes[i]);
        /* yyjson_mut_obj_add_uint would keep a pointer to `key`, a buffer reused on the
         * next turn of the loop: copy the key into the document instead. */
        k = yyjson_mut_strcpy(doc, key);
        if (k == NULL || !yyjson_mut_obj_add(errors, k, yyjson_mut_uint(doc, t->counts[i]))) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "ok", t->ok) || !yyjson_mut_obj_add_val(doc, o, "errors", errors) ||
        !yyjson_mut_obj_add_uint(doc, o, "other_errors", t->other)) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *tally_json(yyjson_mut_doc *doc, const tally *t)
{
    return tally_json_fmt(doc, t, "%u");
}

/* "image_path": "C:\\..." or null, plus "image_path_error": code or null. */
static bool add_field(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *err_key,
                      const pi_field *f, yyjson_mut_val *value)
{
    return yyjson_mut_obj_add_val(doc, o, key, f->ok && value != NULL ? value : yyjson_mut_null(doc)) &&
           (f->ok ? yyjson_mut_obj_add_null(doc, o, err_key) : yyjson_mut_obj_add_uint(doc, o, err_key, f->error));
}

static yyjson_mut_val *hex(yyjson_mut_doc *doc, uint64_t v)
{
    char buf[24];
    (void)snprintf(buf, sizeof buf, "0x%llX", (unsigned long long)v);
    return yyjson_mut_strcpy(doc, buf);
}

/* Eight hex digits, so the oracle script can compare the text exactly. */
static yyjson_mut_val *hex32(yyjson_mut_doc *doc, uint32_t v)
{
    char buf[16];
    (void)snprintf(buf, sizeof buf, "0x%08X", (unsigned)v);
    return yyjson_mut_strcpy(doc, buf);
}

/* The units probe for one named pid: Windows' Length and MaximumLength, the first NUL, the
 * number of NULs, and units [from, from + count) as hex with the ASCII character if printable. */
static yyjson_mut_val *units_json(dump_ctx *ctx, const proc_snapshot *s, uint32_t pid, uint32_t from, uint32_t n)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *list = yyjson_mut_arr(doc);
    const proc_entry *p = NULL;
    proc_cmdline c;
    uint32_t i, nuls = 0;
    size_t k;

    for (k = 0; k < s->proc_count; k++) {
        if (s->procs[k].pid == pid) {
            p = &s->procs[k];
        }
    }
    if (o == NULL || list == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", pid)) {
        return NULL;
    }
    if (p == NULL) {
        return yyjson_mut_obj_add_str(doc, o, "error", "units pid not found") ? o : NULL;
    }
    if (proc_cmdline_read(ctx->arena, pid, p->create_time_100ns, PC_WANT_RAW, 0u, &c) != WP_OK) {
        return NULL;
    }
    if (!yyjson_mut_obj_add_strcpy(doc, o, "name", p->name) ||
        !yyjson_mut_obj_add_str(doc, o, "stage", pc_stage_name(c.stage))) {
        return NULL;
    }
    if (c.stage != PC_STAGE_DONE) {
        return o;
    }
    for (i = 0; i < c.length_units; i++) {
        nuls += c.raw[i] == 0u ? 1u : 0u;
    }
    for (i = from; i < c.length_units && i - from < n; i++) {
        yyjson_mut_val *u = yyjson_mut_obj(doc);
        char ch[2];
        bool printable = c.raw[i] >= 0x20u && c.raw[i] <= 0x7Eu;
        ch[0] = (char)c.raw[i];
        ch[1] = '\0';
        if (u == NULL || !yyjson_mut_obj_add_uint(doc, u, "i", i) ||
            !yyjson_mut_obj_add_val(doc, u, "hex", hex32(doc, c.raw[i])) ||
            !(printable ? yyjson_mut_obj_add_strcpy(doc, u, "ch", ch) : yyjson_mut_obj_add_null(doc, u, "ch")) ||
            !yyjson_mut_arr_append(list, u)) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "length_units", c.length_units) ||
        !yyjson_mut_obj_add_uint(doc, o, "maximum_length_bytes", c.max_length_bytes) ||
        !(c.first_nul != PC_NO_NUL ? yyjson_mut_obj_add_uint(doc, o, "first_nul", c.first_nul)
                                   : yyjson_mut_obj_add_null(doc, o, "first_nul")) ||
        !yyjson_mut_obj_add_uint(doc, o, "nul_count", nuls) ||
        !yyjson_mut_obj_add_uint(doc, o, "visible_chars", c.chars) ||
        !yyjson_mut_obj_add_val(doc, o, "visible_fnv32", hex32(doc, c.fnv32)) ||
        !yyjson_mut_obj_add_val(doc, o, "units", list)) {
        return NULL;
    }
    return o;
}

/* command_line_stage, _error (hex: an NTSTATUS or a Win32 error), _chars and _fnv32. */
static bool add_cmdline(yyjson_mut_doc *doc, yyjson_mut_val *o, const proc_cmdline *c)
{
    bool done = c->stage == PC_STAGE_DONE;
    bool has_error = c->stage == PC_STAGE_OPEN || c->stage == PC_STAGE_QUERY;
    return yyjson_mut_obj_add_str(doc, o, "command_line_stage", pc_stage_name(c->stage)) &&
           yyjson_mut_obj_add_val(doc, o, "command_line_error", has_error ? hex32(doc, c->error) : yyjson_mut_null(doc)) &&
           yyjson_mut_obj_add_val(doc, o, "command_line_chars", done ? yyjson_mut_uint(doc, c->chars) : yyjson_mut_null(doc)) &&
           yyjson_mut_obj_add_val(doc, o, "command_line_fnv32", done ? hex32(doc, c->fnv32) : yyjson_mut_null(doc));
}

static yyjson_mut_val *info_json(yyjson_mut_doc *doc, const proc_entry *p, const proc_info *in, const proc_cmdline *c)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    yyjson_mut_val *power = NULL;
    const char *prio = in->priority.ok ? pi_priority_name(in->priority_class) : NULL;
    if (o == NULL) {
        return NULL;
    }
    if (in->power.ok) {
        power = yyjson_mut_obj(doc);
        if (power == NULL || !yyjson_mut_obj_add_uint(doc, power, "version", in->power_version) ||
            !yyjson_mut_obj_add_val(doc, power, "control_mask", hex(doc, in->power_control_mask)) ||
            !yyjson_mut_obj_add_val(doc, power, "state_mask", hex(doc, in->power_state_mask))) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "pid", p->pid) || !yyjson_mut_obj_add_strcpy(doc, o, "name", p->name) ||
        !yyjson_mut_obj_add_uint(doc, o, "session", p->session_id) ||
        !(in->open_error != 0 ? yyjson_mut_obj_add_uint(doc, o, "open_error", in->open_error)
                              : yyjson_mut_obj_add_null(doc, o, "open_error")) ||
        !yyjson_mut_obj_add_bool(doc, o, "same_process", in->same_process) ||
        !add_field(doc, o, "image_path", "image_path_error", &in->image,
                   in->image_path != NULL ? yyjson_mut_strcpy(doc, in->image_path) : NULL) ||
        !add_field(doc, o, "package", "package_error", &in->package,
                   in->packaged ? yyjson_mut_strcpy(doc, in->package_full_name) : yyjson_mut_str(doc, "(none)")) ||
        !add_field(doc, o, "priority_class", "priority_error", &in->priority,
                   prio != NULL ? yyjson_mut_str(doc, prio) : hex(doc, in->priority_class)) ||
        !add_field(doc, o, "affinity_mask", "affinity_error", &in->affinity, hex(doc, in->affinity_mask)) ||
        !add_field(doc, o, "power_throttling", "power_error", &in->power, power) || !add_cmdline(doc, o, c)) {
        return NULL;
    }
    return o;
}

/* The start-module probe: the same threads, once with each thread right. */
static yyjson_mut_val *probe_json(dump_ctx *ctx, const proc_snapshot *s, uint32_t pid)
{
    static const struct { const char *name; uint32_t right; } rights[] = {
        {"THREAD_QUERY_LIMITED_INFORMATION", PI_THREAD_QUERY_LIMITED_INFORMATION},
        {"THREAD_QUERY_INFORMATION", PI_THREAD_QUERY_INFORMATION},
    };
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *list = yyjson_mut_arr(doc);
    const proc_entry *p = NULL;
    thread_module mods[PROBE_THREADS];
    size_t i, r, n;

    if (o == NULL || list == NULL) {
        return NULL;
    }
    for (i = 0; i < s->proc_count; i++) {
        if (s->procs[i].pid == pid) {
            p = &s->procs[i];
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "pid", pid) || !yyjson_mut_obj_add_val(doc, o, "by_right", list)) {
        return NULL;
    }
    if (p == NULL) {
        return yyjson_mut_obj_add_str(doc, o, "error", "probe pid not found") ? o : NULL;
    }
    n = p->thread_count < PROBE_THREADS ? p->thread_count : PROBE_THREADS;
    for (r = 0; r < sizeof rights / sizeof rights[0]; r++) {
        yyjson_mut_val *entry = yyjson_mut_obj(doc), *threads = yyjson_mut_arr(doc);
        for (i = 0; i < n; i++) {
            mods[i].tid = s->threads[p->first_thread + i].tid;
        }
        if (entry == NULL || threads == NULL || proc_thread_modules(ctx->arena, pid, rights[r].right, mods, n) != WP_OK) {
            return NULL;
        }
        for (i = 0; i < n; i++) {
            yyjson_mut_val *t = yyjson_mut_obj(doc);
            if (t == NULL || !yyjson_mut_obj_add_uint(doc, t, "tid", mods[i].tid) ||
                !yyjson_mut_obj_add_str(doc, t, "stage", pi_stage_name(mods[i].stage)) ||
                !yyjson_mut_obj_add_uint(doc, t, "error", mods[i].error) ||
                !(mods[i].module != NULL ? yyjson_mut_obj_add_strcpy(doc, t, "module", mods[i].module)
                                         : yyjson_mut_obj_add_null(doc, t, "module")) ||
                !yyjson_mut_arr_append(threads, t)) {
                return NULL;
            }
        }
        if (!yyjson_mut_obj_add_str(doc, entry, "right", rights[r].name) ||
            !yyjson_mut_obj_add_val(doc, entry, "threads", threads) || !yyjson_mut_arr_append(list, entry)) {
            return NULL;
        }
    }
    return o;
}

wp_status dump_access(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    uint32_t only_pid = 0, probe_pid = 0, units_pid = 0, units_from = 0, units_count = 64, nul_cut = 0;
    proc_snapshot s;
    yyjson_mut_val *list, *summary;
    tally t_open, t_image, t_package, t_priority, t_affinity, t_power, t_cmd;
    uint32_t listed = 0, not_same = 0;
    size_t i;
    wp_status st;

    if ((st = dump_arg_uint(ctx, "pid", 0, 0, 0xFFFFFFFFu, &only_pid)) != WP_OK ||
        (st = dump_arg_uint(ctx, "probe_pid", 0, 0, 0xFFFFFFFFu, &probe_pid)) != WP_OK ||
        (st = dump_arg_uint(ctx, "units_pid", 0, 0, 0xFFFFFFFFu, &units_pid)) != WP_OK ||
        (st = dump_arg_uint(ctx, "units_from", 0, 0, 32767u, &units_from)) != WP_OK ||
        (st = dump_arg_uint(ctx, "units_count", 64, 1, 128, &units_count)) != WP_OK) {
        return st;
    }
    if (probe_pid == 0) {
        probe_pid = platform_pid();
    }
    if ((st = proc_snapshot_take(ctx->arena, &s)) != WP_OK) {
        return st;
    }
    memset(&t_open, 0, sizeof t_open);
    t_image = t_package = t_priority = t_affinity = t_power = t_cmd = t_open;
    list = yyjson_mut_arr(doc);
    summary = yyjson_mut_obj(doc);
    if (list == NULL || summary == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < s.proc_count; i++) {
        const proc_entry *p = &s.procs[i];
        proc_info in;
        proc_cmdline cmd;
        pi_field opened;
        if (only_pid != 0 && p->pid != only_pid) {
            continue;
        }
        if ((st = proc_info_read(ctx->arena, p->pid, p->create_time_100ns, &in)) != WP_OK) {
            return st;
        }
        opened.ok = in.open_error == 0;
        opened.error = in.open_error;
        count(&t_open, &opened);
        if (in.open_error == 0 && !in.same_process) {
            not_same++;
        } else if (in.open_error == 0) {
            count(&t_image, &in.image);
            count(&t_package, &in.package);
            count(&t_priority, &in.priority);
            count(&t_affinity, &in.affinity);
            count(&t_power, &in.power);
        }
        /* Its own handle, the same right; the text is never asked for (want_text false). */
        if ((st = proc_cmdline_read(ctx->arena, p->pid, p->create_time_100ns, 0u, 0u, &cmd)) != WP_OK) {
            return st;
        }
        if (cmd.stage == PC_STAGE_DONE || cmd.stage == PC_STAGE_QUERY) {
            pi_field f;
            f.ok = cmd.stage == PC_STAGE_DONE;
            f.error = cmd.error;
            count(&t_cmd, &f); /* only processes the right opened: did the class answer? */
            nul_cut += cmd.nul_cut ? 1u : 0u;
        } else if (cmd.stage == PC_STAGE_MALFORMED || cmd.stage == PC_STAGE_UNAVAILABLE) {
            t_cmd.other++;
        }
        if (!yyjson_mut_arr_append(list, info_json(doc, p, &in, &cmd))) {
            return WP_ERR_NOMEM;
        }
        listed++;
    }
    if (!yyjson_mut_obj_add_uint(doc, summary, "processes", listed) ||
        !yyjson_mut_obj_add_uint(doc, summary, "pid_reused_before_open", not_same) ||
        !yyjson_mut_obj_add_val(doc, summary, "open_limited", tally_json(doc, &t_open)) ||
        !yyjson_mut_obj_add_val(doc, summary, "image_path", tally_json(doc, &t_image)) ||
        !yyjson_mut_obj_add_val(doc, summary, "package", tally_json(doc, &t_package)) ||
        !yyjson_mut_obj_add_val(doc, summary, "priority_class", tally_json(doc, &t_priority)) ||
        !yyjson_mut_obj_add_val(doc, summary, "affinity_mask", tally_json(doc, &t_affinity)) ||
        !yyjson_mut_obj_add_val(doc, summary, "power_throttling", tally_json(doc, &t_power)) ||
        !yyjson_mut_obj_add_val(doc, summary, "command_line", tally_json_fmt(doc, &t_cmd, "0x%08X")) ||
        !yyjson_mut_obj_add_uint(doc, summary, "command_line_nul_cut", nul_cut) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "summary", summary) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "thread_probe", probe_json(ctx, &s, probe_pid)) ||
        !(units_pid == 0 ? yyjson_mut_obj_add_null(doc, ctx->root, "command_line_units")
                         : yyjson_mut_obj_add_val(doc, ctx->root, "command_line_units",
                                                  units_json(ctx, &s, units_pid, units_from, units_count))) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "processes", list)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
