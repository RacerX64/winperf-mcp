/*
 * dump_args.c - command-line arguments for --dump, and the helpers collectors use to read
 * them. No Windows calls, so tests/test_dump_args.c links it with the fake platform.
 */
#include "cli/dump_args.h"

#include <math.h>
#include <string.h>

#include "core/platform.h"
#include "core/text.h"
#include "core/timefmt.h"
#include "tools/args.h"

void dump_error_line(const char *a, const char *b)
{
    platform_write_stderr("error: ", 7);
    platform_write_stderr(a, strlen(a));
    platform_write_stderr(b, strlen(b));
    platform_write_stderr("\n", 1);
}

static bool name_is(const char *s, size_t len, const char *lit)
{
    return strlen(lit) == len && memcmp(s, lit, len) == 0;
}

/* ---- argument helpers used by collectors --------------------------------------------- */

static wp_status fail(dump_ctx *ctx, const char *name, const char *what)
{
    char safe[64];
    (void)text_sanitize(safe, sizeof safe, name, strlen(name), 48);
    (void)snprintf(ctx->error, sizeof ctx->error, "argument %s %s", safe, what);
    return WP_ERR_INVALID;
}

/* The readers are the tools' own (tools/args.h), so a --dump argument and a tool input
 * follow the same rules and report clamping the same way. */
static wp_status via_reader(dump_ctx *ctx, arg_reader *r, wp_status st)
{
    if (st == WP_ERR_INVALID) {
        (void)snprintf(ctx->error, sizeof ctx->error, "%s", r->error);
    }
    return st;
}

wp_status dump_arg_uint(dump_ctx *ctx, const char *name, uint32_t def, uint32_t min,
                        uint32_t max, uint32_t *out)
{
    arg_reader r;
    arg_reader_init(&r, ctx->doc, ctx->args, ctx->clamped);
    return via_reader(ctx, &r, arg_uint(&r, name, def, min, max, out));
}

wp_status dump_arg_choice(dump_ctx *ctx, const char *name, const char *const *allowed,
                          size_t count, size_t def, size_t *out)
{
    arg_reader r;
    arg_reader_init(&r, ctx->doc, ctx->args, ctx->clamped);
    return via_reader(ctx, &r, arg_choice(&r, name, allowed, count, def, out));
}

bool dump_degraded(dump_ctx *ctx, const char *field, const char *reason)
{
    yyjson_mut_val *o = yyjson_mut_obj(ctx->doc);
    return o != NULL &&
           yyjson_mut_obj_add_strcpy(ctx->doc, o, "field", field) &&
           yyjson_mut_obj_add_strcpy(ctx->doc, o, "reason", reason) &&
           yyjson_mut_arr_append(ctx->degraded, o);
}

double dump_round(double v, int decimals)
{
    double scale = pow(10.0, decimals);
    return round(v * scale) / scale;
}

/* ---- parsing the command line --------------------------------------------------------- */

/*
 * Both spellings end up as the same thing: one immutable JSON object. key=value pairs are
 * first built into a mutable object and then copied into an immutable one, exactly the
 * kind of object yyjson_read returns for the JSON spelling. Everything after this point
 * (unknown-key checks, defaults, clamping) sees only that object, so there is one code
 * path whichever way the arguments were typed. tests/test_dump_args.c checks it.
 */

/* One "key=value" into `obj`. The value is JSON if it parses as a JSON scalar, else text. */
static wp_status add_pair(yyjson_mut_doc *doc, arena *a, yyjson_mut_val *obj, const char *pair)
{
    const char *eq = strchr(pair, '=');
    const char *value;
    size_t key_len;
    size_t i;
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_doc *parsed;
    yyjson_mut_val *key;
    yyjson_mut_val *val = NULL;

    if (eq == NULL || eq == pair) {
        dump_error_line("expected key=value, got: ", pair);
        return WP_ERR_INVALID;
    }
    key_len = (size_t)(eq - pair);
    for (i = 0; i < key_len; i++) {
        char c = pair[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            dump_error_line("argument names use a-z, 0-9 and _: ", pair);
            return WP_ERR_INVALID;
        }
    }
    if (yyjson_mut_obj_getn(obj, pair, key_len) != NULL) {
        dump_error_line("argument given twice: ", pair);
        return WP_ERR_INVALID;
    }
    value = eq + 1;
    parsed = yyjson_read_opts((char *)value, strlen(value), YYJSON_READ_NOFLAG, &alc, NULL);
    if (parsed != NULL && !yyjson_is_ctn(yyjson_doc_get_root(parsed))) {
        val = yyjson_val_mut_copy(doc, yyjson_doc_get_root(parsed));
    } else {
        val = yyjson_mut_strcpy(doc, value);
    }
    key = yyjson_mut_strncpy(doc, pair, key_len);
    if (key == NULL || val == NULL || !yyjson_mut_obj_add(obj, key, val)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

wp_status dump_parse_args(int argc, char **argv, arena *a, yyjson_val **out)
{
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_mut_doc *mdoc;
    yyjson_mut_val *obj;
    yyjson_doc *doc;
    int i;

    if (argc == 1 && argv[0][0] == '{') {
        yyjson_read_err err;
        doc = yyjson_read_opts(argv[0], strlen(argv[0]), YYJSON_READ_NOFLAG, &alc, &err);
        if (doc == NULL || !yyjson_is_obj(yyjson_doc_get_root(doc))) {
            dump_error_line("the JSON argument is not a JSON object: ", doc == NULL ? err.msg : "not an object");
            return WP_ERR_INVALID;
        }
        *out = yyjson_doc_get_root(doc);
        return WP_OK;
    }
    mdoc = yyjson_mut_doc_new(&alc);
    obj = mdoc != NULL ? yyjson_mut_obj(mdoc) : NULL;
    if (obj == NULL) {
        return WP_ERR_NOMEM;
    }
    yyjson_mut_doc_set_root(mdoc, obj);
    for (i = 0; i < argc; i++) {
        wp_status st = add_pair(mdoc, a, obj, argv[i]);
        if (st != WP_OK) {
            return st;
        }
    }
    doc = yyjson_mut_doc_imut_copy(mdoc, &alc);
    if (doc == NULL) {
        return WP_ERR_NOMEM;
    }
    *out = yyjson_doc_get_root(doc);
    return WP_OK;
}

bool dump_check_keys(yyjson_val *args, const char *const *keys, size_t key_count)
{
    yyjson_obj_iter it = yyjson_obj_iter_with(args);
    yyjson_val *key;
    while ((key = yyjson_obj_iter_next(&it)) != NULL) {
        bool known = false;
        size_t i;
        for (i = 0; i < key_count; i++) {
            known = known || name_is(yyjson_get_str(key), yyjson_get_len(key), keys[i]);
        }
        if (!known) {
            char safe[64];
            (void)text_sanitize(safe, sizeof safe, yyjson_get_str(key), yyjson_get_len(key), 48);
            dump_error_line("unknown argument: ", safe);
            return false;
        }
    }
    return true;
}

/* ---- --dump processes ----------------------------------------------------------------- */

const char *const processes_keys[] = {"window_ms", "top_n", "sort_by", "pid"};
const size_t processes_key_count = sizeof processes_keys / sizeof processes_keys[0];
const char *const processes_sort_names[] = {"cpu", "core_peg", "memory", "handles", "io", "pid"};

wp_status dump_read_processes_args(dump_ctx *ctx, processes_args *out)
{
    wp_status st;
    if ((st = dump_arg_uint(ctx, "window_ms", 2000, 100, 10000, &out->window_ms)) != WP_OK ||
        (st = dump_arg_uint(ctx, "top_n", 0, 0, 100000, &out->top_n)) != WP_OK ||
        (st = dump_arg_uint(ctx, "pid", 0, 0, 0xFFFFFFFFu, &out->pid)) != WP_OK ||
        (st = dump_arg_choice(ctx, "sort_by", processes_sort_names, 6, SORT_CPU, &out->sort_by)) != WP_OK) {
        return st;
    }
    return WP_OK;
}

/* ---- --dump system -------------------------------------------------------------------- */

const char *const system_keys[] = {"window_ms"};
const size_t system_key_count = sizeof system_keys / sizeof system_keys[0];

wp_status dump_read_system_args(dump_ctx *ctx, system_args *out)
{
    return dump_arg_uint(ctx, "window_ms", 2000, 100, 10000, &out->window_ms);
}

bool add_window_times(yyjson_mut_doc *doc, yyjson_mut_val *root, uint64_t start_100ns,
                      uint64_t end_100ns)
{
    char a[32], b[32];
    wp_filetime_to_iso(start_100ns, a, sizeof a);
    wp_filetime_to_iso(end_100ns, b, sizeof b);
    return yyjson_mut_obj_add_strcpy(doc, root, "window_start_utc", a) &&
           yyjson_mut_obj_add_strcpy(doc, root, "window_end_utc", b) &&
           yyjson_mut_obj_add_uint(doc, root, "window_start_filetime", start_100ns) &&
           yyjson_mut_obj_add_uint(doc, root, "window_end_filetime", end_100ns);
}

/* ---- list arguments --------------------------------------------------------------------- */

static wp_status add_item(dump_ctx *ctx, const char *name, const char *s, size_t len, size_t max,
                          char **items, size_t *count)
{
    char *copy;
    while (len > 0 && (*s == ' ' || *s == '\t')) { s++; len--; }
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) { len--; }
    if (len == 0) {
        return fail(ctx, name, "has an empty item");
    }
    if (*count >= max) {
        return fail(ctx, name, "has too many items");
    }
    copy = arena_alloc(ctx->arena, len + 1u);
    if (copy == NULL) {
        return WP_ERR_NOMEM;
    }
    (void)memcpy(copy, s, len);
    copy[len] = '\0';
    items[(*count)++] = copy;
    return WP_OK;
}

yyjson_val *dump_arg_given(dump_ctx *ctx, const char *name)
{
    return arg_given(ctx->args, name);
}

wp_status dump_arg_list(dump_ctx *ctx, const char *name, size_t max, char ***out, size_t *count)
{
    yyjson_val *v = arg_given(ctx->args, name);
    char **items;
    wp_status st;

    *out = NULL;
    *count = 0;
    if (v == NULL) {
        return WP_OK;
    }
    items = arena_alloc(ctx->arena, (max > 0 ? max : 1u) * sizeof items[0]);
    if (items == NULL) {
        return WP_ERR_NOMEM;
    }
    if (yyjson_is_str(v)) {
        const char *s = yyjson_get_str(v);
        size_t len = yyjson_get_len(v);
        size_t start = 0, i;
        if (memchr(s, '\0', len) != NULL) {
            return fail(ctx, name, "contains a zero byte");
        }
        for (i = 0; i <= len; i++) {
            if (i == len || s[i] == ',') {
                if ((st = add_item(ctx, name, s + start, i - start, max, items, count)) != WP_OK) {
                    return st;
                }
                start = i + 1u;
            }
        }
    } else if (yyjson_is_arr(v)) {
        yyjson_arr_iter it = yyjson_arr_iter_with(v);
        yyjson_val *e;
        while ((e = yyjson_arr_iter_next(&it)) != NULL) {
            if (!yyjson_is_str(e) || memchr(yyjson_get_str(e), '\0', yyjson_get_len(e)) != NULL ||
                memchr(yyjson_get_str(e), ',', yyjson_get_len(e)) != NULL) {
                return fail(ctx, name, "items must be strings without commas");
            }
            if ((st = add_item(ctx, name, yyjson_get_str(e), yyjson_get_len(e), max, items, count)) != WP_OK) {
                return st;
            }
        }
    } else {
        return fail(ctx, name, "must be a comma-separated string or an array of strings");
    }
    *out = items;
    return WP_OK;
}

/* ---- --dump events ---------------------------------------------------------------------- */

const char *const events_keys[] = {"minutes_back", "severity", "logs", "providers", "top_n", "max_events", "messages", "event_ids"};
const size_t events_key_count = sizeof events_keys / sizeof events_keys[0];

/* ASCII case-insensitive equality, for log names typed by a person. */
static bool same_word(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y) {
            return false;
        }
        a++;
        b++;
    }
    return *a == *b;
}

wp_status dump_read_events_args(dump_ctx *ctx, events_args *out)
{
    static const char *const severities[] = {"critical", "error", "warning", "info"};
    char **logs = NULL;
    size_t log_count = 0, sev = 2, i, k;
    wp_status st;

    memset(out, 0, sizeof *out);
    /* minutes_back up to 30 days and max_events (the per-log read limit): Phase 10 item 6c's
     * measurement of a longer lookback; the tool keeps 1440 and 20 000 until the contract. */
    if ((st = dump_arg_uint(ctx, "minutes_back", 30, 1, 43200, &out->minutes_back)) != WP_OK ||
        (st = dump_arg_uint(ctx, "max_events", 20000, 1, 1000000, &out->max_events)) != WP_OK ||
        (st = dump_arg_uint(ctx, "messages", 1, 0, 1, &out->messages)) != WP_OK ||
        (st = dump_arg_choice(ctx, "severity", severities, 4, 2, &sev)) != WP_OK ||
        (st = dump_arg_uint(ctx, "top_n", 20, 1, 50, &out->top_n)) != WP_OK ||
        (st = dump_arg_list(ctx, "logs", EV_LOG_COUNT, &logs, &log_count)) != WP_OK ||
        (st = dump_arg_list(ctx, "providers", EV_MAX_PROVIDER_FILTERS, &out->providers,
                            &out->provider_count)) != WP_OK) {
        return st;
    }
    out->severity = (ev_severity)(sev + 1u);
    if (log_count == 0) {
        out->logs[EV_LOG_SYSTEM] = out->logs[EV_LOG_APPLICATION] = true; /* the default */
    }
    for (i = 0; i < log_count; i++) {
        bool known = false;
        for (k = 0; k < EV_LOG_COUNT; k++) {
            if (same_word(logs[i], ev_log_names[k])) {
                out->logs[k] = true;
                known = true;
            }
        }
        if (!known) {
            return fail(ctx, "logs", "may only name System, Application and Setup");
        }
    }
    for (i = 0; i < out->provider_count; i++) {
        if (!ev_provider_name_ok(out->providers[i], strlen(out->providers[i]))) {
            return fail(ctx, "providers", "items may use only letters, digits, space . _ - /");
        }
    }
    { /* event_ids (Phase 10 item 6c): numbers 0-65535, placed in the query as the tool does */
        char **ids = NULL;
        size_t n = 0;
        if ((st = dump_arg_list(ctx, "event_ids", EV_MAX_EVENT_IDS, &ids, &n)) != WP_OK) return st;
        for (i = 0; i < n; i++) {
            unsigned long v = 0;
            const char *p = ids[i];
            if (*p == '\0') return fail(ctx, "event_ids", "items must be numbers 0-65535");
            for (; *p != '\0'; p++) {
                if (*p < '0' || *p > '9' || (v = v * 10u + (unsigned long)(*p - '0')) > 65535u) {
                    return fail(ctx, "event_ids", "items must be numbers 0-65535");
                }
            }
            out->event_ids[i] = (uint32_t)v;
        }
        out->event_id_count = n;
    }
    return WP_OK;
}
