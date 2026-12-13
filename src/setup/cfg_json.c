/*
 * cfg_json.c - the strict reader of cfg_json.h: JSON by RFC 8259, with every doubt a refusal.
 *
 * It is a "recursive descent" reader: one function per kind of value, and a value that
 * contains values (an object, an array) calls the function for a value again. The depth is
 * capped, so a file of ten thousand '[' cannot exhaust the stack.
 */
#include "setup/cfg_json.h"

#include <stdint.h>
#include <string.h>

typedef enum role { R_OTHER = 0, R_TOP, R_SERVERS } role;

typedef struct scan {
    const unsigned char *t; /* the text */
    size_t n, i;            /* its length; the position being read */
    cfg_status st;          /* the first reason for refusing */
    cfg_span *keys;         /* keys of the objects open now (cfg_work) */
    size_t nkeys;
    const char *name;
    cfg_layout *lay;
} scan;

static bool scan_value(scan *s, int depth, role r, bool *is_object);

static bool fail(scan *s, cfg_status st)
{
    if (s->st == CFG_OK) s->st = st;
    return false;
}

/* Something other than what JSON allows here: a comment if it starts like one. */
static bool unexpected(scan *s)
{
    return fail(s, s->i < s->n && s->t[s->i] == '/' ? CFG_COMMENT : CFG_NOT_JSON);
}

static void skip_ws(scan *s)
{
    while (s->i < s->n && (s->t[s->i] == ' ' || s->t[s->i] == '\t' || s->t[s->i] == '\n' || s->t[s->i] == '\r')) s->i++;
}

static int hex_value(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* The four hex digits at t[at..at+4) as a number; false if they are not there. */
static bool hex4(const unsigned char *t, size_t n, size_t at, uint32_t *out)
{
    uint32_t v = 0;
    size_t k;
    if (at > n || n - at < 4) return false;
    for (k = 0; k < 4; k++) {
        int h = hex_value(t[at + k]);
        if (h < 0) return false;
        v = v * 16u + (uint32_t)h;
    }
    *out = v;
    return true;
}

/* The length of the well-formed UTF-8 character at p (2 to 4 bytes; p[0] >= 0x80), or 0.
 * Overlong forms, surrogates and values above U+10FFFF are not well formed. */
static size_t utf8_len(const unsigned char *p, size_t left)
{
    unsigned char a = p[0], b;
    size_t need, k;
    if (a >= 0xC2 && a <= 0xDF) need = 2;
    else if (a >= 0xE0 && a <= 0xEF) need = 3;
    else if (a >= 0xF0 && a <= 0xF4) need = 4;
    else return 0;
    if (left < need) return 0;
    b = p[1];
    if (b < 0x80 || b > 0xBF) return 0;
    if ((a == 0xE0 && b < 0xA0) || (a == 0xED && b > 0x9F) || (a == 0xF0 && b < 0x90) || (a == 0xF4 && b > 0x8F)) return 0;
    for (k = 2; k < need; k++) {
        if (p[k] < 0x80 || p[k] > 0xBF) return 0;
    }
    return need;
}

/* A string, from its opening quote to just after its closing one. */
static bool scan_string(scan *s, cfg_span *out)
{
    size_t i = s->i;
    if (i >= s->n || s->t[i] != '"') return unexpected(s);
    out->at = i++;
    for (;;) {
        unsigned char c;
        if (i >= s->n) return fail(s, CFG_NOT_JSON);
        c = s->t[i];
        if (c == '"') {
            i++;
            break;
        }
        if (c < 0x20) return fail(s, CFG_NOT_JSON); /* a raw control character, a NUL included */
        if (c == '\\') {
            uint32_t hi = 0, lo = 0;
            if (i + 1 >= s->n) return fail(s, CFG_NOT_JSON);
            switch (s->t[i + 1]) {
            case '"': case '\\': case '/': case 'b': case 'f': case 'n': case 'r': case 't':
                i += 2;
                break;
            case 'u':
                if (!hex4(s->t, s->n, i + 2, &hi)) return fail(s, CFG_NOT_JSON);
                i += 6;
                if (hi >= 0xD800u && hi <= 0xDBFFu) { /* the first half of a pair: the second must follow */
                    if (i + 1 >= s->n || s->t[i] != '\\' || s->t[i + 1] != 'u' || !hex4(s->t, s->n, i + 2, &lo) ||
                        lo < 0xDC00u || lo > 0xDFFFu) {
                        return fail(s, CFG_NOT_JSON);
                    }
                    i += 6;
                } else if (hi >= 0xDC00u && hi <= 0xDFFFu) {
                    return fail(s, CFG_NOT_JSON); /* a second half with no first */
                }
                break;
            default:
                return fail(s, CFG_NOT_JSON);
            }
            continue;
        }
        if (c < 0x80) {
            i++;
        } else {
            size_t k = utf8_len(s->t + i, s->n - i);
            if (k == 0) return fail(s, CFG_NOT_UTF8);
            i += k;
        }
    }
    out->end = i;
    s->i = i;
    return true;
}

/* The next character of a string already checked by scan_string, as a Unicode number; *i moves
 * past it. So "a", "a" and the same letter in any spelling compare equal. */
static uint32_t next_char(const unsigned char *t, size_t n, size_t *i)
{
    unsigned char c = t[*i];
    uint32_t v = 0, lo = 0;
    if (c == '\\') {
        unsigned char e = t[*i + 1];
        *i += 2;
        switch (e) {
        case 'b': return 8;
        case 'f': return 12;
        case 'n': return 10;
        case 'r': return 13;
        case 't': return 9;
        case 'u':
            (void)hex4(t, n, *i, &v);
            *i += 4;
            if (v >= 0xD800u && v <= 0xDBFFu) {
                (void)hex4(t, n, *i + 2, &lo);
                *i += 6;
                v = 0x10000u + ((v - 0xD800u) << 10) + (lo - 0xDC00u);
            }
            return v;
        default: return e; /* the quote, the backslash, the slash */
        }
    }
    if (c < 0x80) {
        *i += 1;
        return c;
    }
    if (c < 0xE0) {
        v = ((uint32_t)(c & 0x1Fu) << 6) | (uint32_t)(t[*i + 1] & 0x3Fu);
        *i += 2;
    } else if (c < 0xF0) {
        v = ((uint32_t)(c & 0x0Fu) << 12) | ((uint32_t)(t[*i + 1] & 0x3Fu) << 6) | (uint32_t)(t[*i + 2] & 0x3Fu);
        *i += 3;
    } else {
        v = ((uint32_t)(c & 0x07u) << 18) | ((uint32_t)(t[*i + 1] & 0x3Fu) << 12) |
            ((uint32_t)(t[*i + 2] & 0x3Fu) << 6) | (uint32_t)(t[*i + 3] & 0x3Fu);
        *i += 4;
    }
    return v;
}

/* Two keys, compared as the text they stand for (escapes read). */
static bool key_equal(const scan *s, cfg_span a, cfg_span b)
{
    size_t i = a.at + 1, j = b.at + 1;
    while (i < a.end - 1 && j < b.end - 1) {
        if (next_char(s->t, s->n, &i) != next_char(s->t, s->n, &j)) return false;
    }
    return i == a.end - 1 && j == b.end - 1;
}

/* A key against a plain ASCII name. */
static bool key_is(const scan *s, cfg_span a, const char *name)
{
    size_t i = a.at + 1, k = 0;
    while (i < a.end - 1 && name[k] != '\0') {
        if (next_char(s->t, s->n, &i) != (uint32_t)(unsigned char)name[k]) return false;
        k++;
    }
    return i == a.end - 1 && name[k] == '\0';
}

static bool is_digit(scan *s) { return s->i < s->n && s->t[s->i] >= '0' && s->t[s->i] <= '9'; }

static bool scan_number(scan *s)
{
    if (s->i < s->n && s->t[s->i] == '-') s->i++;
    if (!is_digit(s)) return unexpected(s);
    if (s->t[s->i] == '0') {
        s->i++; /* a leading zero stands alone */
    } else {
        while (is_digit(s)) s->i++;
    }
    if (s->i < s->n && s->t[s->i] == '.') {
        s->i++;
        if (!is_digit(s)) return fail(s, CFG_NOT_JSON);
        while (is_digit(s)) s->i++;
    }
    if (s->i < s->n && (s->t[s->i] == 'e' || s->t[s->i] == 'E')) {
        s->i++;
        if (s->i < s->n && (s->t[s->i] == '+' || s->t[s->i] == '-')) s->i++;
        if (!is_digit(s)) return fail(s, CFG_NOT_JSON);
        while (is_digit(s)) s->i++;
    }
    return true;
}

static bool scan_word(scan *s, const char *word)
{
    size_t k = strlen(word);
    if (s->n - s->i < k || memcmp(s->t + s->i, word, k) != 0) return fail(s, CFG_NOT_JSON);
    s->i += k;
    return true;
}

static bool scan_array(scan *s, int depth)
{
    bool is_object;
    s->i++; /* '[' */
    skip_ws(s);
    if (s->i < s->n && s->t[s->i] == ']') {
        s->i++;
        return true;
    }
    for (;;) {
        skip_ws(s);
        if (!scan_value(s, depth + 1, R_OTHER, &is_object)) return false;
        skip_ws(s);
        if (s->i >= s->n) return fail(s, CFG_NOT_JSON);
        if (s->t[s->i] == ',') {
            s->i++;
        } else if (s->t[s->i] == ']') {
            s->i++;
            return true;
        } else {
            return unexpected(s);
        }
    }
}

/* An object. For the top-level object and for mcpServers it also records the outline and the
 * member looked for there. */
static bool scan_object(scan *s, int depth, role r)
{
    cfg_object o;
    cfg_found *target = r == R_TOP ? &s->lay->servers : r == R_SERVERS ? &s->lay->ours : NULL;
    const char *want = r == R_TOP ? CFG_SERVERS_KEY : s->name;
    size_t base = s->nkeys, sep_at, k;
    bool after_target = false; /* the member before this one was the target */
    bool more;
    memset(&o, 0, sizeof o);
    o.open = s->i++;
    sep_at = s->i;
    skip_ws(s);
    more = !(s->i < s->n && s->t[s->i] == '}');
    while (more) {
        cfg_span key;
        size_t value_at;
        bool is_object = false, is_target;
        skip_ws(s);
        if (!scan_string(s, &key)) return false; /* a '}' here is a trailing comma */
        for (k = base; k < s->nkeys; k++) {
            if (key_equal(s, s->keys[k], key)) return fail(s, CFG_DUPLICATE_KEY);
        }
        if (s->nkeys >= CFG_MAX_KEYS) return fail(s, CFG_TOO_COMPLEX);
        s->keys[s->nkeys++] = key;
        skip_ws(s);
        if (s->i >= s->n || s->t[s->i] != ':') return unexpected(s);
        s->i++;
        skip_ws(s);
        value_at = s->i;
        is_target = target != NULL && key_is(s, key, want);
        if (after_target) {
            target->next_key_at = key.at;
            after_target = false;
        }
        if (!scan_value(s, depth + 1, is_target && r == R_TOP ? R_SERVERS : R_OTHER, &is_object)) return false;
        if (is_target) {
            target->present = true;
            target->is_object = is_object;
            target->index = o.count;
            target->key_at = key.at;
            target->value_at = value_at;
            target->value_end = s->i;
            target->prev_value_end = o.last_value_end;
            after_target = true;
        }
        o.last_sep_at = sep_at;
        o.last_key_at = key.at;
        o.last_value_end = s->i;
        o.count++;
        skip_ws(s);
        if (s->i >= s->n) return fail(s, CFG_NOT_JSON);
        if (s->t[s->i] == ',') {
            s->i++;
            sep_at = s->i;
        } else if (s->t[s->i] == '}') {
            more = false;
        } else {
            return unexpected(s);
        }
    }
    o.close = s->i++;
    if (target != NULL && target->present) target->is_last = target->index + 1 == o.count;
    if (r == R_TOP) s->lay->top = o;
    if (r == R_SERVERS) s->lay->srv = o;
    s->nkeys = base; /* this object's keys are done with */
    return true;
}

static bool scan_value(scan *s, int depth, role r, bool *is_object)
{
    cfg_span str;
    *is_object = false;
    if (depth > CFG_MAX_DEPTH) return fail(s, CFG_TOO_DEEP);
    if (s->i >= s->n) return fail(s, CFG_NOT_JSON);
    switch (s->t[s->i]) {
    case '{':
        *is_object = true;
        return scan_object(s, depth, r);
    case '[': return scan_array(s, depth);
    case '"': return scan_string(s, &str);
    case 't': return scan_word(s, "true");
    case 'f': return scan_word(s, "false");
    case 'n': return scan_word(s, "null");
    default: return scan_number(s); /* refuses anything that is not one */
    }
}

bool cfg_name_ok(const char *name)
{
    size_t k;
    if (name == NULL || name[0] == '\0') return false;
    for (k = 0; name[k] != '\0'; k++) {
        char c = name[k];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
        if (k >= 64) return false;
    }
    return true;
}

cfg_status cfg_scan(const char *text, size_t len, const char *name, cfg_work *work, cfg_layout *lay)
{
    scan s;
    bool is_object = false;
    if (text == NULL || work == NULL || lay == NULL || !cfg_name_ok(name)) return CFG_BAD_ARG;
    memset(lay, 0, sizeof *lay);
    if (len > CFG_MAX_BYTES) return CFG_TOO_LARGE;
    memset(&s, 0, sizeof s);
    s.t = (const unsigned char *)text;
    s.n = len;
    s.keys = work->keys;
    s.name = name;
    s.lay = lay;
    if (len >= 3 && s.t[0] == 0xEF && s.t[1] == 0xBB && s.t[2] == 0xBF) s.i = 3; /* a byte-order mark: kept */
    lay->body = s.i;
    skip_ws(&s);
    if (!scan_value(&s, 0, R_TOP, &is_object)) return s.st;
    skip_ws(&s);
    if (s.i != s.n) { /* something after the value */
        (void)unexpected(&s);
        return s.st;
    }
    if (!is_object) return CFG_TOP_NOT_OBJECT;
    if (lay->servers.present && !lay->servers.is_object) return CFG_SERVERS_NOT_OBJECT;
    return CFG_OK;
}

const char *cfg_status_text(cfg_status st)
{
    switch (st) {
    case CFG_OK: return "ok";
    case CFG_BAD_ARG: return "this program's own entry is not one it can write";
    case CFG_TOO_LARGE: return "the file is larger than 1 MiB";
    case CFG_NOT_UTF8: return "the file is not valid UTF-8 text";
    case CFG_NOT_JSON: return "the file is not valid JSON";
    case CFG_COMMENT: return "the file has a comment in it, which JSON does not allow";
    case CFG_DUPLICATE_KEY: return "the file names the same key twice in one object";
    case CFG_TOO_DEEP: return "the file is nested too deeply";
    case CFG_TOO_COMPLEX: return "the file has too many keys";
    case CFG_TOP_NOT_OBJECT: return "the file's top level is not an object";
    case CFG_SERVERS_NOT_OBJECT: return "mcpServers is not an object";
    case CFG_EXISTS: return "an entry of that name is already there";
    case CFG_ABSENT: return "there is no entry of that name";
    case CFG_CHANGED: return "the entry is not as this program wrote it";
    case CFG_NO_ROOM: return "the result does not fit";
    case CFG_NO_MEMORY: return "out of memory";
    case CFG_CHECK_FAILED:
    default: return "the result did not pass its check, so nothing was written";
    }
}
