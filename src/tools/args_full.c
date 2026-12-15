/*
 * args_full.c - a call's lists and objects written out, for one debug log line (0.14.1).
 *
 * The "tools/call" log line (args_describe, args.c) shows a list as [..] and an object as {..}.
 * That was not enough once: a client sent `logs` beside `messages_of`, the call was refused, and
 * no log on either PC could say what the list held (Phase 14's gate, 2026-12-14). At
 * --log-level debug, and only there, the front-end therefore writes a second line with the
 * items: ` logs=["System","Application"] messages_of={log="System" provider="X" event_id=7045}`.
 *
 * The rule for a caller's text is the one args_describe follows, with no exception: every text
 * item, every key and every text value goes through args_echo (masked as event text, cleaned,
 * cut at 64 bytes, masked again). Numbers, true, false and null are written as they are. One
 * level deep: a list or an object inside one shows as [..] or {..}. A pair that does not fit
 * whole is left out, and so is everything after it. The finished text is masked once more as a
 * whole, because joining pieces can make a place the masks look at (see the end of this file).
 *
 * C note: `static` in front of a function means "only this file can call it". The three small
 * helpers below are private to this file; args_describe_lists, declared in args.h, is the one
 * function other files see.
 */
#include <stdio.h>
#include <string.h>

#include "tools/args.h"

#define FULL_ECHO_MAX 64u /* the same cut as args_describe's */

/* Where the text is being built: `used` bytes of `dst` are written, and `full` is set once
 * something did not fit (after that nothing more is added). */
typedef struct full_out {
    char *dst;
    size_t cap, used;
    bool full;
} full_out;

static void put(full_out *o, const char *text)
{
    size_t n = strlen(text);
    if (o->full || n >= o->cap - o->used) { /* >=: one byte stays for the ending zero */
        o->full = true;
        return;
    }
    memcpy(o->dst + o->used, text, n + 1u);
    o->used += n;
}

/* Text a caller sent, masked and cut, between quotes when `quoted`. */
static void put_text(full_out *o, const char *s, size_t len, bool quoted, const ev_names *names)
{
    char t[FULL_ECHO_MAX + 1];
    args_echo(t, sizeof t, s, len, FULL_ECHO_MAX, names);
    if (quoted) put(o, "\"");
    put(o, t);
    if (quoted) put(o, "\"");
}

/* One item of a list, or one value of an object. */
static void put_value(full_out *o, yyjson_val *v, const ev_names *names)
{
    char num[40];
    if (yyjson_is_str(v)) {
        put_text(o, yyjson_get_str(v), yyjson_get_len(v), true, names);
        return;
    }
    if (yyjson_is_bool(v)) {
        put(o, yyjson_get_bool(v) ? "true" : "false");
    } else if (yyjson_is_sint(v)) {
        (void)snprintf(num, sizeof num, "%lld", (long long)yyjson_get_sint(v));
        put(o, num);
    } else if (yyjson_is_uint(v)) {
        (void)snprintf(num, sizeof num, "%llu", (unsigned long long)yyjson_get_uint(v));
        put(o, num);
    } else if (yyjson_is_num(v)) {
        (void)snprintf(num, sizeof num, "%g", yyjson_get_num(v));
        put(o, num);
    } else {
        put(o, yyjson_is_arr(v) ? "[..]" : yyjson_is_obj(v) ? "{..}" : "null");
    }
}

/* The pairs, each piece masked by args_echo; the caller masks the whole once more. */
static void build(yyjson_val *args, char *dst, size_t cap, const ev_names *names)
{
    yyjson_val *key, *val, *item, *k2, *v2;
    size_t i, max, j, jmax;
    full_out o;

    if (cap == 0) {
        return;
    }
    dst[0] = '\0';
    if (!yyjson_is_obj(args)) {
        return;
    }
    o.dst = dst;
    o.cap = cap;
    o.used = 0;
    o.full = false;
    yyjson_obj_foreach(args, i, max, key, val) {
        size_t mark = o.used; /* where this pair begins, to take it back if it does not fit */
        if (!yyjson_is_arr(val) && !yyjson_is_obj(val)) {
            continue; /* the "tools/call" line already shows it */
        }
        put(&o, " ");
        put_text(&o, yyjson_get_str(key), yyjson_get_len(key), false, names);
        if (yyjson_is_arr(val)) {
            put(&o, "=[");
            yyjson_arr_foreach(val, j, jmax, item) {
                if (j > 0) put(&o, ",");
                put_value(&o, item, names);
            }
            put(&o, "]");
        } else {
            put(&o, "={");
            yyjson_obj_foreach(val, j, jmax, k2, v2) {
                if (j > 0) put(&o, " ");
                put_text(&o, yyjson_get_str(k2), yyjson_get_len(k2), false, names);
                put(&o, "=");
                put_value(&o, v2, names);
            }
            put(&o, "}");
        }
        if (o.full) {
            dst[mark] = '\0'; /* the pair did not fit whole: stop before it */
            return;
        }
    }
}

void args_describe_lists(yyjson_val *args, char *dst, size_t cap, const ev_names *names)
{
    size_t n;
    if (cap == 0) {
        return;
    }
    build(args, dst, cap, names);
    /* Once more over the finished text: a piece that ends in this PC's name and a backslash is
     * no name position by itself, and becomes one when the closing quote follows it (found by
     * fuzz_privacy). Masking never lengthens and changes nothing the second time. */
    n = ev_mask_text(dst, strlen(dst), names, NULL);
    dst[n] = '\0';
}
