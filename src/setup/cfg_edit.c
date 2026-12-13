/*
 * cfg_edit.c - cfg_edit.h: the splice, and the second opinion on it.
 */
#include "setup/cfg_edit.h"

#include <string.h>

#include "mcp/json.h" /* yyjson with the arena allocator */

#define ARG_STDIO "--stdio"

/* ---- building the entry's text -------------------------------------------------------------- */

typedef struct buf {
    char *p;
    size_t cap, n;
    bool ok;
} buf;

static void put(buf *b, const char *s, size_t n)
{
    if (!b->ok || b->cap - b->n < n) {
        b->ok = false;
        return;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
}

static void puts_(buf *b, const char *s) { put(b, s, strlen(s)); }

/* `s` as the inside of a JSON string: the quote and the backslash escaped, control characters
 * as \u00XX. Bytes above 0x7F pass as they are (the caller's UTF-8). */
static void put_escaped(buf *b, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    size_t k;
    for (k = 0; s[k] != '\0'; k++) {
        unsigned char c = (unsigned char)s[k];
        char e[6];
        if (c == '"' || c == '\\') {
            e[0] = '\\';
            e[1] = (char)c;
            put(b, e, 2);
        } else if (c < 0x20) {
            e[0] = '\\'; e[1] = 'u'; e[2] = '0'; e[3] = '0';
            e[4] = hex[c >> 4];
            e[5] = hex[c & 15u];
            put(b, e, 6);
        } else {
            put(b, s + k, 1);
        }
    }
}

/* "<name>": {"command": "<command>", "args": ["--stdio"]} */
static void put_entry(buf *b, const char *name, const char *command)
{
    puts_(b, "\"");
    puts_(b, name);
    puts_(b, "\": {\"command\": \"");
    put_escaped(b, command);
    puts_(b, "\", \"args\": [\"" ARG_STDIO "\"]}");
}

static bool command_ok(const char *command)
{
    size_t n = command != NULL ? strlen(command) : 0;
    return n > 0 && n <= CFG_COMMAND_MAX;
}

/* ---- the second opinion --------------------------------------------------------------------- */

static yyjson_doc *read_doc(arena *a, const char *text, size_t len, size_t body)
{
    yyjson_alc alc = json_arena_allocator(a);
    /* yyjson takes a non-const pointer because some flags let it parse in place; without
     * them it only reads. */
    return yyjson_read_opts((char *)(text + body), len - body, YYJSON_READ_NOFLAG, &alc, NULL);
}

/* The entry as cfg_add writes it: a "command" equal to `command` and "args" equal to
 * ["--stdio"]. Other keys do not matter. */
static bool entry_as_written(yyjson_val *entry, const char *command)
{
    yyjson_val *cmd = yyjson_obj_get(entry, "command"), *args = yyjson_obj_get(entry, "args");
    return yyjson_is_obj(entry) && json_str_is(cmd, command) && yyjson_is_arr(args) && yyjson_arr_size(args) == 1 &&
           json_str_is(yyjson_arr_get_first(args), ARG_STDIO);
}

/* The entry is this program's own: its "command" still names `command`'s file (D22). */
static bool entry_names(yyjson_val *entry, const char *command)
{
    yyjson_val *cmd = yyjson_obj_get(entry, "command");
    const char *s = yyjson_get_str(cmd);
    return yyjson_is_obj(entry) && s != NULL && strlen(s) == yyjson_get_len(cmd) && cfg_same_path(s, command);
}

/* The entry holds more than cfg_add wrote: other arguments, or a key of the person's. */
static bool entry_has_more(yyjson_val *entry)
{
    yyjson_obj_iter it;
    yyjson_val *k, *args = yyjson_obj_get(entry, "args");
    if (!(yyjson_is_arr(args) && yyjson_arr_size(args) == 1 && json_str_is(yyjson_arr_get_first(args), ARG_STDIO))) return true;
    (void)yyjson_obj_iter_init(entry, &it);
    while ((k = yyjson_obj_iter_next(&it)) != NULL) {
        if (!yyjson_equals_str(k, "command") && !yyjson_equals_str(k, "args") && !yyjson_equals_str(k, "disabled")) return true;
    }
    return false;
}

/* Are the objects `small` and `big` the same, member for member and in the same order, except
 * that `big` has one more member, named `skip`? Its value comes back in *extra. */
static bool same_but_one(yyjson_val *small, yyjson_val *big, const char *skip, yyjson_val **extra)
{
    yyjson_obj_iter si, bi;
    yyjson_val *bk, *sk;
    size_t skip_len = strlen(skip);
    bool seen = false;
    *extra = NULL;
    if (!yyjson_is_obj(small) || !yyjson_is_obj(big) || yyjson_obj_size(big) != yyjson_obj_size(small) + 1) return false;
    (void)yyjson_obj_iter_init(small, &si);
    (void)yyjson_obj_iter_init(big, &bi);
    while ((bk = yyjson_obj_iter_next(&bi)) != NULL) {
        if (!seen && yyjson_get_len(bk) == skip_len && memcmp(yyjson_get_str(bk), skip, skip_len) == 0) {
            seen = true;
            *extra = yyjson_obj_iter_get_val(bk);
            continue;
        }
        sk = yyjson_obj_iter_next(&si);
        if (sk == NULL || !yyjson_equals(sk, bk) || !yyjson_equals(yyjson_obj_iter_get_val(sk), yyjson_obj_iter_get_val(bk))) {
            return false;
        }
    }
    return seen;
}

/* `with` is `without` plus the entry and nothing else. `exact`: the entry is exactly as
 * cfg_add writes it (an add); otherwise it is this program's own by D22's rule (a remove),
 * whatever else the person put inside it. `whole_servers`: the entry came with
 * its own mcpServers, which `without` does not have. */
static cfg_status second_opinion(const char *without, size_t without_len, size_t without_body, const char *with,
                                 size_t with_len, size_t with_body, const char *name, const char *command,
                                 bool whole_servers, bool exact)
{
    arena a;
    yyjson_doc *d0, *d1;
    yyjson_val *r0, *r1, *extra = NULL, *entry = NULL;
    cfg_status st = CFG_CHECK_FAILED;
    arena_init(&a, 24u * (without_len + with_len) + (1u << 16));
    d0 = read_doc(&a, without, without_len, without_body);
    d1 = read_doc(&a, with, with_len, with_body);
    if (d0 != NULL && d1 != NULL) {
        r0 = yyjson_doc_get_root(d0);
        r1 = yyjson_doc_get_root(d1);
        if (whole_servers) {
            /* top levels equal but for mcpServers, which holds the entry alone */
            if (same_but_one(r0, r1, CFG_SERVERS_KEY, &extra) && yyjson_is_obj(extra) && yyjson_obj_size(extra) == 1) {
                entry = yyjson_obj_get(extra, name);
            }
        } else {
            /* top levels equal member for member, except inside mcpServers, which differs by the entry */
            yyjson_obj_iter i0, i1;
            yyjson_val *k0, *k1;
            bool same = yyjson_is_obj(r0) && yyjson_is_obj(r1) && yyjson_obj_size(r0) == yyjson_obj_size(r1);
            if (same) {
                (void)yyjson_obj_iter_init(r0, &i0);
                (void)yyjson_obj_iter_init(r1, &i1);
                while (same && (k0 = yyjson_obj_iter_next(&i0)) != NULL) {
                    yyjson_val *v0 = yyjson_obj_iter_get_val(k0), *v1;
                    k1 = yyjson_obj_iter_next(&i1);
                    v1 = k1 != NULL ? yyjson_obj_iter_get_val(k1) : NULL;
                    if (k1 == NULL || !yyjson_equals(k0, k1)) {
                        same = false;
                    } else if (yyjson_equals_str(k0, CFG_SERVERS_KEY)) {
                        same = same_but_one(v0, v1, name, &entry);
                    } else {
                        same = yyjson_equals(v0, v1);
                    }
                }
            }
            if (!same) entry = NULL;
        }
        if (entry != NULL && (exact ? entry_as_written(entry, command) : entry_names(entry, command))) st = CFG_OK;
    } else if (a.total_bytes >= a.cap_bytes) {
        st = CFG_NO_MEMORY;
    }
    arena_free(&a);
    return st;
}

/* ---- add ------------------------------------------------------------------------------------ */

cfg_status cfg_add(const char *text, size_t len, const char *name, const char *command, cfg_work *work,
                   char *out, size_t cap, size_t *out_len, bool *created_servers)
{
    cfg_layout lay, after;
    cfg_status st;
    char ins[CFG_ADD_ROOM];
    buf b;
    size_t at;
    bool created;
    if (out_len != NULL) *out_len = 0;
    if (created_servers != NULL) *created_servers = false;
    if (out == NULL || out_len == NULL || created_servers == NULL || !command_ok(command)) return CFG_BAD_ARG;
    st = cfg_scan(text, len, name, work, &lay);
    if (st != CFG_OK) return st;
    if (lay.ours.present) return CFG_EXISTS;

    b.p = ins;
    b.cap = sizeof ins;
    b.n = 0;
    b.ok = true;
    created = !lay.servers.present;
    if (!created) {
        if (lay.srv.count > 0) {
            /* after the last server, with the same space before the key as the last one has */
            at = lay.srv.last_value_end;
            puts_(&b, ",");
            put(&b, text + lay.srv.last_sep_at, lay.srv.last_key_at - lay.srv.last_sep_at);
        } else {
            at = lay.srv.open + 1; /* an empty mcpServers: straight after its '{' */
        }
        put_entry(&b, name, command);
    } else {
        if (lay.top.count > 0) {
            at = lay.top.last_value_end;
            puts_(&b, ",");
            put(&b, text + lay.top.last_sep_at, lay.top.last_key_at - lay.top.last_sep_at);
        } else {
            at = lay.top.open + 1;
        }
        puts_(&b, "\"" CFG_SERVERS_KEY "\": {");
        put_entry(&b, name, command);
        puts_(&b, "}");
    }
    if (!b.ok || cap < len + b.n) return CFG_NO_ROOM;

    memcpy(out, text, at);
    memcpy(out + at, ins, b.n);
    memcpy(out + at + b.n, text + at, len - at);

    /* The result must read as the original plus the entry, by both readers. */
    st = cfg_scan(out, len + b.n, name, work, &after);
    if (st == CFG_OK && !(after.ours.present && after.ours.is_object)) st = CFG_CHECK_FAILED;
    if (st == CFG_OK) st = second_opinion(text, len, lay.body, out, len + b.n, after.body, name, command, created, true);
    if (st != CFG_OK) return st == CFG_NO_MEMORY ? st : CFG_CHECK_FAILED;
    *out_len = len + b.n;
    *created_servers = created;
    return CFG_OK;
}

/* ---- check and remove ----------------------------------------------------------------------- */

/* Reads the file and says whether our entry is there and still ours. Fills `lay` on CFG_OK. */
static cfg_status find_ours(const char *text, size_t len, const char *name, const char *command, cfg_work *work,
                            cfg_layout *lay, bool *more)
{
    arena a;
    yyjson_doc *d;
    cfg_status st;
    if (more != NULL) *more = false;
    if (!command_ok(command)) return CFG_BAD_ARG;
    st = cfg_scan(text, len, name, work, lay);
    if (st != CFG_OK) return st;
    if (!lay->ours.present) return CFG_ABSENT;
    if (!lay->ours.is_object) return CFG_CHANGED;
    arena_init(&a, 24u * len + (1u << 16));
    d = read_doc(&a, text, len, lay->body);
    if (d == NULL) {
        st = a.total_bytes >= a.cap_bytes ? CFG_NO_MEMORY : CFG_CHECK_FAILED;
    } else {
        yyjson_val *servers = yyjson_obj_get(yyjson_doc_get_root(d), CFG_SERVERS_KEY);
        yyjson_val *entry = yyjson_obj_get(servers, name);
        st = entry_names(entry, command) ? CFG_OK : CFG_CHANGED;
        if (st == CFG_OK && more != NULL) *more = entry_has_more(entry);
    }
    arena_free(&a);
    return st;
}

cfg_status cfg_check(const char *text, size_t len, const char *name, const char *command, cfg_work *work, bool *more)
{
    cfg_layout lay;
    return find_ours(text, len, name, command, work, &lay, more);
}

/* The run of bytes to take out so that member `m` of object `o` is gone: the member with the
 * comma that separated it from a neighbour. */
static void cut_member(const cfg_object *o, const cfg_found *m, size_t *from, size_t *to)
{
    if (o->count == 1) { /* the only one: the object keeps whatever space it had */
        *from = m->key_at;
        *to = m->value_end;
    } else if (m->is_last) { /* from the end of the one before: its comma, the space, the member */
        *from = m->prev_value_end;
        *to = m->value_end;
    } else { /* up to the next key: the member, its comma, the space */
        *from = m->key_at;
        *to = m->next_key_at;
    }
}

cfg_status cfg_remove(const char *text, size_t len, const char *name, const char *command, bool created_servers,
                      cfg_work *work, char *out, size_t cap, size_t *out_len, bool *more)
{
    cfg_layout lay, after;
    cfg_status st;
    size_t from = 0, to = 0;
    bool whole;
    if (out_len != NULL) *out_len = 0;
    if (more != NULL) *more = false;
    if (out == NULL || out_len == NULL) return CFG_BAD_ARG;
    st = find_ours(text, len, name, command, work, &lay, more);
    if (st != CFG_OK) return st;

    /* The mcpServers this program added goes with the entry, if it holds nothing else. */
    whole = created_servers && lay.srv.count == 1;
    if (whole) {
        cut_member(&lay.top, &lay.servers, &from, &to);
    } else {
        cut_member(&lay.srv, &lay.ours, &from, &to);
    }
    if (from > to || to > len) return CFG_CHECK_FAILED;
    if (cap < len - (to - from)) return CFG_NO_ROOM;
    memcpy(out, text, from);
    memcpy(out + from, text + to, len - to);

    st = cfg_scan(out, len - (to - from), name, work, &after);
    if (st == CFG_OK && after.ours.present) st = CFG_CHECK_FAILED;
    if (st == CFG_OK) {
        st = second_opinion(out, len - (to - from), after.body, text, len, lay.body, name, command, whole, false);
    }
    if (st != CFG_OK) {
        if (more != NULL) *more = false;
        return st == CFG_NO_MEMORY ? st : CFG_CHECK_FAILED;
    }
    *out_len = len - (to - from);
    return CFG_OK;
}
