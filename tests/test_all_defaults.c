/*
 * test_all_defaults.c - a client that sends every input's default with every call (0.14.1).
 *
 * On the test laptop on 2026-12-14 Claude desktop's window showed a recent_events call with three
 * inputs, and the program's log line for it had seven: the three, and logs, top_n, max_messages
 * and fold, in the order of the input schema, the visible ones at the schema's defaults. 0.14.0
 * refused messages_of beside logs, so the call failed three times of three.
 *
 * 1. Every tool, from its own input schema as the build embeds it: the call with every default
 *    filled in ends exactly as the call without them (answered or not, and with the same words),
 *    and is never refused for an input. A required input without a default gets an invented value.
 * 2. recent_events with messages_of: the laptop's exact shape for a System and a Setup group; logs
 *    in either order; logs holding the group's log; and what stays refused, each as its own case.
 * 3. The schema's default for logs is the set the code takes when logs is not given
 *    (re_default_logs): the one place the code has it.
 *
 * C note: `all_tools` is an array of pointers to tool definitions (src/tools/all_tools.c), so
 * this test meets a new tool without being edited: it walks the array.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/arena.h"
#include "core/text.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/recent_events_parts.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_recent_events;

/* One call: its memory, its context and its result. */
typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const tool_def *tool, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.era = "modern";
    x->call.protocol_version = "2025-06-18";
    x->call.ctx = &x->ctx;
    x->st = tool->handler(&x->call);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

/* ---- arguments built from a tool's input schema ------------------------------------------ */

/* The arguments for `tool` as JSON text in `out`: every required input that has no default with
 * an invented value, and, when `with_defaults`, every input that has a default with that default,
 * in the schema's order. Returns how many defaults were written. */
static size_t build_args(const tool_def *tool, bool with_defaults, char *out, size_t cap)
{
    yyjson_doc *schema = yyjson_read(tool->input_schema_json, strlen(tool->input_schema_json), 0);
    yyjson_mut_doc *md = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *args = yyjson_mut_obj(md);
    yyjson_val *root = yyjson_doc_get_root(schema);
    yyjson_val *props = yyjson_obj_get(root, "properties");
    yyjson_val *required = yyjson_obj_get(root, "required");
    yyjson_val *key, *prop, *name;
    size_t i, max, j, jmax, defaults = 0, len = 0;
    char *text;
    CHECK(schema != NULL && md != NULL && args != NULL);
    yyjson_obj_foreach(props, i, max, key, prop) {
        yyjson_val *def = yyjson_obj_get(prop, "default");
        bool is_required = false;
        yyjson_arr_foreach(required, j, jmax, name) {
            if (yyjson_equals_str(name, yyjson_get_str(key))) is_required = true;
        }
        if (def != NULL && with_defaults) {
            (void)yyjson_mut_obj_add(args, yyjson_val_mut_copy(md, key), yyjson_val_mut_copy(md, def));
            defaults++;
        } else if (def == NULL && is_required) {
            const char *type = yyjson_get_str(yyjson_obj_get(prop, "type"));
            if (type != NULL && strcmp(type, "integer") == 0) {
                (void)yyjson_mut_obj_add(args, yyjson_val_mut_copy(md, key), yyjson_mut_uint(md, 100));
            } else {
                (void)yyjson_mut_obj_add(args, yyjson_val_mut_copy(md, key), yyjson_mut_str(md, "example.exe"));
            }
        }
    }
    text = yyjson_mut_val_write(args, 0, &len);
    CHECK(text != NULL && len < cap);
    if (text != NULL && len < cap) memcpy(out, text, len + 1u);
    free(text);
    yyjson_mut_doc_free(md);
    yyjson_doc_free(schema);
    return defaults;
}

/* ---- 1. every tool ------------------------------------------------------------------------ */

static void test_every_tool(void)
{
    size_t t, total = 0;
    for (t = 0; t < all_tools_count; t++) {
        const tool_def *tool = all_tools[t];
        static char plain[2048], full[2048];
        static char plain_error[512];
        bool plain_is_error;
        size_t n;
        run x;

        (void)build_args(tool, false, plain, sizeof plain);
        n = build_args(tool, true, full, sizeof full);
        total += n;

        fake_reset();
        call_tool(&x, tool, plain);
        CHECK(x.st == WP_OK);
        plain_is_error = x.call.is_error;
        (void)snprintf(plain_error, sizeof plain_error, "%s", x.call.error_text);
        done(&x);

        fake_reset();
        call_tool(&x, tool, full);
        if (x.st != WP_OK || x.call.is_error != plain_is_error || strcmp(x.call.error_text, plain_error) != 0 ||
            strstr(x.call.error_text, "invalid input") != NULL || strstr(x.call.error_text, "unknown input") != NULL) {
            (void)fprintf(stderr, "%s: with every default %s ended differently, or was refused for an input:\n"
                                  "  without: %s\n  with:    %s\n",
                          tool->name, full, plain_is_error ? plain_error : "(answered)",
                          x.call.is_error ? x.call.error_text : "(answered)");
            CHECK(0);
        }
        CHECK(yyjson_mut_arr_size(yyjson_mut_obj_get(x.call.structured, "clamped")) == 0); /* a default is in range */
        done(&x);
    }
    (void)fprintf(stderr, "all_defaults: %u tools, %u inputs with a default\n", (unsigned)all_tools_count, (unsigned)total);
    CHECK(total > 0);
}

/* ---- 2. recent_events with messages_of ---------------------------------------------------- */

#define FT_MIN 600000000ull /* one minute in FILETIME units (100 ns) */
#define T0 134402226000000000ull

static ev_record events[4];
static const char *messages[4];

/* Two groups, one in System and one in Setup, both informational, as the laptop's two were. */
static void load_events(void)
{
    static const struct { ev_log log; const char *provider; uint32_t id; } spec[4] = {
        {EV_LOG_SYSTEM, "Service Control Manager", 7045},
        {EV_LOG_SETUP, "Microsoft-Windows-Servicing", 2},
        {EV_LOG_SYSTEM, "Service Control Manager", 7045},
        {EV_LOG_APPLICATION, "MsiInstaller", 11707},
    };
    size_t i;
    memset(events, 0, sizeof events);
    for (i = 0; i < 4; i++) {
        events[i].log = spec[i].log;
        (void)text_clean(events[i].provider, sizeof events[i].provider, spec[i].provider, strlen(spec[i].provider), 127, 0);
        events[i].event_id = spec[i].id;
        events[i].level_raw = 4; /* information */
        events[i].time_filetime = T0 - (uint64_t)i * FT_MIN;
        messages[i] = "A service was installed in the system.";
    }
    fake.events = events;
    fake.messages = messages;
    fake.event_count = 4;
}

#define M_SYSTEM "\"messages_of\":{\"log\":\"System\",\"provider\":\"Service Control Manager\",\"event_id\":7045}"
#define M_SETUP "\"messages_of\":{\"log\":\"Setup\",\"provider\":\"Microsoft-Windows-Servicing\",\"event_id\":2}"

/* `args` is answered with `total` messages of the one log `own`, and no other log was read. */
static void answered(const char *args, ev_log own, unsigned total)
{
    run x;
    yyjson_mut_val *data;
    size_t k;
    fake_reset();
    load_events();
    call_tool(&x, &tool_recent_events, args);
    if (x.st != WP_OK || x.call.is_error || x.call.structured == NULL) {
        (void)fprintf(stderr, "refused: %s\n  %s\n", args, x.call.error_text);
        CHECK(0);
        done(&x);
        return;
    }
    data = yyjson_mut_obj_get(x.call.structured, "data");
    CHECK_EQ_INT(yyjson_mut_get_uint(yyjson_mut_obj_get(data, "messages_total")), total);
    CHECK(yyjson_mut_is_arr(yyjson_mut_obj_get(data, "messages")));
    for (k = 0; k < EV_LOG_COUNT; k++) {
        CHECK(fake.last_query.logs[k] == (k == (size_t)own)); /* logs beside it widened nothing */
    }
    done(&x);
}

static void refused(const char *args, const char *says)
{
    run x;
    fake_reset();
    load_events();
    call_tool(&x, &tool_recent_events, args);
    if (!(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, says) != NULL)) {
        (void)fprintf(stderr, "expected a refusal \"%s\" for %s\n  got: %s\n", says, args,
                      x.call.is_error ? x.call.error_text : "(answered)");
        CHECK(0);
    }
    CHECK_EQ_INT(fake.events_calls, 0); /* refused before any log was read */
    done(&x);
}

static void test_messages_of(void)
{
    static char args[2048], defaults[2048];
    size_t n;

    /* the laptop's shape, 2026-12-14: seven inputs in the schema's order, logs as the default */
    answered("{\"minutes_back\":60,\"severity\":\"info\",\"logs\":[\"System\",\"Application\"],\"top_n\":20,"
             M_SYSTEM ",\"max_messages\":5,\"fold\":true}", EV_LOG_SYSTEM, 2);
    answered("{\"minutes_back\":60,\"severity\":\"info\",\"logs\":[\"System\",\"Application\"],\"top_n\":20,"
             M_SETUP ",\"max_messages\":5,\"fold\":true}", EV_LOG_SETUP, 1);
    /* the default as a set: the other order */
    answered("{\"severity\":\"info\",\"logs\":[\"Application\",\"System\"]," M_SYSTEM "}", EV_LOG_SYSTEM, 2);
    answered("{\"severity\":\"info\",\"logs\":[\"Application\",\"System\"]," M_SETUP "}", EV_LOG_SETUP, 1);
    /* logs that holds the group's own log, alone or among others */
    answered("{\"severity\":\"info\",\"logs\":[\"System\"]," M_SYSTEM "}", EV_LOG_SYSTEM, 2);
    answered("{\"severity\":\"info\",\"logs\":[\"Setup\",\"System\"]," M_SYSTEM "}", EV_LOG_SYSTEM, 2);
    answered("{\"severity\":\"info\",\"logs\":[\"System\",\"Application\",\"Setup\"]," M_SETUP "}", EV_LOG_SETUP, 1);
    /* and as before: no logs, null, an empty list */
    answered("{\"severity\":\"info\"," M_SYSTEM "}", EV_LOG_SYSTEM, 2);
    answered("{\"severity\":\"info\",\"logs\":null," M_SYSTEM "}", EV_LOG_SYSTEM, 2);
    answered("{\"severity\":\"info\",\"logs\":[]," M_SETUP "}", EV_LOG_SETUP, 1);

    /* every default of the schema, whatever they are on the day, beside messages_of */
    n = build_args(&tool_recent_events, true, defaults, sizeof defaults);
    CHECK(n > 0 && strstr(defaults, "\"logs\":[") != NULL && strlen(defaults) > 2u);
    /* severity stays at its default here (warning), and these groups are information: none at
     * warning or worse is an answer too. What is checked is that the call is not refused and
     * that only the group's own log is read. */
    (void)snprintf(args, sizeof args, "{%.*s," M_SYSTEM "}", (int)(strlen(defaults) - 2u), defaults + 1);
    {
        run x;
        fake_reset();
        load_events();
        call_tool(&x, &tool_recent_events, args);
        CHECK(x.st == WP_OK && !x.call.is_error);
        CHECK(fake.last_query.logs[EV_LOG_SYSTEM] && !fake.last_query.logs[EV_LOG_APPLICATION]);
        done(&x);
        (void)snprintf(args, sizeof args, "{%.*s," M_SETUP "}", (int)(strlen(defaults) - 2u), defaults + 1);
        fake_reset();
        load_events();
        call_tool(&x, &tool_recent_events, args);
        CHECK(x.st == WP_OK && !x.call.is_error);
        CHECK(fake.last_query.logs[EV_LOG_SETUP] && !fake.last_query.logs[EV_LOG_SYSTEM]);
        done(&x);
    }

    /* still refused, each its own case: a contradicting logs; providers; event_ids */
    refused("{\"logs\":[\"Setup\"]," M_SYSTEM "}",
            "invalid input logs: with messages_of, logs must include messages_of's log or be left out");
    refused("{\"logs\":[\"Application\"]," M_SETUP "}",
            "invalid input logs: with messages_of, logs must include messages_of's log or be left out");
    refused("{\"logs\":[\"Application\",\"Setup\"]," M_SYSTEM "}",
            "invalid input logs: with messages_of, logs must include messages_of's log or be left out");
    refused("{\"providers\":[\"Service Control Manager\"]," M_SYSTEM "}",
            "invalid input messages_of: it names its own provider and event_id; do not give providers or event_ids with it");
    refused("{\"event_ids\":[7045]," M_SYSTEM "}",
            "invalid input messages_of: it names its own provider and event_id; do not give providers or event_ids with it");
    refused("{\"logs\":[\"System\",\"Application\"],\"event_ids\":[7045]," M_SYSTEM "}",
            "do not give providers or event_ids with it"); /* the default logs does not excuse the others */
    /* a logs that is wrong by itself is refused as it is without messages_of */
    refused("{\"logs\":[\"Security\"]," M_SYSTEM "}", "invalid input logs: items must be System, Application or Setup");
    refused("{\"logs\":[\"System\",\"System\"]," M_SYSTEM "}", "invalid input logs");
}

/* ---- 3. the schema's default for logs is the code's -------------------------------------- */

static void test_logs_default_is_the_codes(void)
{
    yyjson_doc *schema = yyjson_read(tool_recent_events.input_schema_json, strlen(tool_recent_events.input_schema_json), 0);
    yyjson_val *def = yyjson_obj_get(yyjson_obj_get(yyjson_obj_get(yyjson_doc_get_root(schema), "properties"), "logs"), "default");
    bool from_schema[EV_LOG_COUNT], from_code[EV_LOG_COUNT];
    yyjson_val *item;
    size_t i, max, k;
    memset(from_schema, 0, sizeof from_schema);
    memset(from_code, 0, sizeof from_code);
    CHECK(yyjson_is_arr(def) && yyjson_arr_size(def) > 0);
    yyjson_arr_foreach(def, i, max, item) {
        bool known = false;
        for (k = 0; k < EV_LOG_COUNT; k++) {
            if (yyjson_equals_str(item, ev_log_names[k])) {
                CHECK(!from_schema[k]); /* no log twice */
                from_schema[k] = true;
                known = true;
            }
        }
        CHECK(known);
    }
    re_default_logs(from_code);
    for (k = 0; k < EV_LOG_COUNT; k++) {
        CHECK(from_schema[k] == from_code[k]);
    }
    yyjson_doc_free(schema);
}

int main(void)
{
    test_every_tool();
    test_messages_of();
    test_logs_default_is_the_codes();
    return CHECK_DONE();
}
