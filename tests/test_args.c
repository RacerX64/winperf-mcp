/* test_args.c - tool argument rules (docs/TOOLS.md, "Rules shared by the Phase 3 tools"). */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "mcp/json.h"
#include "support/check.h"
#include "tools/args.h"

/* One test case's memory: an arena, the parsed arguments, an output doc. */
typedef struct harness {
    arena a;
    yyjson_mut_doc *doc;
    yyjson_mut_val *clamped;
    arg_reader r;
    char clamped_json[512];
} harness;

static void start(harness *h, const char *json)
{
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&h->a, 1u << 20);
    alc = json_arena_allocator(&h->a);
    d = yyjson_read_opts((char *)json, strlen(json), 0, &alc, NULL);
    CHECK(d != NULL);
    h->doc = yyjson_mut_doc_new(&alc);
    h->clamped = yyjson_mut_arr(h->doc);
    yyjson_mut_doc_set_root(h->doc, h->clamped);
    arg_reader_init(&h->r, h->doc, yyjson_doc_get_root(d), h->clamped);
}

/* The clamped array, serialised, for comparing with a literal. */
static const char *clamped_text(harness *h)
{
    yyjson_alc alc = json_arena_allocator(&h->a);
    size_t len = 0;
    char *t = yyjson_mut_write_opts(h->doc, 0, &alc, &len, NULL);
    h->clamped_json[0] = '\0';
    if (t != NULL && len < sizeof h->clamped_json) {
        memcpy(h->clamped_json, t, len);
        h->clamped_json[len] = '\0';
    }
    return h->clamped_json;
}

static void finish(harness *h)
{
    arena_free(&h->a);
}

static const char *const keys[] = {"window_seconds", "top_n", "sort_by", "include_thread_modules", "pid"};
static const char *const sorts[] = {"cpu", "core_peg", "memory"};

static void test_unknown_key(void)
{
    harness h;
    start(&h, "{\"window_seconds\":3,\"windowSeconds\":3}");
    CHECK(arg_check_keys(&h.r, keys, 5) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "unknown input \"windowSeconds\"") != NULL);
    finish(&h);

    /* a hostile key name is echoed cleaned and cut short */
    start(&h, "{\"\\u202eevil\\u0000\\n0123456789012345678901234567890123456789012345678901234567890\":1}");
    CHECK(arg_check_keys(&h.r, keys, 5) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "\xe2\x80\xae") == NULL && strchr(h.r.error, '\n') == NULL);
    CHECK(strlen(h.r.error) < 120);
    finish(&h);

    start(&h, "{}");
    CHECK(arg_check_keys(&h.r, keys, 5) == WP_OK);
    finish(&h);
}

static void test_uint_rules(void)
{
    harness h;
    uint32_t v = 0;

    start(&h, "{}");                                    /* missing: default, no entry */
    CHECK(arg_uint(&h.r, "window_seconds", 3, 1, 10, &v) == WP_OK && v == 3);
    CHECK(strcmp(clamped_text(&h), "[]") == 0);
    finish(&h);

    start(&h, "{\"window_seconds\":10}");               /* at the limit: not clamped */
    CHECK(arg_uint(&h.r, "window_seconds", 3, 1, 10, &v) == WP_OK && v == 10);
    CHECK(strcmp(clamped_text(&h), "[]") == 0);
    finish(&h);

    start(&h, "{\"window_seconds\":30}");               /* above: clamped to max */
    CHECK(arg_uint(&h.r, "window_seconds", 3, 1, 10, &v) == WP_OK && v == 10);
    CHECK(strcmp(clamped_text(&h), "[{\"input\":\"window_seconds\",\"requested\":30,\"used\":10}]") == 0);
    finish(&h);

    start(&h, "{\"window_seconds\":0}");                /* below: clamped to min */
    CHECK(arg_uint(&h.r, "window_seconds", 3, 1, 10, &v) == WP_OK && v == 1);
    CHECK(strcmp(clamped_text(&h), "[{\"input\":\"window_seconds\",\"requested\":0,\"used\":1}]") == 0);
    finish(&h);

    start(&h, "{\"window_seconds\":-5}");               /* negative: min, requested kept */
    CHECK(arg_uint(&h.r, "window_seconds", 3, 1, 10, &v) == WP_OK && v == 1);
    CHECK(strcmp(clamped_text(&h), "[{\"input\":\"window_seconds\",\"requested\":-5,\"used\":1}]") == 0);
    finish(&h);

    start(&h, "{\"top_n\":18446744073709551615}");      /* UINT64_MAX */
    CHECK(arg_uint(&h.r, "top_n", 10, 1, 25, &v) == WP_OK && v == 25);
    CHECK(strcmp(clamped_text(&h), "[{\"input\":\"top_n\",\"requested\":18446744073709551615,\"used\":25}]") == 0);
    finish(&h);

    /* wrong types: errors, never clamped */
    {
        static const char *const bad[] = {
            "{\"window_seconds\":2.5}", "{\"window_seconds\":3.0}", "{\"window_seconds\":1e1}",
            "{\"window_seconds\":\"3\"}", "{\"window_seconds\":true}", "{\"window_seconds\":null}",
            "{\"window_seconds\":[3]}", "{\"window_seconds\":{}}", "{\"top_n\":1e30}",
        };
        size_t i;
        for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            start(&h, bad[i]);
            CHECK(arg_uint(&h.r, "window_seconds", 3, 1, 10, &v) == (strstr(bad[i], "top_n") ? WP_OK : WP_ERR_INVALID));
            CHECK(arg_uint(&h.r, "top_n", 10, 1, 25, &v) == (strstr(bad[i], "top_n") ? WP_ERR_INVALID : WP_OK));
            CHECK(strstr(h.r.error, "must be a whole number") != NULL);
            CHECK(strcmp(clamped_text(&h), "[]") == 0);
            finish(&h);
        }
    }
}

static void test_required(void)
{
    harness h;
    uint32_t pid = 7;
    start(&h, "{}");
    CHECK(arg_uint_required(&h.r, "pid", 0, 0xFFFFFFFFu, &pid) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "pid: is required") != NULL);
    finish(&h);

    start(&h, "{\"pid\":4294967295}");
    CHECK(arg_uint_required(&h.r, "pid", 0, 0xFFFFFFFFu, &pid) == WP_OK && pid == 4294967295u);
    finish(&h);

    start(&h, "{\"pid\":4294967296}");                  /* above the range of a pid: refused */
    CHECK(arg_uint_required(&h.r, "pid", 0, 0xFFFFFFFFu, &pid) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "invalid input pid: must be 0 to 4294967295 (got 4294967296)") != NULL);
    CHECK(strcmp(clamped_text(&h), "[]") == 0);
    finish(&h);

    start(&h, "{\"pid\":-1}");                         /* not clamped to 0 */
    CHECK(arg_uint_required(&h.r, "pid", 0, 0xFFFFFFFFu, &pid) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "(got -1)") != NULL);
    finish(&h);

    start(&h, "{\"pid\":1.5}");
    CHECK(arg_uint_required(&h.r, "pid", 0, 0xFFFFFFFFu, &pid) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "must be a whole number") != NULL);
    finish(&h);
}

static void test_bool_and_choice(void)
{
    harness h;
    bool b = false;
    size_t idx = 99;

    start(&h, "{\"include_thread_modules\":true,\"sort_by\":\"core_peg\"}");
    CHECK(arg_bool(&h.r, "include_thread_modules", false, &b) == WP_OK && b);
    CHECK(arg_choice(&h.r, "sort_by", sorts, 3, 0, &idx) == WP_OK && idx == 1);
    finish(&h);

    start(&h, "{}");
    CHECK(arg_bool(&h.r, "include_thread_modules", false, &b) == WP_OK && !b);
    CHECK(arg_choice(&h.r, "sort_by", sorts, 3, 0, &idx) == WP_OK && idx == 0);
    finish(&h);

    start(&h, "{\"include_thread_modules\":1}");
    CHECK(arg_bool(&h.r, "include_thread_modules", false, &b) == WP_ERR_INVALID);
    CHECK(strstr(h.r.error, "must be true or false (got a whole number)") != NULL);
    finish(&h);

    /* case matters; near misses and wrong types list the allowed values */
    {
        static const char *const bad[] = {
            "{\"sort_by\":\"CPU\"}", "{\"sort_by\":\"cpu \"}", "{\"sort_by\":\"\"}",
            "{\"sort_by\":\"cpu\\u0000\"}", "{\"sort_by\":1}", "{\"sort_by\":[\"cpu\"]}",
        };
        size_t i;
        for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            start(&h, bad[i]);
            CHECK(arg_choice(&h.r, "sort_by", sorts, 3, 0, &idx) == WP_ERR_INVALID);
            CHECK(strstr(h.r.error, "must be one of: cpu, core_peg, memory") != NULL);
            finish(&h);
        }
    }
}

/* The log line's argument text (front-end and service, design 10): order kept, strings
 * quoted, negative numbers signed, arrays and objects shown only as [..] and {..}; a pair that
 * does not fit is left out whole; NULL or a non-object gives "". */
static void test_describe(void)
{
    char out[128];
    arena a;
    yyjson_alc alc;
    yyjson_doc *d;
    static const char json[] = "{\"minutes_back\":5,\"metric\":\"cpu\",\"pid\":-1,\"on\":true,\"x\":[1],\"y\":{}}";
    arena_init(&a, 1u << 20);
    alc = json_arena_allocator(&a);
    d = yyjson_read_opts((char *)json, sizeof json - 1u, 0, &alc, NULL);
    CHECK(d != NULL);
    args_describe(yyjson_doc_get_root(d), out, sizeof out, NULL);
    CHECK(strcmp(out, " minutes_back=5 metric=\"cpu\" pid=-1 on=true x=[..] y={..}") == 0);
    args_describe(yyjson_doc_get_root(d), out, 30, NULL);
    CHECK(strcmp(out, " minutes_back=5 metric=\"cpu\"") == 0); /* the next pair would not fit */
    args_describe(NULL, out, sizeof out, NULL);
    CHECK(out[0] == '\0');
    args_describe(yyjson_arr_get(yyjson_obj_get(yyjson_doc_get_root(d), "x"), 0), out, sizeof out, NULL);
    CHECK(out[0] == '\0'); /* a number, not an object */
    arena_free(&a);
}

/* Phase 12a item 5 (L2, L3): logged inputs and the client's own text, masked before the cut, with
 * the fake PC name; a program name as it is. */
static void test_describe_masked(void)
{
    static const ev_names pc = {{"FAKEPC", "fakepc", ""}};
    char out[512], one[65];
    arena a;
    yyjson_alc alc;
    yyjson_doc *d;
    static const char json[] =
        "{\"entry\":\"OneDrive Task-S-1-5-21-1111111111-2222222222-3333333333-1001\","
        "\"path\":\"C:\\\\Users\\\\alice\\\\x.exe\",\"who\":\"FAKEPC\\\\alice\","
        "\"mail\":\"alice@example.com\",\"name\":\"steam.exe\"}";
    arena_init(&a, 1u << 20);
    alc = json_arena_allocator(&a);
    d = yyjson_read_opts((char *)json, sizeof json - 1u, 0, &alc, NULL);
    CHECK(d != NULL);
    args_describe(yyjson_doc_get_root(d), out, sizeof out, &pc);
    if (strcmp(out, " entry=\"OneDrive Task-S-1-5-21-*-1001\" path=\"C:\\Users\\*\\x.exe\" who=\"*\\*\" "
                    "mail=\"*@*\" name=\"steam.exe\"") != 0) {
        (void)fprintf(stderr, "masked describe: %s\n", out);
        CHECK(0);
    }
    CHECK(strstr(out, "alice") == NULL && strstr(out, "FAKEPC") == NULL && strstr(out, "1111111111") == NULL);
    arena_free(&a);

    /* the cut at 64 bytes falls inside the SID: masked first, so no digit of it shows */
    {
        char v[160];
        (void)snprintf(v, sizeof v, "%s S-1-5-21-1111111111-2222222222-3333333333-1001",
                       "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"); /* 50 bytes, then the SID */
        args_echo(one, sizeof one, v, strlen(v), 64u, &pc);
        CHECK(strlen(one) == 64u && strstr(one, " S-1-5-21-*-") != NULL && strstr(one, "1111") == NULL);
        /* and an account on this PC across the cut */
        (void)snprintf(v, sizeof v, "%s FAKEPC\\alice", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"); /* 55 */
        args_echo(one, sizeof one, v, strlen(v), 64u, &pc);
        CHECK(strstr(one, "*\\*") != NULL && strstr(one, "alice") == NULL && strstr(one, "FAKEPC") == NULL);
        /* a cut that makes a name position is masked too ("computer FAKEPCX..." cut after FAKEPC) */
        (void)snprintf(v, sizeof v, "%s computer FAKEPCXYZ", "cccccccccccccccccccccccccccccccccccccccccccccccc"); /* 48: the cut ends right after FAKEPC */
        args_echo(one, sizeof one, v, strlen(v), 64u, &pc);
        CHECK(strstr(one, "FAKEPC") == NULL);
    }
    /* the client's name and version (L3) */
    args_echo(one, sizeof one, "client of FAKEPC\\alice", strlen("client of FAKEPC\\alice"), 64u, &pc);
    CHECK(strcmp(one, "client of *\\*") == 0);
    args_echo(one, sizeof one, "1.0 alice@example.com", strlen("1.0 alice@example.com"), 64u, &pc);
    CHECK(strcmp(one, "1.0 *@*") == 0);
    args_echo(one, sizeof one, "claude-ai", strlen("claude-ai"), 64u, &pc);
    CHECK(strcmp(one, "claude-ai") == 0);
    /* no names known: SIDs, folders and e-mails still masked */
    args_echo(one, sizeof one, "C:\\Users\\alice\\x", strlen("C:\\Users\\alice\\x"), 64u, NULL);
    CHECK(strcmp(one, "C:\\Users\\*\\x") == 0);
    {
        ev_names none;
        args_log_names(NULL, &none);
        CHECK(none.name[0][0] == '\0' && none.name[1][0] == '\0' && none.name[2][0] == '\0');
    }
}

int main(void)
{
    test_describe();
    test_describe_masked();
    test_unknown_key();
    test_uint_rules();
    test_required();
    test_bool_and_choice();
    return CHECK_DONE();
}
