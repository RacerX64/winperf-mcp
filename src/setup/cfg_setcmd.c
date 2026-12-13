/*
 * cfg_setcmd.c - change where this program's entry points, and nothing else (cfg_edit.h;
 * DESIGN.md D22, "Moving an entry").
 *
 * When the installed copy changes place (the service is added or removed) the entry's
 * "command" must name the new place. The person may have added arguments to the entry by then
 * (--no-log-file, the ping options), so the entry is not rewritten: only the text of the
 * command's value is replaced, in place.
 *
 * Where that text is, is found by a small walk over the entry's own members. The walk can be
 * simple because cfg_scan has already accepted the whole file as strict JSON, and it does not
 * have to be trusted: the result is read again by cfg_scan and then by yyjson, a different
 * reader, and must equal the original in every member of every object on the way down except
 * the one command, which must be exactly the new one. If not, nothing is returned.
 *
 * Pure: no Windows, no file. Tests: tests/test_cfg_edit.c, tests/fuzz/fuzz_cfg.c.
 */
#include "setup/cfg_edit.h"

#include <string.h>

#include "mcp/json.h" /* yyjson with the arena allocator */

static size_t skip_ws(const char *t, size_t i, size_t end)
{
    while (i < end && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) i++;
    return i;
}

/* t[i] is a string's opening quote. Just after its closing quote, or 0. */
static size_t string_end(const char *t, size_t i, size_t end)
{
    for (i++; i < end; i++) {
        if (t[i] == '\\') {
            i++; /* the escaped character is not a closing quote */
        } else if (t[i] == '"') {
            return i + 1;
        }
    }
    return 0;
}

/* Just after the value that starts at t[i], or 0. */
static size_t value_end(const char *t, size_t i, size_t end)
{
    size_t depth = 0;
    if (i >= end) return 0;
    if (t[i] == '"') return string_end(t, i, end);
    if (t[i] != '{' && t[i] != '[') { /* a number, true, false or null */
        while (i < end && t[i] != ',' && t[i] != '}' && t[i] != ']' && t[i] != ' ' && t[i] != '\t' && t[i] != '\n' && t[i] != '\r') i++;
        return i;
    }
    while (i < end) {
        if (t[i] == '"') {
            i = string_end(t, i, end);
            if (i == 0) return 0;
            continue;
        }
        if (t[i] == '{' || t[i] == '[') depth++;
        if (t[i] == '}' || t[i] == ']') {
            depth--;
            if (depth == 0) return i + 1;
        }
        i++;
    }
    return 0;
}

/* The value of the member "command" of the object t[open..end), when it is a string. */
static bool find_command(const char *t, size_t open, size_t end, cfg_span *v)
{
    static const char key[] = "\"command\"";
    size_t i;
    if (open >= end || t[open] != '{') return false;
    i = skip_ws(t, open + 1, end);
    while (i < end && t[i] == '"') {
        size_t key_end = string_end(t, i, end), val_end;
        bool is;
        if (key_end == 0) return false;
        is = key_end - i == sizeof key - 1 && memcmp(t + i, key, sizeof key - 1) == 0;
        i = skip_ws(t, key_end, end);
        if (i >= end || t[i] != ':') return false;
        i = skip_ws(t, i + 1, end);
        val_end = value_end(t, i, end);
        if (val_end == 0 || val_end > end) return false;
        if (is) {
            if (t[i] != '"') return false;
            v->at = i;
            v->end = val_end;
            return true;
        }
        i = skip_ws(t, val_end, end);
        if (i >= end || t[i] != ',') return false;
        i = skip_ws(t, i + 1, end);
    }
    return false;
}

/* `s` as a JSON string with its quotes, as cfg_add writes one. 0 when it does not fit. */
static size_t quoted(const char *s, char *out, size_t cap)
{
    static const char hex[] = "0123456789abcdef";
    size_t n = 0, k, len = strlen(s);
    if (cap < 6 * len + 2) return 0;
    out[n++] = '"';
    for (k = 0; k < len; k++) {
        unsigned char c = (unsigned char)s[k];
        if (c == '"' || c == '\\') {
            out[n++] = '\\';
            out[n++] = (char)c;
        } else if (c < 0x20) {
            out[n++] = '\\'; out[n++] = 'u'; out[n++] = '0'; out[n++] = '0';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 15u];
        } else {
            out[n++] = (char)c;
        }
    }
    out[n++] = '"';
    return n;
}

/* Are objects a and b the same, member for member and in the same order, except for the value
 * of member `key`, which both have at the same place? Those two values come back. */
static bool same_but_value(yyjson_val *a, yyjson_val *b, const char *key, yyjson_val **va, yyjson_val **vb)
{
    yyjson_obj_iter ia, ib;
    yyjson_val *ka, *kb;
    *va = *vb = NULL;
    if (!yyjson_is_obj(a) || !yyjson_is_obj(b) || yyjson_obj_size(a) != yyjson_obj_size(b)) return false;
    (void)yyjson_obj_iter_init(a, &ia);
    (void)yyjson_obj_iter_init(b, &ib);
    while ((ka = yyjson_obj_iter_next(&ia)) != NULL) {
        kb = yyjson_obj_iter_next(&ib);
        if (kb == NULL || !yyjson_equals(ka, kb)) return false;
        if (*va == NULL && yyjson_equals_str(ka, key)) {
            *va = yyjson_obj_iter_get_val(ka);
            *vb = yyjson_obj_iter_get_val(kb);
        } else if (!yyjson_equals(yyjson_obj_iter_get_val(ka), yyjson_obj_iter_get_val(kb))) {
            return false;
        }
    }
    return *va != NULL;
}

/* The second opinion: `after` is `before` with the entry's command changed from one that
 * names old_command's file to exactly new_command, and nothing else changed anywhere. */
static cfg_status second_opinion(const char *before, size_t before_len, size_t before_body, const char *after,
                                 size_t after_len, size_t after_body, const char *name, const char *old_command,
                                 const char *new_command)
{
    arena a;
    yyjson_alc alc;
    yyjson_doc *d0, *d1;
    cfg_status st = CFG_CHECK_FAILED;
    arena_init(&a, 24u * (before_len + after_len) + (1u << 16));
    alc = json_arena_allocator(&a);
    d0 = yyjson_read_opts((char *)(before + before_body), before_len - before_body, YYJSON_READ_NOFLAG, &alc, NULL);
    d1 = yyjson_read_opts((char *)(after + after_body), after_len - after_body, YYJSON_READ_NOFLAG, &alc, NULL);
    if (d0 != NULL && d1 != NULL) {
        yyjson_val *s0 = NULL, *s1 = NULL, *e0 = NULL, *e1 = NULL, *c0 = NULL, *c1 = NULL;
        if (same_but_value(yyjson_doc_get_root(d0), yyjson_doc_get_root(d1), CFG_SERVERS_KEY, &s0, &s1) &&
            same_but_value(s0, s1, name, &e0, &e1) && same_but_value(e0, e1, "command", &c0, &c1)) {
            const char *was = yyjson_get_str(c0);
            if (was != NULL && strlen(was) == yyjson_get_len(c0) && cfg_same_path(was, old_command) &&
                json_str_is(c1, new_command)) {
                st = CFG_OK;
            }
        }
    } else if (a.total_bytes >= a.cap_bytes) {
        st = CFG_NO_MEMORY;
    }
    arena_free(&a);
    return st;
}

cfg_status cfg_set_command(const char *text, size_t len, const char *name, const char *old_command,
                           const char *new_command, cfg_work *work, char *out, size_t cap, size_t *out_len)
{
    cfg_layout lay, after;
    cfg_status st;
    cfg_span v = {0, 0};
    char ins[6u * CFG_COMMAND_MAX + 2u];
    size_t n, new_len;
    if (out_len != NULL) *out_len = 0;
    if (out == NULL || out_len == NULL || new_command == NULL || new_command[0] == '\0' || strlen(new_command) > CFG_COMMAND_MAX) {
        return CFG_BAD_ARG;
    }
    st = cfg_check(text, len, name, old_command, work, NULL); /* still this program's own? */
    if (st != CFG_OK) return st;
    st = cfg_scan(text, len, name, work, &lay);
    if (st != CFG_OK) return st;
    if (!lay.ours.present || !lay.ours.is_object || lay.ours.value_end > len ||
        !find_command(text, lay.ours.value_at, lay.ours.value_end, &v) || v.at >= v.end || v.end > len) {
        return CFG_CHECK_FAILED; /* for example a key written with an escape: not touched */
    }
    n = quoted(new_command, ins, sizeof ins);
    if (n == 0) return CFG_BAD_ARG;
    new_len = len - (v.end - v.at) + n;
    if (cap < new_len) return CFG_NO_ROOM;
    memcpy(out, text, v.at);
    memcpy(out + v.at, ins, n);
    memcpy(out + v.at + n, text + v.end, len - v.end);

    st = cfg_scan(out, new_len, name, work, &after);
    if (st == CFG_OK && !(after.ours.present && after.ours.is_object)) st = CFG_CHECK_FAILED;
    if (st == CFG_OK) st = second_opinion(text, len, lay.body, out, new_len, after.body, name, old_command, new_command);
    if (st != CFG_OK) return st == CFG_NO_MEMORY ? st : CFG_CHECK_FAILED;
    *out_len = new_len;
    return CFG_OK;
}
