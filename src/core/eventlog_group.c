#include "core/eventlog.h"

#include "core/text.h"

#include <stdlib.h>
#include <string.h>

const char *const ev_log_names[EV_LOG_COUNT] = {"System", "Application", "Setup"};
const char *const ev_severity_names[5] = {"", "critical", "error", "warning", "info"};

ev_severity ev_severity_of(uint8_t level_raw)
{
    switch (level_raw) {
    case 1: return EV_CRITICAL;
    case 2: return EV_ERROR;
    case 3: return EV_WARNING;
    default: return EV_INFO; /* 0 LogAlways, 4 Information, 5 Verbose, anything custom */
    }
}

bool ev_provider_name_ok(const char *s, size_t len)
{
    size_t i;
    if (len == 0 || len >= EV_PROVIDER_MAX) {
        return false;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == ' ' || c == '.' || c == '_' || c == '-' || c == '/';
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* ASCII-only, case-insensitive equality (provider names are compared this way by Windows;
 * non-ASCII bytes must match exactly). */
static bool same_name(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        unsigned char x = (unsigned char)*a++;
        unsigned char y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
        if (x != y) {
            return false;
        }
    }
    return *a == *b;
}

/* FNV-1a: a simple, well-known hash. Groups are found through a small hash table so that
 * thousands of events do not each scan every group. */
static uint32_t key_hash(ev_log log, uint32_t id, const char *provider)
{
    uint32_t h = 2166136261u;
    size_t i;
    h = (h ^ (uint32_t)log) * 16777619u;
    for (i = 0; i < 4; i++) {
        h = (h ^ ((id >> (8u * i)) & 0xFFu)) * 16777619u;
    }
    while (*provider != '\0') {
        h = (h ^ (unsigned char)*provider++) * 16777619u;
    }
    return h;
}

wp_status ev_grouper_init(ev_grouper *g, arena *a, const char *const *providers, size_t provider_count)
{
    memset(g, 0, sizeof *g);
    g->arena = a;
    g->providers = providers;
    g->provider_count = provider_count;
    g->slot_count = EV_MAX_GROUPS * 2u; /* at most half full, so probing stays short */
    g->groups = arena_alloc(a, EV_MAX_GROUPS * sizeof g->groups[0]);
    g->slots = arena_alloc(a, g->slot_count * sizeof g->slots[0]);
    return g->groups != NULL && g->slots != NULL ? WP_OK : WP_ERR_NOMEM;
}

static bool provider_wanted(const ev_grouper *g, const char *provider)
{
    size_t i;
    if (g->provider_count == 0) {
        return true;
    }
    for (i = 0; i < g->provider_count; i++) {
        if (same_name(g->providers[i], provider)) {
            return true;
        }
    }
    return false;
}

wp_status ev_grouper_add(ev_grouper *g, const ev_record *r, long *group_index, bool *is_new)
{
    size_t slot;
    *group_index = -1;
    *is_new = false;
    if (!provider_wanted(g, r->provider)) {
        return WP_OK;
    }
    g->matched++;
    slot = key_hash(r->log, r->event_id, r->provider) & (g->slot_count - 1u);
    for (;;) {
        uint32_t s = g->slots[slot];
        if (s == 0) {
            ev_group *n;
            if (g->group_count >= EV_MAX_GROUPS) {
                g->dropped++;
                return WP_OK;
            }
            n = &g->groups[g->group_count];
            n->log = r->log;
            (void)memcpy(n->provider, r->provider, sizeof n->provider);
            n->provider[sizeof n->provider - 1u] = '\0';
            n->event_id = r->event_id;
            n->severity = ev_severity_of(r->level_raw);
            n->count = 1;
            n->first_filetime = n->last_filetime = r->time_filetime;
            g->slots[slot] = (uint32_t)(g->group_count + 1u);
            *group_index = (long)g->group_count;
            *is_new = true;
            g->group_count++;
            return WP_OK;
        }
        {
            ev_group *e = &g->groups[s - 1u];
            if (e->log == r->log && e->event_id == r->event_id && strcmp(e->provider, r->provider) == 0) {
                e->count++;
                /* Events arrive newest first, but take min/max anyway: a log's order is
                 * by record number, which can differ slightly from TimeCreated. */
                if (r->time_filetime < e->first_filetime) e->first_filetime = r->time_filetime;
                if (r->time_filetime > e->last_filetime) e->last_filetime = r->time_filetime;
                *group_index = (long)(s - 1u);
                return WP_OK;
            }
        }
        slot = (slot + 1u) & (g->slot_count - 1u); /* linear probing: try the next slot */
    }
}

/* Messages follow the rules every untrusted string follows (core/text.h): whitespace
 * collapsed, control and invisible characters replaced, cut at `max_chars` characters. */
bool ev_message_clean(char *dst, size_t cap, const char *src, size_t len, size_t max_chars)
{
    return text_clean(dst, cap, src, len, max_chars, 0);
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_hex(char c)
{
    return is_digit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

/*
 * The well-known SIDs kept as they are: the fixed values on Microsoft's "Security
 * identifiers" page (learn.microsoft.com/windows-server/identity/ad-ds/manage/
 * understand-security-identifiers, read 2026-11-28), plus every builtin alias
 * S-1-5-32-<alias> (sid_allowed). COLLECTOR_NOTES section 5 lists them with the source.
 */
static const char *const sid_allow[] = {
    "S-1-0-0", "S-1-1-0", "S-1-2-0", "S-1-2-1", "S-1-3-0", "S-1-3-1", "S-1-3-2", "S-1-3-3",
    "S-1-3-4", "S-1-4", "S-1-5", "S-1-5-1", "S-1-5-2", "S-1-5-3", "S-1-5-4", "S-1-5-6",
    "S-1-5-7", "S-1-5-8", "S-1-5-9", "S-1-5-10", "S-1-5-11", "S-1-5-12", "S-1-5-13",
    "S-1-5-14", "S-1-5-15", "S-1-5-17", "S-1-5-18", "S-1-5-19", "S-1-5-20", "S-1-5-80",
    "S-1-5-80-0", "S-1-5-83-0", "S-1-5-113", "S-1-5-114", "S-1-5-64-10", "S-1-5-64-14",
    "S-1-5-64-21",
};

/* Where one SID's parts are in the text: positions and lengths, never copies. */
typedef struct sid_token {
    size_t len;                       /* the whole token, "S-1-...-<last>" */
    size_t auth, auth_len;            /* identifier authority: decimal, or 0x + hex */
    size_t first, first_len;          /* first sub-authority */
    size_t last, last_len;            /* last sub-authority (the RID of an account SID) */
    size_t subs;                      /* how many sub-authorities */
} sid_token;

/* Is there a SID-shaped token at s[r]? "S-1-<authority>" then any number of
 * "-<digits>". 'S' may be lower case; the revision must be exactly 1. No word boundary
 * is required on either side, so a SID glued to other text is still found
 * (default-deny: masking too much is harmless, too little is not). */
static bool sid_parse(const char *s, size_t len, size_t r, sid_token *t)
{
    size_t q = r + 4u;
    if (len - r < 5u || (s[r] != 'S' && s[r] != 's') || s[r + 1u] != '-' || s[r + 2u] != '1' ||
        s[r + 3u] != '-') {
        return false;
    }
    memset(t, 0, sizeof *t);
    t->auth = q;
    if (q + 2u < len && s[q] == '0' && (s[q + 1u] == 'x' || s[q + 1u] == 'X') && is_hex(s[q + 2u])) {
        q += 2u;
        while (q < len && is_hex(s[q])) q++;
    } else {
        while (q < len && is_digit(s[q])) q++;
    }
    t->auth_len = q - t->auth;
    if (t->auth_len == 0) {
        return false;
    }
    while (q + 1u < len && s[q] == '-' && is_digit(s[q + 1u])) {
        size_t start = ++q;
        while (q < len && is_digit(s[q])) q++;
        if (t->subs == 0) {
            t->first = start;
            t->first_len = q - start;
        }
        t->last = start;
        t->last_len = q - start;
        t->subs++;
    }
    t->len = q - r;
    return true;
}

static bool part_is(const char *s, size_t at, size_t n, const char *text)
{
    return strlen(text) == n && memcmp(s + at, text, n) == 0;
}

static bool sid_allowed(const char *s, size_t r, const sid_token *t)
{
    size_t i;
    if (part_is(s, t->auth, t->auth_len, "5") && t->subs == 2u && part_is(s, t->first, t->first_len, "32")) {
        return true; /* S-1-5-32-<alias>: a builtin group (Administrators, Users, ...) */
    }
    for (i = 0; i < sizeof sid_allow / sizeof sid_allow[0]; i++) {
        /* compare after the 'S', which may be either case */
        if (strlen(sid_allow[i]) == t->len && memcmp(s + r + 1u, sid_allow[i] + 1, t->len - 1u) == 0) {
            return true;
        }
    }
    return false;
}

size_t ev_mask_sids(char *s, size_t len)
{
    size_t r = 0, w = 0; /* read and write positions; w <= r always */

    while (r < len) {
        sid_token t;
        if (!sid_parse(s, len, r, &t) || sid_allowed(s, r, &t)) {
            s[w++] = s[r++];
            continue;
        }
        if (part_is(s, t.auth, t.auth_len, "5") && t.subs == 5u && part_is(s, t.first, t.first_len, "21") &&
            t.last_len <= 10u) {
            /* S-1-5-21-<a>-<b>-<c>-<RID>: keep the RID. The RID sits at least 15 bytes
             * after r and w <= r, so writing 11 bytes at w cannot reach it; memmove
             * handles the overlap of moving it left. */
            (void)memcpy(s + w, "S-1-5-21-*-", 11u);
            (void)memmove(s + w + 11u, s + t.last, t.last_len);
            w += 11u + t.last_len;
        } else if (t.subs > 2u) {
            /* Any other long SID: "S-1-<authority>-<first>-*". Each part is copied left
             * (its source is at or after r + 4, its destination before that), in order, so
             * nothing is overwritten before it has been copied. */
            (void)memmove(s + w, "S-1-", 4u);
            (void)memmove(s + w + 4u, s + t.auth, t.auth_len);
            s[w + 4u + t.auth_len] = '-';
            (void)memmove(s + w + 5u + t.auth_len, s + t.first, t.first_len);
            w += 5u + t.auth_len + t.first_len;
            s[w++] = '-';
            s[w++] = '*';
        } else {
            /* one or two sub-authorities, not on the list: too short to name a machine,
             * a domain or a person; kept (COLLECTOR_NOTES section 5) */
            (void)memmove(s + w, s + r, t.len);
            w += t.len;
        }
        r += t.len;
    }
    return w;
}

wp_status ev_grouper_set_message(ev_grouper *g, size_t group_index, const char *utf8, size_t len)
{
    ev_group *e;
    char *copy;
    if (group_index >= g->group_count) {
        return WP_ERR_INVALID;
    }
    e = &g->groups[group_index];
    e->message_attempted = true;
    e->message = arena_alloc(g->arena, EV_MESSAGE_MAX_BYTES);
    copy = arena_alloc(g->arena, len + 1u); /* the caller's text is const: mask a copy */
    if (e->message == NULL || copy == NULL) {
        return WP_ERR_NOMEM;
    }
    (void)memcpy(copy, utf8, len);
    len = ev_mask_message(copy, len, g->names, NULL);
    e->message_truncated = ev_message_clean(e->message, EV_MESSAGE_MAX_BYTES, copy, len, EV_MESSAGE_MAX_CHARS);
    return WP_OK;
}

static int cmp_group(const void *pa, const void *pb)
{
    const ev_group *a = pa;
    const ev_group *b = pb;
    if (a->severity != b->severity) {
        return a->severity < b->severity ? -1 : 1; /* critical (1) first */
    }
    if (a->count != b->count) {
        return a->count > b->count ? -1 : 1;
    }
    if (a->last_filetime != b->last_filetime) {
        return a->last_filetime > b->last_filetime ? -1 : 1;
    }
    return 0;
}

void ev_grouper_sort(ev_grouper *g)
{
    /* Sorting moves groups, so the hash table no longer points at them: clear it. After
     * sorting, the grouper is read-only. */
    if (g->group_count > 1) {
        qsort(g->groups, g->group_count, sizeof g->groups[0], cmp_group);
    }
    memset(g->slots, 0, g->slot_count * sizeof g->slots[0]);
}
