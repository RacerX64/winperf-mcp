/*
 * reg_record.c - reg_record.h: the client table and the record's text.
 */
#include "setup/reg_record.h"

#include <string.h>

#include "mcp/json.h"

static const reg_client CLIENTS[REG_CLIENT_COUNT] = {
    {"claude-desktop", "Claude desktop", "claude"},
    {"antigravity", "Antigravity", "antigravity"},
};

const reg_client *reg_client_of(reg_client_id id)
{
    return (int)id >= 0 && id < REG_CLIENT_COUNT ? &CLIENTS[id] : NULL;
}

reg_client_id reg_client_named(const char *name)
{
    int i;
    for (i = 0; name != NULL && i < REG_CLIENT_COUNT; i++) {
        size_t n = strlen(CLIENTS[i].name);
        if (strlen(name) == n && memcmp(name, CLIENTS[i].name, n) == 0) return (reg_client_id)i;
    }
    return REG_CLIENT_COUNT;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

bool reg_client_is_process(const reg_client *c, const char *process_name)
{
    size_t k, n;
    if (c == NULL || process_name == NULL) return false;
    n = strlen(c->process);
    for (k = 0; k < n; k++) {
        if (lower(process_name[k]) != c->process[k]) return false; /* stops at a shorter name's zero too */
    }
    if (process_name[n] == '\0') return true;
    return lower(process_name[n]) == '.' && lower(process_name[n + 1]) == 'e' && lower(process_name[n + 2]) == 'x' &&
           lower(process_name[n + 3]) == 'e' && process_name[n + 4] == '\0';
}

/* Copies an SDDL text without the "AI" and "AR" flags of its access-rule part ("D:"). False
 * if it does not fit. Only the first "D:" outside parentheses starts that part. */
static bool sddl_core(const char *in, char *out, size_t cap)
{
    size_t i = 0, n = 0;
    int depth = 0;
    bool flags = false; /* between "D:" and the first '(' */
    while (in[i] != '\0') {
        if (in[i] == '(') {
            depth++;
            flags = false;
        } else if (in[i] == ')') {
            depth--;
        } else if (depth == 0 && in[i] == 'D' && in[i + 1] == ':') {
            flags = true;
        } else if (flags && in[i] == 'A' && (in[i + 1] == 'I' || in[i + 1] == 'R')) {
            i += 2;
            continue;
        }
        if (n + 1 >= cap) return false;
        out[n++] = in[i++];
    }
    out[n] = '\0';
    return true;
}

bool reg_sddl_same(const char *a, const char *b)
{
    static char x[4096], y[4096];
    if (a == NULL || b == NULL || a[0] == '\0' || b[0] == '\0') return false;
    return sddl_core(a, x, sizeof x) && sddl_core(b, y, sizeof y) && strcmp(x, y) == 0;
}

/* ---- writing -------------------------------------------------------------------------------- */

typedef struct out_buf {
    char *p;
    size_t cap, n;
    bool ok;
} out_buf;

static void put(out_buf *b, const char *s, size_t n)
{
    if (!b->ok || b->cap - b->n < n) {
        b->ok = false;
        return;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
}

static void put_text(out_buf *b, const char *s) { put(b, s, strlen(s)); }

/* "key": "value" with the value escaped as a JSON string. */
static void put_string(out_buf *b, const char *key, const char *value)
{
    static const char hex[] = "0123456789abcdef";
    size_t k;
    put_text(b, "\"");
    put_text(b, key);
    put_text(b, "\": \"");
    for (k = 0; value[k] != '\0'; k++) {
        unsigned char c = (unsigned char)value[k];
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
            put(b, value + k, 1);
        }
    }
    put_text(b, "\"");
}

size_t reg_record_write(const reg_record *r, char *out, size_t cap)
{
    out_buf b;
    int i;
    bool first = true;
    b.p = out;
    b.cap = cap;
    b.n = 0;
    b.ok = true;
    put_text(&b, "{\n  \"version\": 1,\n  \"clients\": {");
    for (i = 0; i < REG_CLIENT_COUNT; i++) {
        const reg_entry *e = &r->e[i];
        if (!e->present) continue;
        put_text(&b, first ? "\n    \"" : ",\n    \"");
        first = false;
        put_text(&b, CLIENTS[i].name);
        put_text(&b, "\": {");
        put_string(&b, "file", e->file);
        put_text(&b, ", ");
        put_string(&b, "command", e->command);
        put_text(&b, e->created_servers ? ", \"created_servers\": true, " : ", \"created_servers\": false, ");
        put_string(&b, "backup", e->backup);
        put_text(&b, "}");
    }
    put_text(&b, first ? "}\n}\n" : "\n  }\n}\n");
    return b.ok ? b.n : 0;
}

/* ---- reading -------------------------------------------------------------------------------- */

/* The string member `key` of `obj` into dst (cap bytes with the zero). False if it is missing,
 * not a string, holds a zero byte or does not fit. */
static bool get_string(yyjson_val *obj, const char *key, char *dst, size_t cap)
{
    yyjson_val *v = yyjson_obj_get(obj, key);
    const char *s = yyjson_get_str(v);
    size_t n = yyjson_get_len(v);
    if (s == NULL || n >= cap || strlen(s) != n) return false;
    memcpy(dst, s, n + 1);
    return true;
}

bool reg_record_read(const char *text, size_t len, reg_record *r)
{
    arena a;
    yyjson_alc alc;
    yyjson_doc *d;
    yyjson_val *root, *clients;
    bool ok = false;
    int i;
    size_t k;
    memset(r, 0, sizeof *r);
    for (k = 0; k < len; k++) {
        if (text[k] != ' ' && text[k] != '\t' && text[k] != '\r' && text[k] != '\n') break;
    }
    if (k == len) return true; /* no record yet */
    if (len > REG_RECORD_MAX) return false;
    arena_init(&a, 24u * len + (1u << 16));
    alc = json_arena_allocator(&a);
    d = yyjson_read_opts((char *)text, len, YYJSON_READ_NOFLAG, &alc, NULL); /* reads only; see cfg_edit.c */
    root = d != NULL ? yyjson_doc_get_root(d) : NULL;
    clients = yyjson_obj_get(root, "clients");
    if (yyjson_is_obj(root) && yyjson_get_int(yyjson_obj_get(root, "version")) == 1 && yyjson_is_obj(clients)) {
        ok = true;
        for (i = 0; ok && i < REG_CLIENT_COUNT; i++) {
            yyjson_val *c = yyjson_obj_get(clients, CLIENTS[i].name), *made = yyjson_obj_get(c, "created_servers");
            reg_entry *e = &r->e[i];
            if (c == NULL) continue;
            ok = yyjson_is_obj(c) && yyjson_is_bool(made) && get_string(c, "file", e->file, sizeof e->file) &&
                 get_string(c, "command", e->command, sizeof e->command) &&
                 get_string(c, "backup", e->backup, sizeof e->backup) && e->file[0] != '\0' && e->command[0] != '\0';
            e->created_servers = ok && yyjson_get_bool(made);
            e->present = ok;
        }
    }
    arena_free(&a);
    if (!ok) memset(r, 0, sizeof *r);
    return ok;
}
