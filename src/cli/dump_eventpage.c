/*
 * dump_eventpage.c - `--dump eventpage`: one event group read page by page, identical messages
 * folded, the way recent_events' messages_of will read it (Phase 12 item 1, measurement M2;
 * build\p12-batch1.md). Every page is a fresh read of the log, as a client's next call would be,
 * and the cursor between pages goes through its text form and back (ev_cursor_format, then
 * ev_cursor_parse), as it will through a client.
 *
 * Arguments (key=value or one JSON object):
 *   log           System | Application | Setup     required
 *   provider      exact provider name               required
 *   event_id      0-65535                           required
 *   minutes_back  43200     1-43200
 *   severity      info      critical | error | warning | info
 *   fold          1         0 | 1
 *   max_messages  50        1-50 rows a page
 *   max_format    0         0-1000000 events formatted a page (0: no cap; the cap is what M2 sets)
 *   max_events    20000     1-1000000 events read a page (the tool: 20 000)
 *   pages         1         1-500 pages to walk
 *   cursor        none      start from this cursor
 *   messages      0         1: also print the first page's rows (text written by other software)
 *
 * Read-only, like every dump: it reads the event log and prints JSON.
 */
#include "cli/dump.h"

#include <stdio.h>
#include <string.h>

#include "core/eventlog_page.h"
#include "core/platform.h"
#include "core/timefmt.h"

const char *const eventpage_keys[] = {"log", "provider", "event_id", "minutes_back", "severity", "fold",
                                      "max_messages", "max_format", "max_events", "pages", "cursor", "messages"};
const size_t eventpage_key_count = sizeof eventpage_keys / sizeof eventpage_keys[0];

typedef struct eventpage_args {
    size_t log;
    const char *provider;
    uint32_t event_id, minutes_back, fold, max_messages, max_format, max_events, pages, messages;
    ev_severity severity;
    const char *cursor;
} eventpage_args;

/* A text argument; *out stays NULL when it is absent and not required. */
static wp_status arg_text(dump_ctx *ctx, const char *name, bool required, const char **out)
{
    yyjson_val *v = json_get(ctx->args, name);
    *out = NULL;
    if (v == NULL && !required) return WP_OK;
    if (v == NULL || !yyjson_is_str(v) || memchr(yyjson_get_str(v), '\0', yyjson_get_len(v)) != NULL) {
        (void)snprintf(ctx->error, sizeof ctx->error, "argument %s is required, as text", name);
        return WP_ERR_INVALID;
    }
    *out = yyjson_get_str(v);
    return WP_OK;
}

static wp_status read_args(dump_ctx *ctx, eventpage_args *a)
{
    static const char *const logs[] = {"System", "Application", "Setup"};
    static const char *const severities[] = {"critical", "error", "warning", "info"};
    size_t sev = 3;
    wp_status st;
    memset(a, 0, sizeof *a);
    if ((st = dump_arg_choice(ctx, "log", logs, 3, 0, &a->log)) != WP_OK ||
        (st = arg_text(ctx, "provider", true, &a->provider)) != WP_OK ||
        (st = dump_arg_uint(ctx, "event_id", 0, 0, 65535, &a->event_id)) != WP_OK ||
        (st = dump_arg_uint(ctx, "minutes_back", 43200, 1, 43200, &a->minutes_back)) != WP_OK ||
        (st = dump_arg_choice(ctx, "severity", severities, 4, 3, &sev)) != WP_OK ||
        (st = dump_arg_uint(ctx, "fold", 1, 0, 1, &a->fold)) != WP_OK ||
        (st = dump_arg_uint(ctx, "max_messages", EV_PAGE_MAX_ROWS, 1, EV_PAGE_MAX_ROWS, &a->max_messages)) != WP_OK ||
        (st = dump_arg_uint(ctx, "max_format", 0, 0, 1000000, &a->max_format)) != WP_OK ||
        (st = dump_arg_uint(ctx, "max_events", 20000, 1, 1000000, &a->max_events)) != WP_OK ||
        (st = dump_arg_uint(ctx, "pages", 1, 1, 500, &a->pages)) != WP_OK ||
        (st = dump_arg_uint(ctx, "messages", 0, 0, 1, &a->messages)) != WP_OK ||
        (st = arg_text(ctx, "cursor", false, &a->cursor)) != WP_OK) {
        return st;
    }
    if (json_get(ctx->args, "log") == NULL || json_get(ctx->args, "event_id") == NULL) {
        (void)snprintf(ctx->error, sizeof ctx->error, "arguments log, provider and event_id are required");
        return WP_ERR_INVALID;
    }
    if (!ev_provider_name_ok(a->provider, strlen(a->provider))) {
        (void)snprintf(ctx->error, sizeof ctx->error, "argument provider may use only letters, digits, space . _ - /");
        return WP_ERR_INVALID;
    }
    a->severity = (ev_severity)(sev + 1u);
    return WP_OK;
}

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[32];
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

static yyjson_mut_val *rows_json(yyjson_mut_doc *doc, const ev_page *p)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    for (i = 0; arr != NULL && i < p->shown; i++) {
        const ev_page_row *r = &p->rows[i];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !add_time(doc, o, "time_utc", r->time_filetime) ||
            !yyjson_mut_obj_add_uint(doc, o, "count", r->count) ||
            (r->count > 1u && !add_time(doc, o, "first_utc", r->first_filetime)) ||
            !yyjson_mut_obj_add_str(doc, o, "level", ev_severity_names[r->severity]) ||
            !(r->text != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "message", r->text)
                              : yyjson_mut_obj_add_null(doc, o, "message")) ||
            !yyjson_mut_obj_add_bool(doc, o, "message_truncated", r->truncated) || !yyjson_mut_arr_append(arr, o)) {
            return NULL;
        }
    }
    return arr;
}

/* Read one page: a fresh query, from `cur` when it is not NULL. */
static wp_status read_page(dump_ctx *ctx, const eventpage_args *a, const ev_cursor *cur, ev_page *p,
                           ev_log_result res[EV_LOG_COUNT], double *read_ms)
{
    const char *providers[1];
    ev_query q;
    ev_grouper g;
    uint64_t query_ft = 0, t0;
    wp_status st;

    providers[0] = a->provider;
    memset(&q, 0, sizeof q);
    q.logs[a->log] = true;
    q.minutes_back = a->minutes_back;
    q.severity = a->severity;
    q.max_events_per_log = a->max_events;
    q.event_ids[0] = a->event_id;
    q.event_id_count = 1;
    q.page = p;
    ev_page_init(p, ctx->arena, a->fold != 0u, a->max_messages, a->max_format);
    if (cur != NULL) ev_page_continue(p, cur->record, cur->seen, cur->time_s);
    t0 = platform_steady_us();
    if ((st = ev_grouper_init(&g, ctx->arena, (const char *const *)providers, 1)) != WP_OK) return st;
    st = ev_read(&q, &g, res, &query_ft);
    ev_page_close(p); /* the rows stay in ctx->arena */
    if (st != WP_OK) return st;
    *read_ms = (double)(platform_steady_us() - t0) / 1000.0;
    return WP_OK;
}

wp_status dump_eventpage(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    eventpage_args a;
    ev_cursor cur, *curp = NULL;
    ev_log_result res[EV_LOG_COUNT];
    ev_page *p = arena_alloc(ctx->arena, sizeof *p); /* about 3 KiB: kept off the stack */
    yyjson_mut_val *pages = yyjson_mut_arr(doc), *first_rows = NULL;
    uint64_t first_total = 0, covered_sum = 0, prev_oldest = 0, joins_bad = 0;
    double max_read_ms = 0, max_format_ms = 0, sum_read_ms = 0;
    uint32_t n;
    bool ended = false;
    wp_status st;

    if (p == NULL || pages == NULL) return WP_ERR_NOMEM;
    memset(&cur, 0, sizeof cur);
    if ((st = read_args(ctx, &a)) != WP_OK) return st;
    if (a.log >= EV_LOG_COUNT) return WP_ERR_INVALID; /* read_args allows only three: said for /analyze */
    if (a.cursor != NULL) {
        if (!ev_cursor_parse(a.cursor, strlen(a.cursor), &cur) || cur.log != (ev_log)a.log ||
            cur.event_id != a.event_id || cur.provider_hash != ev_provider_hash(a.provider)) {
            (void)snprintf(ctx->error, sizeof ctx->error, "argument cursor is malformed or names another group");
            return WP_ERR_INVALID;
        }
        curp = &cur;
    }
    for (n = 0; n < a.pages && !ended; n++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        char next[EV_CURSOR_MAX] = "";
        double read_ms = 0, format_ms;
        if (o == NULL) return WP_ERR_NOMEM;
        if ((st = read_page(ctx, &a, curp, p, res, &read_ms)) != WP_OK) return st;
        format_ms = (double)p->format_us / 1000.0;
        if (n == 0) {
            first_total = p->seen_before + p->total;
            if (a.messages != 0u && (first_rows = rows_json(doc, p)) == NULL) return WP_ERR_NOMEM;
        }
        if (prev_oldest != 0u && p->first_record >= prev_oldest) joins_bad++;
        covered_sum += p->covered;
        sum_read_ms += read_ms;
        if (read_ms > max_read_ms) max_read_ms = read_ms;
        if (format_ms > max_format_ms) max_format_ms = format_ms;
        if (ev_page_has_next(p)) {
            cur.log = (ev_log)a.log;
            cur.event_id = a.event_id;
            cur.provider_hash = ev_provider_hash(a.provider);
            cur.record = p->oldest_record;
            cur.seen = p->seen_before + p->covered;
            cur.time_s = p->oldest_time / 10000000u;
            if (!ev_cursor_format(next, sizeof next, &cur) || !ev_cursor_parse(next, strlen(next), &cur)) {
                return WP_ERR_INVALID; /* the round trip must hold */
            }
            curp = &cur;
        } else {
            ended = true;
        }
        prev_oldest = p->oldest_record;
        if (!yyjson_mut_obj_add_uint(doc, o, "page", n + 1u) ||
            !yyjson_mut_obj_add_real(doc, o, "read_ms", dump_round(read_ms, 2)) ||
            !yyjson_mut_obj_add_real(doc, o, "format_ms", dump_round(format_ms, 2)) ||
            !yyjson_mut_obj_add_uint(doc, o, "messages_total", p->seen_before + p->total) ||
            !yyjson_mut_obj_add_uint(doc, o, "rows", p->shown) ||
            !yyjson_mut_obj_add_uint(doc, o, "covered", p->covered) ||
            !yyjson_mut_obj_add_uint(doc, o, "formatted", p->formatted) ||
            !yyjson_mut_obj_add_uint(doc, o, "used_chars", p->used_chars) ||
            !yyjson_mut_obj_add_uint(doc, o, "first_record", p->first_record) ||
            !yyjson_mut_obj_add_uint(doc, o, "oldest_record", p->oldest_record) ||
            !yyjson_mut_obj_add_uint(doc, o, "order_breaks", p->order_breaks) ||
            !yyjson_mut_obj_add_uint(doc, o, "time_rises", p->time_rises) ||
            !yyjson_mut_obj_add_real(doc, o, "max_time_rise_s", dump_round((double)p->max_time_rise_100ns / 1e7, 3)) ||
            !yyjson_mut_obj_add_bool(doc, o, "stale", p->stale) ||
            !yyjson_mut_obj_add_bool(doc, o, "hit_limit", res[a.log].hit_limit) ||
            !yyjson_mut_obj_add_bool(doc, o, "log_ok", res[a.log].ok) ||
            !(next[0] != '\0' ? yyjson_mut_obj_add_strcpy(doc, o, "next_cursor", next)
                              : yyjson_mut_obj_add_null(doc, o, "next_cursor")) ||
            !yyjson_mut_arr_append(pages, o)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_str(doc, ctx->root, "log", ev_log_names[a.log]) ||
        !yyjson_mut_obj_add_strcpy(doc, ctx->root, "provider", a.provider) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "event_id", a.event_id) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "minutes_back", a.minutes_back) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "fold", a.fold != 0u) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "max_format", a.max_format) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "pages_read", n) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "reached_end", ended) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "first_page_total", first_total) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "covered_sum", covered_sum) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "joins_bad", joins_bad) ||
        !yyjson_mut_obj_add_real(doc, ctx->root, "max_read_ms", dump_round(max_read_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, ctx->root, "sum_read_ms", dump_round(sum_read_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, ctx->root, "max_format_ms", dump_round(max_format_ms, 2)) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "pages", pages) ||
        !(first_rows != NULL ? yyjson_mut_obj_add_val(doc, ctx->root, "first_page_rows", first_rows)
                             : yyjson_mut_obj_add_null(doc, ctx->root, "first_page_rows"))) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
