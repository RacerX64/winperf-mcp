/*
 * dump_pathmasks.c - `--dump pathmasks`: the oracle for rule P1 (Phase 12a item 2, build\p12a-batch3.md;
 * the engineering team's conditions of 2026-12-06). With the caller's own rights it reads the texts P1
 * masks: every process's image path and command line, the startup entries with scheduled tasks, the
 * services' programs and arguments, and the WMI clients' sample operations of the last day. Each is
 * masked as the tools show it, one stage at a time so that every rule is counted (SIDs, instance IDs,
 * then ev_mask_accounts and ev_mask_addresses with their own counts), and checked against
 * ev_mask_text, the tools' single call (a mismatch must be 0).
 *
 * Per field it reports the values read and changed, the counts by rule, values that grew (must be 0),
 * distinct values before and after masking, and distinct program files before and after (image paths,
 * service and startup executables, the first token of a command line). Every hit of a rule other than
 * the profile folder (A3) and the SID is listed as a SHAPE: the masked text as shown, digits as '#', and
 * any word holding this PC's name, the account's name or the profile folder's name as <WORD>. The
 * unmasked text is never printed.
 *
 * Read-only, like every dump. No arguments.
 */
#include "cli/dump.h"

#include <windows.h>

#include <stdio.h>
#include <string.h>

#include "core/eventlog.h"
#include "core/privacy_text.h"
#include "core/proc_cmdline.h"
#include "core/proc_info.h"
#include "core/proc_snapshot.h"
#include "core/services_cfg.h"
#include "core/startup.h"
#include "core/text.h"
#include "core/wmi_activity.h"

#define RULES 8u
#define SET_CAP 8192u      /* distinct values kept per set (a power of two) */
#define SHAPES 60u
#define SHAPE_MAX 240u

static const char *const rule_names[RULES] = {"pc_account", "label_account", "profile", "email",
                                              "mac", "ipv6", "ipv4", "pc_name"};
enum { F_IMAGE, F_CMDLINE, F_ENTRY, F_EXE, F_ARGS, F_TASK, F_SVC_EXE, F_SVC_ARGS, F_WMI, FIELDS };
static const char *const field_names[FIELDS] = {
    "process_detail.image_path", "process_detail.command_line", "startup_items.entry (and name for tasks)",
    "startup_items.executable", "startup_items.arguments", "startup_items.task_path",
    "services_overview.executable", "services_overview.arguments", "wmi_activity.sample_operation"};

typedef struct hashset { uint64_t *v; size_t count; bool full; } hashset;

typedef struct pm_field {
    uint64_t values, changed, grew, mismatch, sids, ids, rule[RULES];
    hashset before, after, prog_before, prog_after;
} pm_field;

typedef struct pm_state {
    ev_names names;
    char account[3][128];      /* the account name, the profile folder's name (for <WORD>), "" if none */
    pm_field f[FIELDS];
    char shapes[SHAPES][SHAPE_MAX];
    char shape_field[SHAPES][48], shape_rules[SHAPES][96];
    size_t shape_count;
    uint64_t shapes_dropped;
} pm_state;

static uint64_t fnv(const char *p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ (uint8_t)(p[i] | (p[i] >= 'A' && p[i] <= 'Z' ? 0x20 : 0))) * 1099511628211ull;
    return h | 1u; /* never 0: 0 marks an empty slot */
}

static bool set_init(hashset *s, arena *a)
{
    s->v = arena_alloc(a, SET_CAP * sizeof s->v[0]);
    return s->v != NULL;
}

static void set_add(hashset *s, const char *p, size_t n)
{
    uint64_t h = fnv(p, n);
    size_t i = (size_t)h & (SET_CAP - 1u), k;
    for (k = 0; k < SET_CAP; k++, i = (i + 1u) & (SET_CAP - 1u)) {
        if (s->v[i] == h) return;
        if (s->v[i] == 0) {
            if (s->count + 1u >= SET_CAP / 2u) { s->full = true; return; }
            s->v[i] = h;
            s->count++;
            return;
        }
    }
}

static size_t stars(const char *s, size_t n)
{
    size_t i, c = 0;
    for (i = 0; i < n; i++) c += s[i] == '*' ? 1u : 0u;
    return c;
}

/* The program file of a value: for a path, its last part; for a command, its first token's. */
static void program_of(const char *s, bool command, char *out, size_t cap)
{
    size_t start = 0, end = strlen(s), i, last = 0;
    if (command) {
        if (s[0] == '"') {
            const char *q = strchr(s + 1, '"');
            start = 1;
            end = q != NULL ? (size_t)(q - s) : end;
        } else {
            const char *sp = strchr(s, ' ');
            end = sp != NULL ? (size_t)(sp - s) : end;
        }
    }
    last = start;
    for (i = start; i < end; i++) {
        if (s[i] == '\\' || s[i] == '/') last = i + 1u;
    }
    (void)snprintf(out, cap, "%.*s", (int)(end - last), s + last);
}

static bool word_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
           c == '~' || c == '-' || (unsigned char)c >= 0x80u;
}

static bool holds(const char *w, size_t n, const char *name)
{
    size_t nl = strlen(name), i, j;
    if (nl < 3u || nl > n) return false;
    for (i = 0; i + nl <= n; i++) {
        for (j = 0; j < nl; j++) {
            char a = w[i + j], b = name[j];
            if ((a | 0x20) != (b | 0x20) && a != b) break;
        }
        if (j == nl) return true;
    }
    return false;
}

/* The shape of a shown value: digits '#', and any word holding a name as <WORD>. */
static void shape_of(const pm_state *m, const char *s, char *out, size_t cap)
{
    size_t r = 0, w = 0, len = strlen(s), k;
    while (r < len && w + 8u < cap) {
        if (word_char(s[r])) {
            size_t e = r;
            bool named = false;
            while (e < len && word_char(s[e])) e++;
            for (k = 0; k < EV_NAME_COUNT && !named; k++) named = holds(s + r, e - r, m->names.name[k]);
            for (k = 0; k < 3u && !named; k++) named = holds(s + r, e - r, m->account[k]);
            if (named) {
                memcpy(out + w, "<WORD>", 6);
                w += 6;
            } else {
                for (; r < e && w + 1u < cap; r++) out[w++] = (s[r] >= '0' && s[r] <= '9') ? '#' : s[r];
            }
            r = e;
            continue;
        }
        out[w++] = s[r++];
    }
    out[w] = '\0';
}

/* One text: masked stage by stage, counted, compared with ev_mask_text, shown. */
static void one(pm_state *m, arena *scratch, int field, const char *raw, size_t max_chars, unsigned flags, bool command)
{
    pm_field *f = &m->f[field];
    size_t len, n, n2, cap = max_chars * 4u + 1u, s0, s1, s2, k;
    char *work, *check, *before, *after, prog[256];
    ev_mask_stats st;
    uint32_t per[RULES];
    bool other = false;
    char rules[96] = "";

    if (raw == NULL) return;
    len = strlen(raw);
    work = arena_alloc(scratch, len + 1u);
    check = arena_alloc(scratch, len + 1u);
    before = arena_alloc(scratch, cap);
    after = arena_alloc(scratch, cap);
    if (work == NULL || check == NULL || before == NULL || after == NULL) return;
    f->values++;
    memcpy(work, raw, len);
    memcpy(check, raw, len);
    memset(&st, 0, sizeof st);
    s0 = stars(work, len);
    n = ev_mask_sids(work, len);
    s1 = stars(work, n);
    n = ev_mask_instance_ids(work, n);
    s2 = stars(work, n);
    n = ev_mask_accounts(work, n, &m->names, &st);
    n = ev_mask_addresses(work, n, &st);
    n2 = ev_mask_text(check, len, &m->names, NULL);
    if (n2 != n || memcmp(work, check, n) != 0) f->mismatch++;
    if (n > len) f->grew++;
    if (n != len || memcmp(work, raw, n) != 0) f->changed++;
    f->sids += s1 - s0;
    f->ids += s2 - s1;
    per[0] = st.pc_account; per[1] = st.label_account; per[2] = st.profile; per[3] = st.email;
    per[4] = st.mac; per[5] = st.ipv6; per[6] = st.ipv4;
    for (per[7] = 0, k = 0; k < EV_PC_PLACES; k++) per[7] += st.pc_name[k];
    for (k = 0; k < RULES; k++) {
        f->rule[k] += per[k];
        if (per[k] > 0u && k != 2u) {
            other = true;
            (void)snprintf(rules + strlen(rules), sizeof rules - strlen(rules), "%s%s", rules[0] ? "," : "", rule_names[k]);
        }
    }
    if (s2 > s1) {
        other = true;
        (void)snprintf(rules + strlen(rules), sizeof rules - strlen(rules), "%sinstance_id", rules[0] ? "," : "");
    }
    (void)text_clean(before, cap, raw, len, max_chars, flags);
    (void)text_clean(after, cap, work, n, max_chars, flags);
    set_add(&f->before, before, strlen(before));
    set_add(&f->after, after, strlen(after));
    if (field == F_IMAGE || field == F_EXE || field == F_SVC_EXE || field == F_CMDLINE) {
        program_of(before, command, prog, sizeof prog);
        if (prog[0] != '\0') set_add(&f->prog_before, prog, strlen(prog));
        program_of(after, command, prog, sizeof prog);
        if (prog[0] != '\0') set_add(&f->prog_after, prog, strlen(prog));
    }
    if (other) {
        if (m->shape_count < SHAPES) {
            shape_of(m, after, m->shapes[m->shape_count], SHAPE_MAX);
            (void)snprintf(m->shape_field[m->shape_count], sizeof m->shape_field[0], "%s", field_names[field]);
            (void)snprintf(m->shape_rules[m->shape_count], sizeof m->shape_rules[0], "%s", rules);
            m->shape_count++;
        } else {
            m->shapes_dropped++;
        }
    }
}

static void account_names(pm_state *m)
{
    wchar_t w[260];
    DWORD n;
    memset(m->account, 0, sizeof m->account);
    n = GetEnvironmentVariableW(L"USERNAME", w, (DWORD)(sizeof w / sizeof w[0]));
    if (n > 0 && n < sizeof w / sizeof w[0]) (void)WideCharToMultiByte(CP_UTF8, 0, w, -1, m->account[0], 127, NULL, NULL);
    n = GetEnvironmentVariableW(L"USERPROFILE", w, (DWORD)(sizeof w / sizeof w[0]));
    if (n > 0 && n < sizeof w / sizeof w[0]) {
        const wchar_t *leaf = wcsrchr(w, L'\\');
        (void)WideCharToMultiByte(CP_UTF8, 0, leaf != NULL ? leaf + 1 : w, -1, m->account[1], 127, NULL, NULL);
    }
}

static yyjson_mut_val *field_json(yyjson_mut_doc *doc, const pm_field *f)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *r = yyjson_mut_obj(doc);
    size_t k;
    if (o == NULL || r == NULL) return NULL;
    for (k = 0; k < RULES; k++) {
        if (!yyjson_mut_obj_add_uint(doc, r, rule_names[k], f->rule[k])) return NULL;
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "values", f->values) || !yyjson_mut_obj_add_uint(doc, o, "changed", f->changed) ||
        !yyjson_mut_obj_add_uint(doc, o, "sid", f->sids) || !yyjson_mut_obj_add_uint(doc, o, "instance_id_stars", f->ids) ||
        !yyjson_mut_obj_add_val(doc, o, "by_rule", r) || !yyjson_mut_obj_add_uint(doc, o, "grew", f->grew) ||
        !yyjson_mut_obj_add_uint(doc, o, "pipeline_mismatch", f->mismatch) ||
        !yyjson_mut_obj_add_uint(doc, o, "distinct_before", f->before.count) ||
        !yyjson_mut_obj_add_uint(doc, o, "distinct_after", f->after.count) ||
        !yyjson_mut_obj_add_uint(doc, o, "programs_before", f->prog_before.count) ||
        !yyjson_mut_obj_add_uint(doc, o, "programs_after", f->prog_after.count) ||
        !yyjson_mut_obj_add_bool(doc, o, "sets_full", f->before.full || f->after.full)) {
        return NULL;
    }
    return o;
}

wp_status dump_pathmasks(dump_ctx *ctx)
{
    pm_state *m = arena_alloc(ctx->arena, sizeof *m); /* large: not on the stack */
    arena scratch;
    proc_snapshot snap;
    startup_list sl;
    svc_cfg_list cl;
    wmi_summary *ws = NULL; /* set below; initialised for C4701 */
    wmi_read_result wr;
    yyjson_mut_val *fields, *shapes;
    size_t i, k;
    wp_status st;

    if (m == NULL || (ws = arena_alloc(ctx->arena, sizeof *ws)) == NULL) return WP_ERR_NOMEM;
    ev_this_pc_names(&m->names);
    account_names(m);
    for (k = 0; k < FIELDS; k++) {
        if (!set_init(&m->f[k].before, ctx->arena) || !set_init(&m->f[k].after, ctx->arena) ||
            !set_init(&m->f[k].prog_before, ctx->arena) || !set_init(&m->f[k].prog_after, ctx->arena)) {
            return WP_ERR_NOMEM;
        }
    }
    arena_init(&scratch, 64u * 1024u * 1024u);
    /* Processes: image path and command line, as process_detail reads them in the front-end. */
    if ((st = proc_snapshot_take(ctx->arena, &snap)) != WP_OK) return st;
    for (i = 0; i < snap.proc_count; i++) {
        const proc_entry *p = &snap.procs[i];
        proc_info pi;
        proc_cmdline c;
        arena_free(&scratch);
        if (p->pid == 0) continue;
        if ((st = proc_info_read(&scratch, p->pid, p->create_time_100ns, &pi)) != WP_OK) break;
        if (pi.image.ok) one(m, &scratch, F_IMAGE, pi.image_path_raw != NULL ? pi.image_path_raw : pi.image_path,
                             PI_PATH_MAX_CHARS, TEXT_KEEP_SPACES, false);
        memset(&c, 0, sizeof c);
        if ((st = proc_cmdline_read(&scratch, p->pid, p->create_time_100ns, PC_WANT_TEXT, 1024u, &c)) != WP_OK) break;
        if (c.stage == PC_STAGE_DONE && c.text_raw != NULL && c.text_raw_len > 0u) {
            one(m, &scratch, F_CMDLINE, c.text_raw, 1024u, TEXT_KEEP_SPACES, true);
        }
    }
    arena_free(&scratch);
    if (st != WP_OK) return st;
    /* Startup entries, with scheduled tasks. */
    if ((st = startup_read(ctx->arena, true, &sl)) != WP_OK) return st;
    for (i = 0; i < sl.count; i++) {
        const startup_item *it = &sl.items[i];
        one(m, ctx->arena, F_ENTRY, it->name_raw != NULL ? it->name_raw : it->name, STARTUP_NAME_MAX, 0u, false);
        if (it->executable != NULL && it->executable[0] != '\0') {
            one(m, ctx->arena, F_EXE, it->executable_raw != NULL ? it->executable_raw : it->executable, STARTUP_EXE_MAX,
                TEXT_KEEP_SPACES, false);
        }
        one(m, ctx->arena, F_ARGS, it->arguments_raw != NULL ? it->arguments_raw : it->arguments, STARTUP_ARGS_MAX, 0u, false);
        if (it->source == SRC_TASK && it->task_path != NULL) {
            one(m, ctx->arena, F_TASK, it->task_path_raw != NULL ? it->task_path_raw : it->task_path, STARTUP_EXE_MAX, 0u, false);
        }
    }
    /* Services: program and arguments. */
    if ((st = svc_cfg_read(ctx->arena, false, &cl)) != WP_OK) return st;
    for (i = 0; i < cl.count; i++) {
        const svc_cfg *c = &cl.items[i];
        if (!c->config_ok) continue;
        one(m, ctx->arena, F_SVC_EXE, c->executable_raw != NULL ? c->executable_raw : c->executable, STARTUP_EXE_MAX,
            TEXT_KEEP_SPACES, false);
        one(m, ctx->arena, F_SVC_ARGS, c->arguments_raw != NULL ? c->arguments_raw : c->arguments, STARTUP_ARGS_MAX, 0u, false);
    }
    /* WMI clients of the last day. */
    if ((st = wmi_read(1440u, ws, ctx->arena, &wr)) != WP_OK) return st;
    for (i = 0; i < ws->client_count; i++) {
        const wmi_client *c = &ws->clients[i];
        one(m, ctx->arena, F_WMI, c->sample_operation_raw != NULL ? c->sample_operation_raw : c->sample_operation,
            WMI_TEXT_MAX, 0u, false);
    }
    if (!wr.ok && !dump_degraded(ctx, "wmi", "the WMI-Activity log could not be read")) return WP_ERR_NOMEM;

    if ((fields = yyjson_mut_obj(ctx->doc)) == NULL || (shapes = yyjson_mut_arr(ctx->doc)) == NULL) return WP_ERR_NOMEM;
    for (k = 0; k < FIELDS; k++) {
        if (!yyjson_mut_obj_add_val(ctx->doc, fields, field_names[k], field_json(ctx->doc, &m->f[k]))) return WP_ERR_NOMEM;
    }
    for (i = 0; i < m->shape_count; i++) {
        yyjson_mut_val *o = yyjson_mut_obj(ctx->doc);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(ctx->doc, o, "field", m->shape_field[i]) ||
            !yyjson_mut_obj_add_strcpy(ctx->doc, o, "rules", m->shape_rules[i]) ||
            !yyjson_mut_obj_add_strcpy(ctx->doc, o, "shape", m->shapes[i]) || !yyjson_mut_arr_append(shapes, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_bool(ctx->doc, ctx->root, "pc_names_known", m->names.name[0][0] != '\0') &&
                   yyjson_mut_obj_add_uint(ctx->doc, ctx->root, "processes", snap.proc_count) &&
                   yyjson_mut_obj_add_uint(ctx->doc, ctx->root, "startup_items", sl.count) &&
                   yyjson_mut_obj_add_uint(ctx->doc, ctx->root, "services", cl.count) &&
                   yyjson_mut_obj_add_uint(ctx->doc, ctx->root, "wmi_clients", ws->client_count) &&
                   yyjson_mut_obj_add_val(ctx->doc, ctx->root, "fields", fields) &&
                   yyjson_mut_obj_add_val(ctx->doc, ctx->root, "other_hits", shapes) &&
                   yyjson_mut_obj_add_uint(ctx->doc, ctx->root, "other_hits_not_listed", m->shapes_dropped)
               ? WP_OK
               : WP_ERR_NOMEM;
}
