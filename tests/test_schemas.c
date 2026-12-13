/*
 * test_schemas.c - the embedded schemas (docs/schemas, via cmake/embed_schemas.cmake)
 * parse as JSON and follow the contract rules in docs/TOOLS.md:
 *   inputs:  type object, additionalProperties false (closed);
 *   outputs: type object, no additionalProperties false (open: fields may be added),
 *            the envelope fields required, schema_version 7, tool = the tool's name;
 *   all:     portable to single-type dialects (the OpenAPI subset Gemini uses, as MCP
 *            Inspector's --strict check warns): no "type" given as an array (nullable
 *            fields use anyOf), and no property schema that is an empty object.
 */
#include <string.h>

#include "support/check.h"
#include "tools/schemas.h"
#include "yyjson.h"

/* Compare a yyjson string with a C string by length and bytes (the lint rule for JSON). */
static int str_is(yyjson_val *v, const char *s)
{
    size_t n = strlen(s);
    return yyjson_is_str(v) && yyjson_get_len(v) == n && memcmp(yyjson_get_str(v), s, n) == 0;
}

static int has_required(yyjson_val *schema, const char *name)
{
    yyjson_val *req = yyjson_obj_get(schema, "required");
    size_t i, max;
    yyjson_val *item;
    if (!yyjson_is_arr(req)) {
        return 0;
    }
    yyjson_arr_foreach(req, i, max, item) {
        if (str_is(item, name)) {
            return 1;
        }
    }
    return 0;
}

/* Walk every schema object below `v`; count the portability problems. */
static int portability_problems(yyjson_val *v, const char *tool)
{
    int problems = 0;
    size_t i, max;
    yyjson_val *key, *val;
    if (yyjson_is_arr(v)) {
        yyjson_arr_foreach(v, i, max, val) {
            problems += portability_problems(val, tool);
        }
        return problems;
    }
    if (!yyjson_is_obj(v)) {
        return 0;
    }
    if (yyjson_is_arr(yyjson_obj_get(v, "type"))) {
        (void)fprintf(stderr, "%s: a \"type\" is an array; use anyOf\n", tool);
        problems++;
    }
    yyjson_obj_foreach(v, i, max, key, val) {
        if (str_is(key, "enum") || str_is(key, "const") || str_is(key, "default") || str_is(key, "required")) {
            continue; /* values, not schemas */
        }
        if (str_is(key, "properties") && yyjson_is_obj(val)) {
            size_t j, jmax;
            yyjson_val *pk, *pv;
            yyjson_obj_foreach(val, j, jmax, pk, pv) {
                if (yyjson_is_obj(pv) && yyjson_obj_size(pv) == 0) {
                    (void)fprintf(stderr, "%s: property %s has an empty schema\n", tool, yyjson_get_str(pk));
                    problems++;
                }
            }
        }
        problems += portability_problems(val, tool);
    }
    return problems;
}

static void check_portable(const char *tool, const char *json)
{
    yyjson_doc *d = yyjson_read(json, strlen(json), 0);
    CHECK(d != NULL);
    CHECK_EQ_INT(portability_problems(yyjson_doc_get_root(d), tool), 0);
    yyjson_doc_free(d);
}

static void check_input(const char *tool, const char *json)
{
    (void)tool; /* named in the output check's messages; kept here for symmetry */
    yyjson_doc *d = yyjson_read(json, strlen(json), 0);
    yyjson_val *root = yyjson_doc_get_root(d);
    CHECK(d != NULL && yyjson_is_obj(root));
    CHECK(str_is(yyjson_obj_get(root, "type"), "object"));
    CHECK(yyjson_is_false(yyjson_obj_get(root, "additionalProperties")));
    CHECK(yyjson_obj_get(root, "$schema") == NULL); /* default dialect: 2020-12 */
    /* "properties" may be absent only for a tool that takes no arguments at all */
    if (yyjson_obj_get(root, "properties") != NULL) {
        CHECK(yyjson_is_obj(yyjson_obj_get(root, "properties")));
    }
    yyjson_doc_free(d);
}

static void check_output(const char *tool, const char *json)
{
    static const char *const envelope[] = {
        "schema_version", "tool", "captured_at_utc", "window_ms_actual", "elevated",
        "via_service", "cost_ms", "clamped", "degraded", "truncated", "data",
    };
    yyjson_doc *d = yyjson_read(json, strlen(json), 0);
    yyjson_val *root = yyjson_doc_get_root(d);
    yyjson_val *props = yyjson_obj_get(root, "properties");
    size_t i;
    CHECK(d != NULL && yyjson_is_obj(root));
    CHECK(str_is(yyjson_obj_get(root, "type"), "object"));
    CHECK(yyjson_obj_get(root, "additionalProperties") == NULL);
    for (i = 0; i < sizeof envelope / sizeof envelope[0]; i++) {
        if (!has_required(root, envelope[i])) {
            (void)fprintf(stderr, "%s output: %s not required\n", tool, envelope[i]);
            CHECK(0);
        }
    }
    CHECK(yyjson_get_int(yyjson_obj_get(yyjson_obj_get(props, "schema_version"), "const")) == 7);
    CHECK(str_is(yyjson_obj_get(yyjson_obj_get(props, "tool"), "const"), tool));
    CHECK(yyjson_is_obj(yyjson_obj_get(props, "data")));
    yyjson_doc_free(d);
}

/* The build identity (DESIGN.md D17): 16 lowercase hex digits, from cmake/embed_schemas.cmake. */
static void check_build_id(void)
{
    size_t i, n = strlen(wp_build_id);
    CHECK_EQ_INT(n, 16);
    for (i = 0; i < n; i++) {
        char c = wp_build_id[i];
        CHECK((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
}

int main(void)
{
    size_t i;
    check_build_id();
    CHECK_EQ_INT(wp_schema_count, 15); /* Phase 6: history; Phase 10: find_processes; Phase 11: network_latency */
    for (i = 0; i < wp_schema_count; i++) {
        check_input(wp_schemas[i].tool, wp_schemas[i].input);
        check_output(wp_schemas[i].tool, wp_schemas[i].output);
        check_portable(wp_schemas[i].tool, wp_schemas[i].input);
        check_portable(wp_schemas[i].tool, wp_schemas[i].output);
    }
    return CHECK_DONE();
}
