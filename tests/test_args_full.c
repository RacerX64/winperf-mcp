/* test_args_full.c - a call's lists and objects written out for the debug log line (0.14.1;
 * src/tools/args_full.c). The rule for a caller's text is args_describe's: masked, cleaned, cut. */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "mcp/json.h"
#include "support/check.h"
#include "tools/args.h"

/* Describe `json`'s lists and objects into `out`. */
static void lists_of(const char *json, char *out, size_t cap, const ev_names *names)
{
    arena a;
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&a, 1u << 20);
    alc = json_arena_allocator(&a);
    d = yyjson_read_opts((char *)json, strlen(json), 0, &alc, NULL);
    CHECK(d != NULL);
    args_describe_lists(yyjson_doc_get_root(d), out, cap, names);
    arena_free(&a);
}

static void expect(const char *json, size_t cap, const ev_names *names, const char *want)
{
    char out[1024];
    lists_of(json, out, cap < sizeof out ? cap : sizeof out, names);
    if (strcmp(out, want) != 0) {
        (void)fprintf(stderr, "args_describe_lists: got [%s]\n                     want [%s]\n", out, want);
        CHECK(0);
    }
}

/* What the line shows: only lists and objects, in the order sent; items in full; one level. */
static void test_shapes(void)
{
    /* the laptop's call of 2026-12-14, as it is inferred: the plain inputs are not repeated */
    expect("{\"minutes_back\":60,\"severity\":\"info\",\"logs\":[\"System\",\"Application\"],\"top_n\":20,"
           "\"messages_of\":{\"log\":\"System\",\"provider\":\"Service Control Manager\",\"event_id\":7045},"
           "\"max_messages\":5,\"fold\":true}",
           1024, NULL,
           " logs=[\"System\",\"Application\"] messages_of={log=\"System\" provider=\"Service Control Manager\" "
           "event_id=7045}");
    /* numbers, an empty list, an empty object, and what is deeper than one level */
    expect("{\"event_ids\":[1,2,-3],\"e\":[],\"o\":{},\"deep\":[[1],{\"a\":1},null,true,false,1.5]}", 1024, NULL,
           " event_ids=[1,2,-3] e=[] o={} deep=[[..],{..},null,true,false,1.5]");
    expect("{\"o\":{\"list\":[1],\"obj\":{\"a\":1},\"n\":null}}", 1024, NULL, " o={list=[..] obj={..} n=null}");
    /* nothing to add: no line */
    expect("{\"pid\":1,\"name\":\"steam.exe\",\"on\":true}", 1024, NULL, "");
    expect("{}", 1024, NULL, "");
    expect("[1,2]", 1024, NULL, ""); /* not an object */
    {
        char out[8] = "x";
        args_describe_lists(NULL, out, sizeof out, NULL);
        CHECK(out[0] == '\0');
        out[0] = 'x';
        args_describe_lists(NULL, out, 0, NULL); /* no room at all: nothing is written */
        CHECK(out[0] == 'x');
    }
}

/* A pair that does not fit whole is left out, with everything after it. */
static void test_fit(void)
{
    static const char json[] = "{\"logs\":[\"System\",\"Application\"],\"m\":{\"log\":\"System\"},\"z\":[1]}";
    static const char first[] = " logs=[\"System\",\"Application\"]"; /* 30 characters */
    CHECK_EQ_INT(strlen(first), 30);
    expect(json, 1024, NULL, " logs=[\"System\",\"Application\"] m={log=\"System\"} z=[1]");
    expect(json, 31, NULL, first);  /* exactly room for the first pair and the ending zero */
    expect(json, 40, NULL, first);  /* the second does not fit whole; the third is not tried */
    expect(json, 30, NULL, "");     /* one byte short for the first */
    expect(json, 1, NULL, "");
}

/* Text inside a list or an object is masked as a text input is, keys too, and cut at 64 bytes. */
static void test_masked(void)
{
    static const ev_names pc = {{"FAKEPC", "fakepc", ""}};
    char out[1024];
    static const char json[] =
        "{\"providers\":[\"FAKEPC\\\\alice\",\"C:\\\\Users\\\\alice\\\\x.exe\",\"steam.exe\","
        "\"Task-S-1-5-21-1111111111-2222222222-3333333333-1001\"],"
        "\"o\":{\"mail\":\"alice@example.com\",\"C:\\\\Users\\\\alice\\\\k\":1}}";
    lists_of(json, out, sizeof out, &pc);
    if (strcmp(out, " providers=[\"*\\*\",\"C:\\Users\\*\\x.exe\",\"steam.exe\",\"Task-S-1-5-21-*-1001\"] "
                    "o={mail=\"*@*\" C:\\Users\\*\\k=1}") != 0) {
        (void)fprintf(stderr, "masked lists: %s\n", out);
        CHECK(0);
    }
    CHECK(strstr(out, "alice") == NULL && strstr(out, "FAKEPC") == NULL && strstr(out, "1111111111") == NULL);
    {
        /* an item of 100 bytes shows its first 64 */
        char j[160], want[96];
        (void)snprintf(j, sizeof j, "{\"x\":[\"%0100d\"]}", 0);
        (void)snprintf(want, sizeof want, " x=[\"%064d\"]", 0);
        lists_of(j, out, sizeof out, &pc);
        CHECK(strcmp(out, want) == 0);
    }
}

int main(void)
{
    test_shapes();
    test_fit();
    test_masked();
    return CHECK_DONE();
}
