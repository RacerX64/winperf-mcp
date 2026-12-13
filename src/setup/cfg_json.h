/*
 * cfg_json.h - a strict reader for an AI client's JSON configuration file, which finds the one
 * place this program's entry goes (Phase 13, decision 5; build\p13-batch1.md).
 *
 * The installer may add one entry, `"<name>": {...}`, to the object `mcpServers` in a file that
 * belongs to another program and can hold that program's settings and other servers' keys and
 * tokens. So the file is never re-written from a parsed copy: the entry is spliced into the
 * original text, and this reader says where. It refuses anything it is not sure about, and a
 * refusal means nothing is written and the person is shown the steps instead:
 *   - not valid JSON (RFC 8259, nothing after the value), or not valid UTF-8;
 *   - a comment, a trailing comma, a duplicate key in any object;
 *   - a top level that is not an object, or an `mcpServers` that is not an object;
 *   - over CFG_MAX_BYTES, nested deeper than CFG_MAX_DEPTH, or more keys on one path than
 *     CFG_MAX_KEYS.
 * A byte-order mark at the start is allowed and kept.
 *
 * Pure: no Windows, no file, no allocation. Tests: tests/test_cfg_edit.c, tests/fuzz/fuzz_cfg.c.
 *
 * C note: a "span" is two positions in the text, [at, end): the bytes from `at` up to but not
 * including `end`. Nothing is copied; the spans point into the caller's text.
 */
#ifndef WP_SETUP_CFG_JSON_H
#define WP_SETUP_CFG_JSON_H

#include <stdbool.h>
#include <stddef.h>

#define CFG_MAX_BYTES (1024u * 1024u) /* Claude desktop's file was 33 KiB on the owner's PC */
#define CFG_MAX_DEPTH 64
#define CFG_MAX_KEYS 8192u            /* keys of the objects open at one time, for the duplicate check */
#define CFG_SERVERS_KEY "mcpServers"

typedef enum cfg_status {
    CFG_OK = 0,
    CFG_BAD_ARG,            /* our own name or command is not what this code accepts */
    CFG_TOO_LARGE,
    CFG_NOT_UTF8,
    CFG_NOT_JSON,
    CFG_COMMENT,
    CFG_DUPLICATE_KEY,
    CFG_TOO_DEEP,
    CFG_TOO_COMPLEX,        /* more than CFG_MAX_KEYS keys open at once */
    CFG_TOP_NOT_OBJECT,
    CFG_SERVERS_NOT_OBJECT,
    CFG_EXISTS,             /* add: an entry of that name is already there */
    CFG_ABSENT,             /* remove: no entry of that name */
    CFG_CHANGED,            /* remove: the entry is not as this program wrote it */
    CFG_NO_ROOM,            /* the caller's output buffer is too small */
    CFG_NO_MEMORY,
    CFG_CHECK_FAILED        /* the result did not pass the second opinion: nothing is returned */
} cfg_status;

/* The reason in words, for the person: why nothing was written. */
const char *cfg_status_text(cfg_status st);

typedef struct cfg_span {
    size_t at, end;
} cfg_span;

/* One object's outline. */
typedef struct cfg_object {
    size_t open, close;    /* the positions of '{' and '}' */
    size_t count;          /* members */
    size_t last_sep_at;    /* just after the '{' or ',' before the last member's key */
    size_t last_key_at;    /* the last member's key (its opening quote) */
    size_t last_value_end; /* just after the last member's value */
} cfg_object;

/* One member looked for by name in an object. */
typedef struct cfg_found {
    bool present;
    bool is_object;        /* its value is an object */
    bool is_last;          /* it is the object's last member */
    size_t index;          /* 0 for the first member */
    size_t key_at;         /* its key's opening quote */
    size_t value_at, value_end;
    size_t prev_value_end; /* index > 0: just after the member before it */
    size_t next_key_at;    /* not the last: the next member's key */
} cfg_found;

typedef struct cfg_layout {
    size_t body;           /* where the JSON starts: 3 after a byte-order mark, else 0 */
    cfg_object top;        /* the top-level object */
    cfg_found servers;     /* "mcpServers" in it */
    cfg_object srv;        /* the mcpServers object (when servers.present) */
    cfg_found ours;        /* `name` in mcpServers */
} cfg_layout;

/* Working memory for the duplicate-key check: about 128 KiB, so the caller keeps one in static
 * storage, not on the stack. */
typedef struct cfg_work {
    cfg_span keys[CFG_MAX_KEYS];
} cfg_work;

/* Reads text[0..len) and fills `lay`. `name`: the entry looked for, letters, digits, '-' and '_'
 * only. CFG_OK, or the reason the file is refused (`lay` is then not to be used). */
cfg_status cfg_scan(const char *text, size_t len, const char *name, cfg_work *work, cfg_layout *lay);

/* True for a name cfg_scan accepts. */
bool cfg_name_ok(const char *name);

#endif
