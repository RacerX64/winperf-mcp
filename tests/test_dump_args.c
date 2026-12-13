/*
 * test_dump_args.c - the two --dump argument spellings must be one code path.
 *
 * For each case the same arguments are written twice, as key=value pairs and as one JSON
 * object. Both are parsed, and we check that
 *   1. the parsed objects are equal JSON,
 *   2. the real processes reader (dump_read_processes_args) returns the same status,
 *      the same values after defaults and clamping, and the same `clamped` list.
 */
#include <string.h>

#include <yyjson.h>

#include "cli/dump_args.h"
#include "support/check.h"

typedef struct outcome {
    wp_status parse;
    wp_status read;
    bool keys_ok;
    processes_args args;
    char clamped[256]; /* the clamped list, serialised */
    yyjson_val *obj;
} outcome;

static void run_one(arena *a, int argc, char **argv, outcome *o)
{
    yyjson_alc alc = json_arena_allocator(a);
    dump_ctx ctx;
    size_t len = 0;
    char *text;

    memset(o, 0, sizeof *o);
    memset(&ctx, 0, sizeof ctx);
    o->parse = dump_parse_args(argc, argv, a, &o->obj);
    if (o->parse != WP_OK) {
        return;
    }
    o->keys_ok = dump_check_keys(o->obj, processes_keys, processes_key_count);
    ctx.arena = a;
    ctx.args = o->obj;
    ctx.doc = yyjson_mut_doc_new(&alc);
    ctx.clamped = yyjson_mut_arr(ctx.doc);
    yyjson_mut_doc_set_root(ctx.doc, ctx.clamped);
    o->read = dump_read_processes_args(&ctx, &o->args);
    text = yyjson_mut_write_opts(ctx.doc, 0, &alc, &len, NULL);
    if (text != NULL && len < sizeof o->clamped) {
        memcpy(o->clamped, text, len);
    }
}

/* `pairs` and `json` are the same arguments in the two spellings. */
static void same(int npairs, char **pairs, char *json, wp_status expect_read, const char *expect_clamped)
{
    arena a;
    outcome kv, js;
    char *json_argv[1];

    json_argv[0] = json;
    arena_init(&a, 1u << 20);
    run_one(&a, npairs, pairs, &kv);
    run_one(&a, 1, json_argv, &js);

    CHECK(kv.parse == WP_OK && js.parse == WP_OK);
    CHECK(kv.obj != NULL && js.obj != NULL && yyjson_equals(kv.obj, js.obj));
    CHECK(kv.keys_ok == js.keys_ok);
    CHECK_EQ_INT(kv.read, js.read);
    CHECK_EQ_INT(kv.read, expect_read);
    CHECK_EQ_INT(kv.args.window_ms, js.args.window_ms);
    CHECK_EQ_INT(kv.args.top_n, js.args.top_n);
    CHECK_EQ_INT(kv.args.pid, js.args.pid);
    CHECK_EQ_INT(kv.args.sort_by, js.args.sort_by);
    CHECK(strcmp(kv.clamped, js.clamped) == 0);
    if (expect_clamped != NULL) {
        CHECK(strcmp(kv.clamped, expect_clamped) == 0);
    }
    arena_free(&a);
}

static void test_defaults(void)
{
    arena a;
    outcome kv, js;
    char empty_json[] = "{}";
    char *json_argv[1];

    json_argv[0] = empty_json;
    arena_init(&a, 1u << 20);
    run_one(&a, 0, NULL, &kv);            /* no arguments at all */
    run_one(&a, 1, json_argv, &js);       /* an empty JSON object */
    CHECK(kv.obj != NULL && js.obj != NULL && yyjson_equals(kv.obj, js.obj));
    CHECK(kv.read == WP_OK && js.read == WP_OK);
    CHECK(kv.args.window_ms == 2000 && js.args.window_ms == 2000);
    CHECK(kv.args.top_n == 0 && kv.args.pid == 0 && kv.args.sort_by == SORT_CPU);
    CHECK(strcmp(kv.clamped, "[]") == 0 && strcmp(js.clamped, "[]") == 0);
    arena_free(&a);
}

static void test_equivalent_spellings(void)
{
    {   /* in range */
        char p1[] = "window_ms=3000", p2[] = "top_n=5", p3[] = "sort_by=pid", p4[] = "pid=42";
        char *pairs[] = {p1, p2, p3, p4};
        char json[] = "{\"window_ms\":3000,\"top_n\":5,\"sort_by\":\"pid\",\"pid\":42}";
        same(4, pairs, json, WP_OK, "[]");
    }
    {   /* clamped low and high, and a negative number */
        char p1[] = "window_ms=5", p2[] = "top_n=999999", p3[] = "pid=-1";
        char *pairs[] = {p1, p2, p3};
        char json[] = "{\"window_ms\":5,\"top_n\":999999,\"pid\":-1}";
        same(3, pairs, json, WP_OK,
             "[{\"input\":\"window_ms\",\"requested\":5,\"used\":100},"
             "{\"input\":\"top_n\",\"requested\":999999,\"used\":100000},"
             "{\"input\":\"pid\",\"requested\":-1,\"used\":0}]");
    }
    {   /* a JSON-quoted string value means the same as the bare word */
        char p1[] = "sort_by=\"core_peg\"";
        char *pairs[] = {p1};
        char json[] = "{\"sort_by\":\"core_peg\"}";
        same(1, pairs, json, WP_OK, "[]");
    }
    {   /* wrong types are refused the same way */
        char p1[] = "window_ms=abc";
        char *pairs[] = {p1};
        char json[] = "{\"window_ms\":\"abc\"}";
        same(1, pairs, json, WP_ERR_INVALID, NULL);
    }
    {
        char p1[] = "window_ms=1.5";
        char *pairs[] = {p1};
        char json[] = "{\"window_ms\":1.5}";
        same(1, pairs, json, WP_ERR_INVALID, NULL);
    }
    {
        char p1[] = "top_n=true";
        char *pairs[] = {p1};
        char json[] = "{\"top_n\":true}";
        same(1, pairs, json, WP_ERR_INVALID, NULL);
    }
    {
        char p1[] = "sort_by=fastest";
        char *pairs[] = {p1};
        char json[] = "{\"sort_by\":\"fastest\"}";
        same(1, pairs, json, WP_ERR_INVALID, NULL);
    }
    {   /* an unknown key is caught by the same check */
        char p1[] = "bogus=1";
        char *pairs[] = {p1};
        char json[] = "{\"bogus\":1}";
        same(1, pairs, json, WP_OK, "[]");
    }
}

/* Malformed input in either spelling is a parse error, never a half-built object. */
static void test_malformed(void)
{
    char b1[] = "=3", b2[] = "noequals", b3[] = "Window_ms=1", b4[] = "{not json", b5[] = "[1]";
    char d1[] = "top_n=1", d2[] = "top_n=2";
    char *one[1];
    char *dup[] = {d1, d2};
    char *bad[] = {b1, b2, b3, b4, b5};
    arena a;
    yyjson_val *obj = NULL;
    size_t i;

    arena_init(&a, 1u << 20);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        one[0] = bad[i];
        obj = NULL;
        CHECK(dump_parse_args(1, one, &a, &obj) == WP_ERR_INVALID);
        CHECK(obj == NULL);
    }
    CHECK(dump_parse_args(2, dup, &a, &obj) == WP_ERR_INVALID); /* repeated key */
    arena_free(&a);
}

/* --dump events: list arguments as "a,b" (key=value) and ["a","b"] (JSON) are equal. */
static void read_events(arena *a, int argc, char **argv, wp_status *st, events_args *ev)
{
    yyjson_alc alc = json_arena_allocator(a);
    dump_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    memset(ev, 0, sizeof *ev);
    ctx.arena = a;
    CHECK(dump_parse_args(argc, argv, a, &ctx.args) == WP_OK);
    ctx.doc = yyjson_mut_doc_new(&alc);
    ctx.clamped = yyjson_mut_arr(ctx.doc);
    *st = dump_read_events_args(&ctx, ev);
}

static void test_events_lists(void)
{
    arena a;
    wp_status s1, s2;
    events_args e1, e2;
    size_t i;
    {
        char p1[] = "logs=system, Setup", p2[] = "providers=Disk,Microsoft-Windows-WHEA-Logger",
             p3[] = "severity=error", p4[] = "minutes_back=50000";
        char *pairs[] = {p1, p2, p3, p4};
        char json[] = "{\"logs\":[\"system\",\" Setup\"],\"providers\":[\"Disk\",\"Microsoft-Windows-WHEA-Logger\"],"
                      "\"severity\":\"error\",\"minutes_back\":50000}";
        char *jv[] = {json};
        arena_init(&a, 1u << 20);
        read_events(&a, 4, pairs, &s1, &e1);
        read_events(&a, 1, jv, &s2, &e2);
        CHECK(s1 == WP_OK && s2 == WP_OK);
        for (i = 0; i < EV_LOG_COUNT; i++) {
            CHECK(e1.logs[i] == e2.logs[i]);
        }
        CHECK(e1.logs[EV_LOG_SYSTEM] && e1.logs[EV_LOG_SETUP] && !e1.logs[EV_LOG_APPLICATION]);
        CHECK(e1.provider_count == 2 && e2.provider_count == 2);
        CHECK(strcmp(e1.providers[1], e2.providers[1]) == 0);
        CHECK(e1.severity == EV_ERROR && e2.severity == EV_ERROR);
        CHECK(e1.minutes_back == 43200 && e2.minutes_back == 43200); /* clamped the same (30 days: Phase 10 item 6c) */
        CHECK(e1.top_n == 20 && e1.top_n == e2.top_n);
        CHECK(e1.max_events == 20000u && e2.max_events == 20000u && e1.messages == 1u && e1.event_id_count == 0u);
        arena_free(&a);
    }
    {   /* defaults */
        arena_init(&a, 1u << 20);
        read_events(&a, 0, NULL, &s1, &e1);
        CHECK(s1 == WP_OK && e1.logs[EV_LOG_SYSTEM] && e1.logs[EV_LOG_APPLICATION] && !e1.logs[EV_LOG_SETUP]);
        CHECK(e1.severity == EV_WARNING && e1.minutes_back == 30 && e1.provider_count == 0);
        arena_free(&a);
    }
    {   /* refused the same way in both spellings */
        char k1[] = "logs=Security", k2[] = "providers=x' or '1'='1", k3[] = "logs=System,,Setup",
             k4[] = "providers=a,b,c,d,e,f,g,h,i";
        char j1[] = "{\"logs\":[\"Security\"]}", j2[] = "{\"providers\":[\"x' or '1'='1\"]}",
             j3[] = "{\"logs\":[\"System\",\"\",\"Setup\"]}",
             j4[] = "{\"providers\":[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\",\"g\",\"h\",\"i\"]}";
        char *kv[] = {k1, k2, k3, k4};
        char *js[] = {j1, j2, j3, j4};
        for (i = 0; i < 4; i++) {
            arena_init(&a, 1u << 20);
            read_events(&a, 1, &kv[i], &s1, &e1);
            read_events(&a, 1, &js[i], &s2, &e2);
            CHECK(s1 == WP_ERR_INVALID && s2 == WP_ERR_INVALID);
            arena_free(&a);
        }
    }
}

int main(void)
{
    test_events_lists();
    test_defaults();
    test_equivalent_spellings();
    test_malformed();
    return CHECK_DONE();
}
