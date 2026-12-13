/*
 * dump_masks.c - `--dump masks`: the oracle for the account and address masks (Phase 12 item 3,
 * build\p12-batch5.md; the engineering team's condition of 2026-12-05: "how many messages in my 30
 * days change, by rule"). Every event of the period is formatted and masked as the tool masks it
 * (ev_mask_message); the dump counts, and prints no message text.
 *
 * Phase 12a item 1 (build\p12a-batch2.md): rule A5, this PC's name, in dump_masks_pc.c.
 *
 * Arguments (docs/TOOLS.md "Developer mode"):
 *   days        30      1-30
 *   severity    info    critical | error | warning | info (this level and worse)
 *   max_events  1000000 1-1000000 events read per log
 *   list        0       1: also list the distinct dotted values that cannot be IPv4 addresses
 *                       (versions: a part over 255, a leading zero, three parts, five or more), for
 *                       the must-not-match fixture. Valid four-part values are never listed, only
 *                       counted: one of them could be a real address.
 *
 * What it reports:
 *   - messages changed, messages masked, and by each rule: messages and replacements, and the
 *     event groups (provider and id) where each rule fired most;
 *   - direction marks (Phase 12 item 4) dropped and kept (between two letters or digits);
 *   - growth: the masks never lengthen text, so it must be 0 (the answer's worst case holds);
 *   - an independent check of B1: dotted values that cannot be addresses, counted and hashed
 *     before and after masking; a message where they differ is reported by group (expected 0).
 *     Valid four-part values left unmasked are counted by the word before them.
 *
 * Read-only, like every dump: it reads the event log and prints JSON.
 */
#include "cli/dump.h"

#include <stdio.h>
#include <string.h>

#include "cli/dump_masks_pc.h" /* Phase 12a item 1: rule A5 */
#include "core/eventlog.h"

const char *const masks_keys[] = {"days", "severity", "max_events", "list"};
const size_t masks_key_count = sizeof masks_keys / sizeof masks_keys[0];

#define RULES 8u
#define TOP 48u                  /* event groups kept per rule */
#define VALUES 4096u             /* distinct dotted values kept for the list */
#define VALUE_MAX 48u

static const char *const rule_names[RULES] = {"pc_account", "label_account", "profile", "email", "mac", "ipv6", "ipv4", "pc_name"};
static const char *const class_names[5] = {"part_over_255", "leading_zero", "three_parts", "five_or_more_parts", "empty_part"};
static const char *const words[] = {"version", "ver", "v", "from", "to", "build", "file", "product", "module", "fault", "driver", "os"};
#define WORDS (sizeof words / sizeof words[0])

typedef struct group_count {
    uint32_t log, event_id;
    char provider[64];
    uint64_t count;
} group_count;

typedef struct dotted_tally {
    uint64_t runs[5];            /* by class_names */
    uint64_t quads;              /* valid four-part values */
    uint64_t hash;               /* sum of the FNV-1a hashes of the non-address runs */
} dotted_tally;

/* Large (a group table per rule): kept in the dump's arena, not on the stack. */
typedef struct masks_state {
    arena scratch;               /* one message's masked copy, emptied before the next */
    bool list, names_known;
    uint64_t events, formatted, unformatted, failed, changed, grew, longest_before, longest_after;
    uint64_t masked;                         /* messages where a mask rule fired */
    uint64_t marks_dropped, marks_kept;      /* Phase 12 item 4: direction marks */
    uint64_t marks_dropped_msgs, marks_kept_msgs;
    uint64_t rule_messages[RULES], rule_replacements[RULES];
    group_count top[RULES][TOP];
    size_t top_count[RULES];
    dotted_tally before, after;
    uint64_t mismatched;
    group_count mismatch[TOP];
    size_t mismatch_count;
    group_count unformatted_groups[TOP]; /* where messages could not be formatted */
    size_t unformatted_group_count;
    uint64_t quad_kept_loopback, quad_kept_zero, quad_by_word[WORDS + 1u];
    char (*values)[VALUE_MAX];
    uint64_t *value_counts;
    size_t value_count;
    bool values_full;
    masks_pc pc;                 /* Phase 12a item 1: A5 by place and form, left after, lookalikes */
} masks_state;

static uint64_t fnv(const char *p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ (uint8_t)p[i]) * 1099511628211ull;
    return h;
}

static void count_group(group_count *t, size_t *n, const ev_record *r)
{
    size_t i;
    for (i = 0; i < *n; i++) {
        if (t[i].log == (uint32_t)r->log && t[i].event_id == r->event_id && strcmp(t[i].provider, r->provider) == 0) {
            t[i].count++;
            return;
        }
    }
    if (*n >= TOP) return;
    t[*n].log = (uint32_t)r->log;
    t[*n].event_id = r->event_id;
    (void)snprintf(t[*n].provider, sizeof t[*n].provider, "%s", r->provider);
    t[*n].count = 1;
    (*n)++;
}

static void keep_value(masks_state *m, const char *p, size_t n)
{
    size_t i;
    if (!m->list || n >= VALUE_MAX) return;
    for (i = 0; i < m->value_count; i++) {
        if (strlen(m->values[i]) == n && memcmp(m->values[i], p, n) == 0) {
            m->value_counts[i]++;
            return;
        }
    }
    if (m->value_count >= VALUES) {
        m->values_full = true;
        return;
    }
    memcpy(m->values[m->value_count], p, n);
    m->values[m->value_count][n] = '\0';
    m->value_counts[m->value_count++] = 1;
}

/* The word before s[at], lower-cased, if it is one of `words`; WORDS otherwise. */
static size_t word_before(const char *s, size_t at)
{
    size_t k = at, e, i;
    while (k > 0 && (s[k - 1] == ' ' || s[k - 1] == ':' || s[k - 1] == '=' || s[k - 1] == '\t')) k--;
    e = k;
    while (k > 0 && ((s[k - 1] >= 'a' && s[k - 1] <= 'z') || (s[k - 1] >= 'A' && s[k - 1] <= 'Z'))) k--;
    for (i = 0; i < WORDS; i++) {
        size_t j, n = strlen(words[i]);
        bool same = e - k == n;
        for (j = 0; same && j < n; j++) same = (char)(s[k + j] | 0x20) == words[i][j];
        if (same) return i;
    }
    return WORDS;
}

/* Every maximal run of digits and dots with at least two dots. `masked`: this is the text after
 * masking (its valid four-part runs are the ones B1 left, counted by the word before them). */
static void scan_dotted(masks_state *m, const char *s, size_t n, dotted_tally *t, bool masked)
{
    size_t i = 0;
    while (i < n) {
        size_t st = i, e, dots = 0, parts = 0, j, ps;
        int cls = -1;
        if (!(s[i] >= '0' && s[i] <= '9') || (i > 0 && ((s[i - 1] >= '0' && s[i - 1] <= '9') || s[i - 1] == '.'))) {
            i++;
            continue;
        }
        while (i < n && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.')) i++;
        e = i;
        while (e > st && s[e - 1] == '.') e--;
        for (j = st; j < e; j++) dots += s[j] == '.';
        if (dots < 2u) continue;
        for (ps = st, j = st; j <= e; j++) {
            if (j == e || s[j] == '.') {
                size_t len = j - ps, v = 0, k;
                parts++;
                for (k = ps; k < j && v <= 255u; k++) v = v * 10u + (size_t)(s[k] - '0');
                if (len == 0u) cls = 4;
                else if (cls < 0 && (len > 3u || v > 255u)) cls = 0;
                else if (cls < 0 && len > 1u && s[ps] == '0') cls = 1;
                ps = j + 1u;
            }
        }
        if (cls < 0 && parts == 3u) cls = 2;
        if (cls < 0 && parts >= 5u) cls = 3;
        if (cls >= 0) {
            t->runs[cls]++;
            t->hash += fnv(s + st, e - st);
            if (masked) keep_value(m, s + st, e - st);
        } else {
            t->quads++;
            if (masked) {
                bool zero = e - st == 7u && memcmp(s + st, "0.0.0.0", 7) == 0;
                if (e - st >= 4u && memcmp(s + st, "127.", 4) == 0) m->quad_kept_loopback++;
                else if (zero) m->quad_kept_zero++;
                else m->quad_by_word[word_before(s, st)]++;
            }
        }
    }
}

static void on_message(void *ctx, const ev_record *r, const ev_names *names, const char *utf8, size_t len)
{
    masks_state *m = ctx;
    ev_mask_stats st;
    dotted_tally b, a;
    uint32_t per_rule[RULES];
    char *copy;
    size_t n, k;

    m->events++;
    if (utf8 == NULL) {
        m->unformatted++;
        count_group(m->unformatted_groups, &m->unformatted_group_count, r);
        return;
    }
    m->formatted++;
    arena_free(&m->scratch); /* the previous message's copy */
    copy = arena_alloc(&m->scratch, len + 1u);
    if (copy == NULL) {
        m->failed++;
        return;
    }
    memcpy(copy, utf8, len);
    memset(&st, 0, sizeof st);
    n = ev_mask_message(copy, len, names, &st);
    m->names_known = names != NULL && names->name[0][0] != '\0';
    per_rule[0] = st.pc_account;
    per_rule[1] = st.label_account;
    per_rule[2] = st.profile;
    per_rule[3] = st.email;
    per_rule[4] = st.mac;
    per_rule[5] = st.ipv6;
    per_rule[6] = st.ipv4;
    for (per_rule[7] = 0, k = 0; k < EV_PC_PLACES; k++) per_rule[7] += st.pc_name[k];
    if (!m->pc.ready && m->names_known) masks_pc_init(&m->pc, names);
    masks_pc_add(&m->pc, &st, utf8, len, copy, n);
    if (n > len) m->grew++;
    if (len > m->longest_before) m->longest_before = len;
    if (n > m->longest_after) m->longest_after = n;
    if (n != len || memcmp(copy, utf8, n) != 0) m->changed++;
    m->marks_dropped += st.marks_dropped;
    m->marks_kept += st.marks_kept;
    if (st.marks_dropped > 0u) m->marks_dropped_msgs++;
    if (st.marks_kept > 0u) m->marks_kept_msgs++;
    for (k = 0; k < RULES; k++) {
        if (per_rule[k] > 0u) {
            m->masked++;
            break;
        }
    }
    for (k = 0; k < RULES; k++) {
        if (per_rule[k] > 0u) {
            m->rule_messages[k]++;
            m->rule_replacements[k] += per_rule[k];
            count_group(m->top[k], &m->top_count[k], r);
        }
    }
    memset(&b, 0, sizeof b);
    memset(&a, 0, sizeof a);
    scan_dotted(m, utf8, len, &b, false);
    scan_dotted(m, copy, n, &a, true);
    for (k = 0; k < 5u; k++) {
        m->before.runs[k] += b.runs[k];
        m->after.runs[k] += a.runs[k];
    }
    m->before.quads += b.quads;
    m->after.quads += a.quads;
    if (b.hash != a.hash || memcmp(b.runs, a.runs, sizeof b.runs) != 0) {
        m->mismatched++;
        count_group(m->mismatch, &m->mismatch_count, r);
    }
}

/* ---- output ---------------------------------------------------------------------------------- */

static yyjson_mut_val *groups_json(yyjson_mut_doc *doc, group_count *t, size_t n, size_t max)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i, j, shown = 0;
    if (arr == NULL) return NULL;
    for (i = 0; i < n; i++) { /* largest first: a selection sort of at most TOP entries */
        size_t best = i;
        for (j = i + 1u; j < n; j++) {
            if (t[j].count > t[best].count) best = j;
        }
        if (best != i) {
            group_count tmp = t[i];
            t[i] = t[best];
            t[best] = tmp;
        }
    }
    for (i = 0; i < n && shown < max; i++, shown++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "log", ev_log_names[t[i].log]) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "provider", t[i].provider) ||
            !yyjson_mut_obj_add_uint(doc, o, "event_id", t[i].event_id) ||
            !yyjson_mut_obj_add_uint(doc, o, "messages", t[i].count) || !yyjson_mut_arr_append(arr, o)) {
            return NULL;
        }
    }
    return arr;
}

static yyjson_mut_val *tally_json(yyjson_mut_doc *doc, const dotted_tally *t)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    size_t k;
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "valid_four_part", t->quads)) return NULL;
    for (k = 0; k < 5u; k++) {
        if (!yyjson_mut_obj_add_uint(doc, o, class_names[k], t->runs[k])) return NULL;
    }
    return o;
}

static bool add_output(dump_ctx *ctx, masks_state *m, uint32_t days)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *rules = yyjson_mut_obj(doc), *quads = yyjson_mut_obj(doc), *values = yyjson_mut_arr(doc);
    size_t k;
    if (rules == NULL || quads == NULL || values == NULL) return false;
    for (k = 0; k < RULES; k++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "messages", m->rule_messages[k]) ||
            !yyjson_mut_obj_add_uint(doc, o, "replacements", m->rule_replacements[k]) ||
            !yyjson_mut_obj_add_val(doc, o, "top_groups", groups_json(doc, m->top[k], m->top_count[k], 8u)) ||
            !yyjson_mut_obj_add_val(doc, rules, rule_names[k], o)) {
            return false;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, quads, "kept_loopback", m->quad_kept_loopback) ||
        !yyjson_mut_obj_add_uint(doc, quads, "kept_zero", m->quad_kept_zero)) {
        return false;
    }
    for (k = 0; k <= WORDS; k++) {
        char key[32];
        (void)snprintf(key, sizeof key, "after_%s", k < WORDS ? words[k] : "other_word_or_none");
        /* The key is a local buffer: copied into the document (strcpy), not pointed to. */
        if (!yyjson_mut_obj_add(quads, yyjson_mut_strcpy(doc, key), yyjson_mut_uint(doc, m->quad_by_word[k]))) {
            return false;
        }
    }
    for (k = 0; k < m->value_count; k++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "value", m->values[k]) ||
            !yyjson_mut_obj_add_uint(doc, o, "count", m->value_counts[k]) || !yyjson_mut_arr_append(values, o)) {
            return false;
        }
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "days", days) &&
           yyjson_mut_obj_add_bool(doc, ctx->root, "pc_names_known", m->names_known) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "events", m->events) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_formatted", m->formatted) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_unformatted", m->unformatted) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "unformatted_groups",
                                  groups_json(doc, m->unformatted_groups, m->unformatted_group_count, 16u)) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_not_checked", m->failed) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_changed", m->changed) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_masked", m->masked) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "by_rule", rules) && masks_pc_json(doc, ctx->root, &m->pc) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "direction_marks_dropped", m->marks_dropped) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "direction_marks_dropped_messages", m->marks_dropped_msgs) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "direction_marks_kept", m->marks_kept) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "direction_marks_kept_messages", m->marks_kept_msgs) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_longer_after_masking", m->grew) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "longest_message_bytes_before", m->longest_before) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "longest_message_bytes_after", m->longest_after) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "dotted_before", tally_json(doc, &m->before)) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "dotted_after", tally_json(doc, &m->after)) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "messages_versions_changed", m->mismatched) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "versions_changed_groups",
                                  groups_json(doc, m->mismatch, m->mismatch_count, TOP)) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "four_part_left_unmasked", quads) &&
           yyjson_mut_obj_add_bool(doc, ctx->root, "values_list_full", m->values_full) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "non_address_values", values);
}

wp_status dump_masks(dump_ctx *ctx)
{
    static const char *const severities[4] = {"critical", "error", "warning", "info"};
    masks_state *m;
    ev_query q;
    ev_grouper g;
    ev_log_result res[EV_LOG_COUNT];
    uint64_t query_ft = 0;
    uint32_t days = 30, max_events = 1000000, list = 0;
    size_t sev = 3, i;
    wp_status st;

    if ((st = dump_arg_uint(ctx, "days", 30, 1, 30, &days)) != WP_OK ||
        (st = dump_arg_choice(ctx, "severity", severities, 4, 3, &sev)) != WP_OK ||
        (st = dump_arg_uint(ctx, "max_events", 1000000, 1, 1000000, &max_events)) != WP_OK ||
        (st = dump_arg_uint(ctx, "list", 0, 0, 1, &list)) != WP_OK) {
        return st;
    }
    m = arena_alloc(ctx->arena, sizeof *m); /* large (the group tables): not on the stack */
    if (m == NULL) return WP_ERR_NOMEM;
    m->list = list != 0u;
    arena_init(&m->scratch, 64u * 1024u * 1024u);
    if (m->list) {
        m->values = arena_alloc(ctx->arena, VALUES * sizeof m->values[0]);
        m->value_counts = arena_alloc(ctx->arena, VALUES * sizeof m->value_counts[0]);
        if (m->values == NULL || m->value_counts == NULL) return WP_ERR_NOMEM;
    }
    memset(&q, 0, sizeof q);
    for (i = 0; i < EV_LOG_COUNT; i++) q.logs[i] = true;
    q.minutes_back = days * 1440u;
    q.severity = (ev_severity)(sev + 1u);
    q.max_events_per_log = max_events;
    q.each = on_message;
    q.each_ctx = m;
    if ((st = ev_grouper_init(&g, ctx->arena, NULL, 0)) == WP_OK) st = ev_read(&q, &g, res, &query_ft);
    arena_free(&m->scratch);
    if (st != WP_OK) return st;
    for (i = 0; i < EV_LOG_COUNT; i++) {
        if (!res[i].ok || res[i].hit_limit) {
            char field[48];
            (void)snprintf(field, sizeof field, "logs.%s", ev_log_names[i]);
            if (!dump_degraded(ctx, field, res[i].ok ? "hit max_events" : "could not be read")) return WP_ERR_NOMEM;
        }
    }
    return add_output(ctx, m, days) ? WP_OK : WP_ERR_NOMEM;
}
