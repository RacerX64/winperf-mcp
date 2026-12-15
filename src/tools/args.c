/*
 * args.c - see args.h. Pure: no Windows, no MCP framing; tests/test_args.c covers it.
 */
#include "tools/args.h"

#include <stdio.h>
#include <string.h>

#include "core/text.h"
#include "tools/collector_ops.h" /* args_log_names: ops->pc_names */
#include "tools/tool_ctx.h"

#define ECHO_NAME_MAX 48u /* how much of a caller-supplied key we repeat back */

void arg_reader_init(arg_reader *r, yyjson_mut_doc *doc, yyjson_val *args, yyjson_mut_val *clamped)
{
    memset(r, 0, sizeof *r);
    r->doc = doc;
    r->args = args;
    r->clamped = clamped;
}

static bool same_name(const char *s, size_t len, const char *lit)
{
    return strlen(lit) == len && memcmp(s, lit, len) == 0;
}

/* The JSON type of a value, in words, for error messages. */
static const char *type_word(yyjson_val *v)
{
    if (yyjson_is_null(v)) return "null";
    if (yyjson_is_bool(v)) return "true/false";
    if (yyjson_is_real(v)) return "a number with a fraction or exponent";
    if (yyjson_is_int(v)) return "a whole number";
    if (yyjson_is_str(v)) return "a string";
    if (yyjson_is_arr(v)) return "an array";
    if (yyjson_is_obj(v)) return "an object";
    return "an unknown type";
}

static wp_status fail(arg_reader *r, const char *name, const char *what, yyjson_val *got)
{
    if (got != NULL) {
        (void)snprintf(r->error, sizeof r->error, "invalid input %s: %s (got %s)", name, what,
                       type_word(got));
    } else {
        (void)snprintf(r->error, sizeof r->error, "invalid input %s: %s", name, what);
    }
    return WP_ERR_INVALID;
}

wp_status arg_check_keys(arg_reader *r, const char *const *keys, size_t key_count)
{
    size_t i, max, k;
    yyjson_val *key, *val;

    yyjson_obj_foreach(r->args, i, max, key, val) {
        bool known = false;
        (void)val;
        for (k = 0; k < key_count; k++) {
            if (same_name(yyjson_get_str(key), yyjson_get_len(key), keys[k])) {
                known = true;
                break;
            }
        }
        if (!known) {
            char echo[ECHO_NAME_MAX + 1];
            (void)text_sanitize(echo, sizeof echo, yyjson_get_str(key), yyjson_get_len(key), ECHO_NAME_MAX);
            (void)snprintf(r->error, sizeof r->error, "unknown input \"%s\" (see the tool's inputSchema)", echo);
            return WP_ERR_INVALID;
        }
    }
    return WP_OK;
}

yyjson_val *arg_given(yyjson_val *args, const char *name)
{
    yyjson_val *v = json_get(args, name);
    return (v != NULL && yyjson_is_null(v)) ? NULL : v;
}

bool arg_list_given(yyjson_val *args, const char *name)
{
    yyjson_val *v = arg_given(args, name);
    return v != NULL && !(yyjson_is_arr(v) && yyjson_arr_size(v) == 0);
}

/* {"input": name, "requested": <the value as sent>, "used": used}. */
static wp_status note_clamped(arg_reader *r, const char *name, yyjson_val *requested, uint32_t used)
{
    yyjson_mut_val *o = yyjson_mut_obj(r->doc);
    yyjson_mut_val *copy = yyjson_val_mut_copy(r->doc, requested);
    if (o == NULL || copy == NULL ||
        !yyjson_mut_obj_add_strcpy(r->doc, o, "input", name) ||
        !yyjson_mut_obj_add_val(r->doc, o, "requested", copy) ||
        !yyjson_mut_obj_add_uint(r->doc, o, "used", used) ||
        !yyjson_mut_arr_append(r->clamped, o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

static wp_status read_uint(arg_reader *r, yyjson_val *v, const char *name, uint32_t min, uint32_t max,
                           uint32_t *out)
{
    uint64_t value;
    bool below = false;
    if (yyjson_is_uint(v)) {
        value = yyjson_get_uint(v);
    } else if (yyjson_is_sint(v)) {
        value = 0;            /* negative: below any minimum */
        below = true;
    } else {
        return fail(r, name, "must be a whole number", v);
    }
    if (below || value < min || value > max) {
        uint32_t used = (below || value < min) ? min : max;
        *out = used;
        return note_clamped(r, name, v, used);
    }
    *out = (uint32_t)value;
    return WP_OK;
}

wp_status arg_uint(arg_reader *r, const char *name, uint32_t def, uint32_t min, uint32_t max,
                   uint32_t *out)
{
    yyjson_val *v = arg_given(r->args, name);
    *out = def;
    if (v == NULL) {
        return WP_OK;
    }
    return read_uint(r, v, name, min, max, out);
}

wp_status arg_uint_required(arg_reader *r, const char *name, uint32_t min, uint32_t max, uint32_t *out)
{
    yyjson_val *v = arg_given(r->args, name);
    char what[64];
    *out = min;
    if (v == NULL) {
        return fail(r, name, "is required", NULL);
    }
    if (!yyjson_is_uint(v) && !yyjson_is_sint(v)) {
        return fail(r, name, "must be a whole number", v);
    }
    /* An identifier is never clamped: a nearby value names a different thing (owner's
     * decision, 2026-11-27; docs/TOOLS.md "Inputs"). */
    if (yyjson_is_sint(v) || yyjson_get_uint(v) < min || yyjson_get_uint(v) > max) {
        if (yyjson_is_sint(v)) {
            (void)snprintf(what, sizeof what, "%lld", (long long)yyjson_get_sint(v));
        } else {
            (void)snprintf(what, sizeof what, "%llu", (unsigned long long)yyjson_get_uint(v));
        }
        (void)snprintf(r->error, sizeof r->error, "invalid input %s: must be %u to %u (got %s)", name,
                       (unsigned)min, (unsigned)max, what);
        return WP_ERR_INVALID;
    }
    *out = (uint32_t)yyjson_get_uint(v);
    return WP_OK;
}

wp_status arg_bool(arg_reader *r, const char *name, bool def, bool *out)
{
    yyjson_val *v = arg_given(r->args, name);
    *out = def;
    if (v == NULL) {
        return WP_OK;
    }
    if (!yyjson_is_bool(v)) {
        return fail(r, name, "must be true or false", v);
    }
    *out = yyjson_get_bool(v);
    return WP_OK;
}

wp_status arg_choice(arg_reader *r, const char *name, const char *const *allowed, size_t count,
                     size_t def, size_t *out)
{
    yyjson_val *v = arg_given(r->args, name);
    char list[160];
    size_t i, used = 0;

    *out = def;
    if (v == NULL) {
        return WP_OK;
    }
    if (yyjson_is_str(v)) {
        for (i = 0; i < count; i++) {
            if (same_name(yyjson_get_str(v), yyjson_get_len(v), allowed[i])) {
                *out = i;
                return WP_OK;
            }
        }
    }
    /* "must be one of: cpu, core_peg, memory" - the list helps a model correct itself. */
    list[0] = '\0';
    for (i = 0; i < count; i++) {
        int n = snprintf(list + used, sizeof list - used, "%s%s", i == 0 ? "" : ", ", allowed[i]);
        if (n < 0 || (size_t)n >= sizeof list - used) {
            break;
        }
        used += (size_t)n;
    }
    (void)snprintf(r->error, sizeof r->error, "invalid input %s: must be one of: %s", name, list);
    return WP_ERR_INVALID;
}

wp_status arg_string_list(arg_reader *r, const char *name, size_t min_items, size_t max_items,
                          const char **items, size_t *lens, size_t *count)
{
    yyjson_val *v = arg_given(r->args, name);
    yyjson_val *item;
    size_t i, max, k, n = 0;
    char what[96];

    *count = 0;
    if (v == NULL) {
        return WP_OK;
    }
    if (!yyjson_is_arr(v)) {
        return fail(r, name, "must be an array of strings", v);
    }
    if (min_items > 0 && yyjson_arr_size(v) == 0) {
        return WP_OK; /* not given (args.h) */
    }
    if (yyjson_arr_size(v) < min_items || yyjson_arr_size(v) > max_items) {
        (void)snprintf(what, sizeof what, "must have %u to %u items", (unsigned)min_items, (unsigned)max_items);
        return fail(r, name, what, NULL);
    }
    yyjson_arr_foreach(v, i, max, item) {
        if (!yyjson_is_str(item)) {
            return fail(r, name, "items must be strings", item);
        }
        for (k = 0; k < n; k++) {
            if (lens[k] == yyjson_get_len(item) && memcmp(items[k], yyjson_get_str(item), lens[k]) == 0) {
                return fail(r, name, "must not repeat an item", NULL);
            }
        }
        items[n] = yyjson_get_str(item);
        lens[n] = yyjson_get_len(item);
        n++;
    }
    *count = n;
    return WP_OK;
}

wp_status arg_uint_list(arg_reader *r, const char *name, size_t min_items, size_t max_items, uint32_t min,
                        uint32_t max, uint32_t *out, size_t *count)
{
    yyjson_val *v = arg_given(r->args, name);
    yyjson_val *item;
    size_t i, imax, k, n = 0;
    char what[96];
    *count = 0;
    if (v == NULL) return WP_OK;
    if (!yyjson_is_arr(v)) return fail(r, name, "must be an array of whole numbers", v);
    if (min_items > 0 && yyjson_arr_size(v) == 0) return WP_OK; /* not given (args.h) */
    if (yyjson_arr_size(v) < min_items || yyjson_arr_size(v) > max_items) {
        (void)snprintf(what, sizeof what, "must have %u to %u items", (unsigned)min_items, (unsigned)max_items);
        return fail(r, name, what, NULL);
    }
    yyjson_arr_foreach(v, i, imax, item) {
        if (!yyjson_is_uint(item) || yyjson_get_uint(item) < min || yyjson_get_uint(item) > max) {
            (void)snprintf(what, sizeof what, "items must be whole numbers from %u to %u", (unsigned)min, (unsigned)max);
            return fail(r, name, what, item);
        }
        for (k = 0; k < n; k++) {
            if (out[k] == (uint32_t)yyjson_get_uint(item)) return fail(r, name, "must not repeat an item", NULL);
        }
        out[n++] = (uint32_t)yyjson_get_uint(item);
    }
    *count = n;
    return WP_OK;
}

wp_status arg_string(arg_reader *r, const char *name, size_t max_bytes, const char **out, size_t *len)
{
    yyjson_val *v = arg_given(r->args, name);
    char what[64];

    *out = NULL;
    *len = 0;
    if (v == NULL) {
        return WP_OK;
    }
    if (!yyjson_is_str(v)) {
        return fail(r, name, "must be a string", v);
    }
    if (yyjson_get_len(v) == 0 || yyjson_get_len(v) > max_bytes) {
        (void)snprintf(what, sizeof what, "must be 1 to %u bytes long", (unsigned)max_bytes);
        return fail(r, name, what, NULL);
    }
    *out = yyjson_get_str(v);
    *len = yyjson_get_len(v);
    return WP_OK;
}

/* ---- describing arguments for a log line ---------------------------------------------------- */

#define ARGS_ECHO_MAX 64u

/*
 * The call's arguments for the log line, as `key=value` pairs: `entry="Steam"
 * include_arguments=true` (Phase 5: to check from the log which entry a client asked
 * about). Strings are masked (Phase 12a item 5), then sanitized and cut at ARGS_ECHO_MAX bytes,
 * keys too; arrays and objects
 * show only as [..] and {..}. The whole text stops at `cap` bytes. Tool inputs are names,
 * numbers and switches: none carries a secret, and the log stays on this machine.
 *
 * C note: yyjson_obj_foreach is a macro that expands to a for loop; on each pass `key` and
 * `val` point at the next member of the object, and `i` / `max` are its counters.
 */
void args_echo(char *dst, size_t cap, const char *src, size_t len, size_t max_bytes, const ev_names *names)
{
    static char buf[ARGS_MASK_MAX + 1]; /* one call at a time (D10); kept off the stack */
    size_t n = len < ARGS_MASK_MAX ? len : ARGS_MASK_MAX;
    if (cap == 0) return;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    memcpy(buf, src, n);
    buf[n] = '\0';
    n = ev_mask_text(buf, n, names, NULL); /* mask first, then clean and cut */
    (void)text_sanitize(dst, cap, buf, n, max_bytes);
    /* and once more: a cut can end a word where a name position begins ("computer FAKEPCX" cut to
     * "computer FAKEPC"); masking never lengthens, so the result still fits */
    n = ev_mask_text(dst, strlen(dst), names, NULL);
    dst[n] = '\0';
}

void args_log_names(const struct tool_ctx *ctx, ev_names *out)
{
    memset(out, 0, sizeof *out);
    if (ctx != NULL && ctx->ops != NULL && ctx->ops->pc_names != NULL) ctx->ops->pc_names(out);
}

/* The pairs, each key and each text value masked by args_echo. */
static void describe_pairs(yyjson_val *args, char *dst, size_t cap, const ev_names *names)
{
    yyjson_val *key, *val;
    size_t i, max, used = 0;
    char k[ARGS_ECHO_MAX + 1], v[ARGS_ECHO_MAX + 1];

    if (cap == 0) {
        return;
    }
    dst[0] = '\0';
    if (!yyjson_is_obj(args)) {
        return;
    }
    yyjson_obj_foreach(args, i, max, key, val) {
        int n;
        args_echo(k, sizeof k, yyjson_get_str(key), yyjson_get_len(key), ARGS_ECHO_MAX, names);
        if (yyjson_is_str(val)) {
            args_echo(v, sizeof v, yyjson_get_str(val), yyjson_get_len(val), ARGS_ECHO_MAX, names);
            n = snprintf(dst + used, cap - used, " %s=\"%s\"", k, v);
        } else if (yyjson_is_bool(val)) {
            n = snprintf(dst + used, cap - used, " %s=%s", k, yyjson_get_bool(val) ? "true" : "false");
        } else if (yyjson_is_int(val)) {
            n = yyjson_is_sint(val) ? snprintf(dst + used, cap - used, " %s=%lld", k, (long long)yyjson_get_sint(val))
                                    : snprintf(dst + used, cap - used, " %s=%llu", k, (unsigned long long)yyjson_get_uint(val));
        } else if (yyjson_is_num(val)) {
            n = snprintf(dst + used, cap - used, " %s=%g", k, yyjson_get_num(val));
        } else {
            n = snprintf(dst + used, cap - used, " %s=%s", k, yyjson_is_arr(val) ? "[..]" : yyjson_is_obj(val) ? "{..}" : "null");
        }
        if (n < 0 || (size_t)n >= cap - used) {
            dst[used] = '\0'; /* the pair did not fit whole: stop before it */
            return;
        }
        used += (size_t)n;
    }
}

void args_describe(yyjson_val *args, char *dst, size_t cap, const ev_names *names)
{
    size_t n;
    if (cap == 0) {
        return;
    }
    describe_pairs(args, dst, cap, names);
    /* 0.14.1: once more over the finished text. A value that ends in this PC's name and a
     * backslash is no name position by itself and became one when the closing quote was written
     * after it (name="x FAKEPC\"), so the name stayed in the log line: since 0.12.1, when the
     * masks came to this line. Masking never lengthens, and a second pass changes nothing. */
    n = ev_mask_text(dst, strlen(dst), names, NULL);
    dst[n] = '\0';
}
