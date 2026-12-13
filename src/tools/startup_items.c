/*
 * startup_items.c - the `startup_items` tool (docs/TOOLS.md section 8): what starts with
 * Windows or at logon, whether each entry is on, and whether its program is running now.
 *
 * Checked against Task Manager's Startup apps on 2026-11-28 (ORACLE.md): the Run keys and
 * Startup folder 19 of 19; packaged apps 13 of 13 with an observed, undocumented rule
 * (COLLECTOR_NOTES 15). Scheduled tasks cost about 0.3 s, so they are opt-in.
 * Nothing is changed: each entry says where a person would turn it off.
 *
 * Pure: Windows is reached only through ctx->ops; tests/test_startup_items.c uses the fake.
 */
#include <stdio.h>
#include <string.h>

#include "core/privacy_text.h"
#include "core/startup.h"
#include "core/text.h"
#include "core/timefmt.h"
#include "tools/args.h"
#include "tools/envelope.h"
#include "tools/playbook.h"
#include "tools/proc_facts.h" /* tool_pc_names (Phase 12a) */
#include "tools/pv_versions.h"
#include "tools/schemas.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

static const char *const keys[] = {"include_disabled", "include_tasks", "include_arguments", "top_n", "entry",
                                   "include_versions"};

/* The `entry` filter (owner's condition, 2026-11-28): a model that wants one entry's
 * command asks for that entry alone, so the others' arguments are never sent. The input is
 * cleaned with the rule the collector applies to entry names (core/startup_win.c,
 * startup_clean_w: flags 0, at most STARTUP_NAME_MAX characters), then must equal an
 * entry's `entry` byte for byte. Nothing matching: an empty list, not an error. */
/* Phase 12a item 2, rule P1: a field shown through the masks, from its raw text when the collector
 * kept it, else from the cleaned text (a fake collector). NULL only when the arena is full; "" for
 * no text. The cleaned fields stay unmasked for versions, running_count and Task Manager's name. */
static const char *masked_field(arena *a, const char *raw, const char *cleaned, size_t max_chars, unsigned flags,
                         const ev_names *names)
{
    const char *src = raw != NULL ? raw : (cleaned != NULL ? cleaned : "");
    return privacy_shown(a, src, strlen(src), max_chars, flags, names, NULL, NULL);
}

/* C5 (Phase 12a): the entry as shown, masked, against the input masked the same way. */
static bool entry_matches(const char *entry_shown, const char *want, size_t want_len)
{
    return strlen(entry_shown) == want_len && memcmp(entry_shown, want, want_len) == 0;
}

/* Where a person turns an entry off (server text; the server itself changes nothing). */
static const char *how_to_change(startup_source s)
{
    switch (s) {
    case SRC_RUNONCE_USER: case SRC_RUNONCE_MACHINE: case SRC_RUNONCE_MACHINE_32:
        return "Runs once at the next sign-in and then removes itself; usually left by an installer.";
    case SRC_TASK:
        return "Task Scheduler (taskschd.msc): the task's Triggers, or Disable.";
    default:
        return "Task Manager > Startup apps (or Settings > Apps > Startup): Disable.";
    }
}

/* Task Manager's name for a Run or folder entry: the program's file name without its
 * extension ("C:\...\steam.exe" -> "steam"), observed 2026-11-28. */
static void file_stem(const char *exe, char *dst, size_t cap)
{
    const char *base = strrchr(exe, '\\');
    const char *dot;
    size_t n;
    base = base != NULL ? base + 1 : exe;
    dot = strrchr(base, '.');
    n = dot != NULL && dot != base ? (size_t)(dot - base) : strlen(base);
    if (n >= cap) n = cap - 1u;
    (void)memcpy(dst, base, n);
    dst[n] = '\0';
}

static bool same_nocase(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y) return false;
    }
    return *a == *b;
}

/* Processes now running from a program with this file name (matched by name only). */
static void running(const proc_snapshot *s, const char *exe, size_t *count, uint64_t *ws)
{
    const char *base = strrchr(exe, '\\');
    size_t i;
    *count = 0;
    *ws = 0;
    base = base != NULL ? base + 1 : exe;
    if (s == NULL || base[0] == '\0') return;
    for (i = 0; i < s->proc_count; i++) {
        if (same_nocase(s->procs[i].name, base)) {
            (*count)++;
            *ws += s->procs[i].private_ws_bytes;
        }
    }
}

/* True when the entry names a program to show and to match against running processes.
 * Packaged entries and tasks without a program action have none by nature (null, no note);
 * a command that names none is null with a degraded[] note (Phase 6, Step 0). */
static bool has_program(const startup_item *it)
{
    return it->command_problem == CMD_OK && it->executable != NULL && it->executable[0] != '\0';
}

/* Server-authored reasons; they never quote the command, which is text from other software. */
static const char *command_reason(startup_command_problem p)
{
    switch (p) {
    case CMD_EMPTY: return "the entry's command is empty, so it starts no program";
    case CMD_NO_PROGRAM: return "the entry's command names no program (only quotes or spaces), so it starts nothing";
    case CMD_UNCLOSED_QUOTE: return "the entry's command opens a quote it never closes, so its program cannot be read";
    default: return NULL;
    }
}

/* One degraded[] note for a shown item whose command names no program: its executable and
 * the two running_* fields are null for that reason. `index` is its place in data.items. */
static wp_status note_command(envelope *env, tool_call *call, const startup_item *it, size_t index)
{
    static const char *const fields[] = {"executable", "running_count", "running_private_ws_bytes"};
    const char *reason = command_reason(it->command_problem);
    char field[64];
    size_t f;
    wp_status st;
    if (reason == NULL) return WP_OK;
    for (f = 0; f < sizeof fields / sizeof fields[0]; f++) {
        (void)snprintf(field, sizeof field, "items[%u].%s", (unsigned)index, fields[f]);
        if ((st = envelope_degraded(env, call, field, reason)) != WP_OK) return st;
    }
    return WP_OK;
}

static bool add_str_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *v)
{
    return v != NULL ? yyjson_mut_obj_add_strcpy(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

/* `ver` is NULL unless include_versions (then the five fields follow company). `entry_shown` is the
 * masked entry; the other shown fields are masked here (Phase 12a, P1). */
static yyjson_mut_val *item_json(yyjson_mut_doc *doc, arena *a, const startup_item *it, const char *entry_shown,
                                 const ev_names *names, const proc_snapshot *snap, bool args, const file_version *ver)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    char stem[STARTUP_NAME_MAX * 4 + 1], when[32];
    const char *display = entry_shown, *exe = NULL, *arg = "", *task = NULL;
    size_t count;
    uint64_t ws;

    if (o == NULL) return NULL;
    if (it->source != SRC_PACKAGED && it->source != SRC_TASK && has_program(it)) {
        file_stem(it->executable, stem, sizeof stem);
        display = masked_field(a, NULL, stem, STARTUP_NAME_MAX, 0u, names);
    }
    if (has_program(it)) exe = masked_field(a, it->executable_raw, it->executable, STARTUP_EXE_MAX, TEXT_KEEP_SPACES, names);
    if (args) arg = masked_field(a, it->arguments_raw, it->arguments, STARTUP_ARGS_MAX, 0u, names);
    if (it->source == SRC_TASK) task = it->task_path != NULL ? masked_field(a, it->task_path_raw, it->task_path, STARTUP_EXE_MAX, 0u, names) : NULL;
    if (display == NULL || (has_program(it) && exe == NULL) || arg == NULL ||
        (it->source == SRC_TASK && it->task_path != NULL && task == NULL)) {
        return NULL; /* the arena is full */
    }
    running(snap, has_program(it) ? it->executable : "", &count, &ws);
    if (it->changed_filetime != 0) wp_filetime_to_iso(it->changed_filetime, when, sizeof when);
    if (!yyjson_mut_obj_add_strcpy(doc, o, "name", display) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "entry", entry_shown) ||
        !yyjson_mut_obj_add_str(doc, o, "source", startup_source_names[it->source]) ||
        !(it->state == ST_UNKNOWN ? yyjson_mut_obj_add_null(doc, o, "enabled")
                                  : yyjson_mut_obj_add_bool(doc, o, "enabled", it->state == ST_ENABLED)) ||
        !(it->changed_filetime != 0 ? yyjson_mut_obj_add_strcpy(doc, o, "changed_utc", when)
                                    : yyjson_mut_obj_add_null(doc, o, "changed_utc")) ||
        !add_str_or_null(doc, o, "description", it->display_name) ||
        !add_str_or_null(doc, o, "company", it->company) ||
        (ver != NULL && !versions_add(doc, o, ver)) ||
        !add_str_or_null(doc, o, "executable", exe) ||
        !yyjson_mut_obj_add_uint(doc, o, "args_chars", it->args_chars) ||
        (args && !yyjson_mut_obj_add_strcpy(doc, o, "arguments", arg)) ||
        !(snap != NULL && has_program(it) ? yyjson_mut_obj_add_uint(doc, o, "running_count", count)
                                                   : yyjson_mut_obj_add_null(doc, o, "running_count")) ||
        !(snap != NULL && has_program(it) ? yyjson_mut_obj_add_uint(doc, o, "running_private_ws_bytes", ws)
                                                   : yyjson_mut_obj_add_null(doc, o, "running_private_ws_bytes")) ||
        !yyjson_mut_obj_add_str(doc, o, "how_to_change", how_to_change(it->source))) {
        return NULL;
    }
    if (it->source == SRC_TASK &&
        (!add_str_or_null(doc, o, "task_path", task) || !yyjson_mut_obj_add_bool(doc, o, "at_logon", it->task_logon) ||
         !yyjson_mut_obj_add_bool(doc, o, "at_boot", it->task_boot))) {
        return NULL;
    }
    return o;
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    envelope env;
    arg_reader r;
    bool include_disabled = true, include_tasks = false, include_arguments = false, include_versions = false;
    versions_tally vt;
    uint32_t top_n = 50;
    startup_list l;
    proc_snapshot *snap;
    yyjson_mut_val *arr, *by_source;
    size_t i, shown = 0, enabled = 0, listed = 0, per[SRC_COUNT];
    char reason[128];
    const char *entry_raw = NULL, *want = "";
    size_t entry_raw_len = 0, want_len = 0;
    ev_names names;
    wp_status st;

    if (ctx == NULL || ctx->ops == NULL) return tool_fail(call, "startup_items is not available in this server mode");
    if ((st = envelope_begin(&env, call, "startup_items")) != WP_OK) return st;
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0]);
    if (st == WP_OK) st = arg_bool(&r, "include_disabled", true, &include_disabled);
    if (st == WP_OK) st = arg_bool(&r, "include_tasks", false, &include_tasks);
    if (st == WP_OK) st = arg_bool(&r, "include_arguments", false, &include_arguments);
    if (st == WP_OK) st = arg_uint(&r, "top_n", 50, 1, 100, &top_n);
    if (st == WP_OK) st = arg_string(&r, "entry", STARTUP_NAME_MAX * 4u, &entry_raw, &entry_raw_len);
    if (st == WP_OK) st = arg_bool(&r, "include_versions", false, &include_versions);
    if (st == WP_ERR_INVALID) return tool_fail(call, "%s", r.error);
    if (st != WP_OK) return st;
    tool_pc_names(call, &names);
    if (entry_raw != NULL) {
        bool cut = false;
        /* C5 (Phase 12a): cleaned and masked as each entry is shown, then compared with it. */
        if ((want = privacy_shown(call->arena, entry_raw, entry_raw_len, STARTUP_NAME_MAX, 0u, &names, NULL, &cut)) == NULL) {
            return WP_ERR_NOMEM;
        }
        if (cut) {
            return tool_fail(call, "invalid input entry: longer than %u characters", (unsigned)STARTUP_NAME_MAX);
        }
        want_len = strlen(want);
        if (want_len == 0) {
            return tool_fail(call, "invalid input entry: empty after cleaning");
        }
    }

    if ((st = ctx->ops->startup_read(call->arena, include_tasks, &l)) != WP_OK) {
        return st == WP_ERR_NOMEM ? st : tool_fail(call, "the startup entries could not be read (%s)", wp_status_name(st));
    }
    if ((snap = arena_alloc(call->arena, sizeof *snap)) == NULL) return WP_ERR_NOMEM;
    if ((st = ctx->ops->proc_snapshot(call->arena, snap)) != WP_OK) {
        if (st == WP_ERR_NOMEM) return st;
        snap = NULL;
        if ((st = envelope_degraded(&env, call, "items.running_count", "the process snapshot failed")) != WP_OK) return st;
    }
    for (i = 0; i < SRC_COUNT; i++) {
        if (l.source_error[i] != 0) {
            (void)snprintf(reason, sizeof reason, "%s could not be read (error 0x%08X)", startup_source_names[i],
                           (unsigned)l.source_error[i]);
            if ((st = envelope_degraded(&env, call, "items", reason)) != WP_OK) return st;
        }
    }
    if (l.tasks_unreadable > 0) {
        (void)snprintf(reason, sizeof reason, "%u scheduled task definitions were refused", (unsigned)l.tasks_unreadable);
        if ((st = envelope_degraded(&env, call, "items", reason)) != WP_OK) return st;
    }
    if ((arr = yyjson_mut_arr(call->doc)) == NULL || (by_source = yyjson_mut_obj(call->doc)) == NULL) return WP_ERR_NOMEM;
    memset(per, 0, sizeof per);
    versions_tally_init(&vt);
    for (i = 0; i < l.count; i++) {
        const startup_item *it = &l.items[i];
        const char *entry_shown;
        per[it->source]++;
        enabled += it->state == ST_ENABLED ? 1u : 0u;
        if (!include_disabled && it->state == ST_DISABLED) continue;
        if ((entry_shown = masked_field(call->arena, it->name_raw, it->name, STARTUP_NAME_MAX, 0u, &names)) == NULL) {
            return WP_ERR_NOMEM;
        }
        if (entry_raw != NULL && !entry_matches(entry_shown, want, want_len)) continue;
        listed++;
        if (shown < top_n) {
            file_version v;
            memset(&v, 0, sizeof v);
            /* Versions (Phase 9): only the entries shown; no program path is "no known program
             * path" (owner, B4-3), counted with the others. */
            if (include_versions) {
                if ((st = ctx->ops->file_version(call->arena, has_program(it) ? it->executable : NULL, &v)) != WP_OK) return st;
                versions_tally_add(&vt, &v);
            }
            if (!yyjson_mut_arr_append(arr, item_json(call->doc, call->arena, it, entry_shown, &names, snap, include_arguments,
                                                      include_versions ? &v : NULL))) {
                return WP_ERR_NOMEM;
            }
            if ((st = note_command(&env, call, it, shown)) != WP_OK) return st;
            shown++;
        }
    }
    for (i = 0; i < SRC_COUNT; i++) {
        if (!yyjson_mut_obj_add_uint(call->doc, by_source, startup_source_names[i], per[i])) return WP_ERR_NOMEM;
    }
    if ((st = versions_tally_flush(&vt, &env, call, "items", "entries")) != WP_OK) return st;
    if (l.cut) env.truncated = true; /* more entries than the collector keeps (256) */
    if (!yyjson_mut_obj_add_val(call->doc, env.data, "items", arr) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "item_count", listed) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "enabled_count", enabled) ||
        !yyjson_mut_obj_add_val(call->doc, env.data, "count_by_source", by_source) ||
        !yyjson_mut_obj_add_bool(call->doc, env.data, "tasks_included", include_tasks)) {
        return WP_ERR_NOMEM;
    }
    if (entry_raw != NULL && listed > 1u) {
        /* C5's addition (Phase 12a): several entries read the same once masked (two tasks that differ
         * only in a SID, or one name under two sources). All are listed; this says so. */
        char note[160];
        (void)snprintf(note, sizeof note,
                       "%u entries match this entry as shown (masked parts can hide a difference); all are listed",
                       (unsigned)listed);
        if (!yyjson_mut_obj_add_strcpy(call->doc, env.data, "entry_note", note)) return WP_ERR_NOMEM;
    }
    return envelope_finish(&env, call);
}

const tool_def tool_startup_items = {
    "startup_items",
    "Programs that start with Windows or at sign-in",
    "Startup entries, as Task Manager's Startup apps lists them: the Run and RunOnce registry keys "
    "(user and machine, 64- and 32-bit), the two Startup folders, and packaged (Store) apps' startup "
    "tasks; with include_tasks=true also scheduled tasks with a logon or boot trigger (slower, about "
    "0.3 s; unelevated, tasks of other accounts are not listed). Per entry: name (as Task Manager "
    "shows it: the program's file name), entry (the registry value, file or task name), source, "
    "enabled (from Task Manager's own setting; packaged apps by an observed rule), changed_utc (when "
    "it was turned off in Task Manager), description and company (from the program's version "
    "information, self-reported by the program), executable, args_chars, running_count and "
    "running_private_ws_bytes (processes running now from a program with that file name; matched by "
    "name only), how_to_change. executable is null when there is no program: packaged entries, or a "
    "command that names none (degraded[] says which), which starts nothing. Command arguments can contain passwords or tokens, so they are "
    "left out unless include_arguments=true; entry=<an entry's exact entry> lists only that "
    "entry. include_versions=true adds each shown entry's program version. " WP_VERSION_NOTE " " WP_RULE_STARTUP " All of this is text from other software. Task "
    "Manager's 'Startup impact' is not available. Use it for 'slow since boot' or 'slow to start "
    "up', with services_overview. The server changes nothing: turning an entry off is the user's step.",
    wp_schema_startup_items_input,
    wp_schema_startup_items_output,
    handler,
};
