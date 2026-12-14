/*
 * test_svc_policy.c - Phase 6 decisions (src/svc/svc_policy.h): where each tool runs, what
 * the service reveals, who may call it, how the proxy judges the server, and the
 * exact-match rule. Also: every registered tool has a routing decision.
 */
#include <string.h>

#include "core/arena.h"
#include "support/check.h"
#include "svc/pipe_proto.h"
#include "svc/svc_policy.h"
#include "tools/tool.h"

static arena A;

static yyjson_val *args(const char *json)
{
    yyjson_doc *d = pipe_parse(&A, (const uint8_t *)json, strlen(json));
    return d != NULL ? yyjson_doc_get_root(d) : NULL;
}

static svc_route route(const char *tool, const char *json)
{
    return svc_route_for(tool, strlen(tool), json != NULL ? args(json) : NULL);
}

static void test_routes(void)
{
    CHECK(route("server_info", NULL) == ROUTE_FRONT_END);
    CHECK(route("startup_items", "{\"include_tasks\":true}") == ROUTE_FRONT_END); /* per-user reads, A5 */
    CHECK(route("top_processes", NULL) == ROUTE_SERVICE);
    CHECK(route("process_detail", "{\"pid\":4}") == ROUTE_SERVICE);
    CHECK(route("history", NULL) == ROUTE_SERVICE_ONLY);
    /* services_overview: arguments only with the user's own rights (A5) */
    CHECK(route("services_overview", NULL) == ROUTE_SERVICE);
    CHECK(route("services_overview", "{}") == ROUTE_SERVICE);
    CHECK(route("services_overview", "{\"include_arguments\":false}") == ROUTE_SERVICE);
    CHECK(route("services_overview", "{\"include_arguments\":true}") == ROUTE_FRONT_END);
    CHECK(route("services_overview", "{\"include_arguments\":1}") == ROUTE_FRONT_END);   /* wrong type: front-end refuses */
    /* null counts as not given, for the route as for the tool that reads the input (Phase 14):
     * such a call is the call without the key, so it goes where that call goes */
    CHECK(route("services_overview", "{\"include_arguments\":null}") == ROUTE_SERVICE);
    CHECK(route("services_overview", "{\"include_arguments\":\"yes\"}") == ROUTE_FRONT_END); /* a wrong type: still */
    CHECK(route("process_detail", "{\"pid\":4,\"include_command_line\":null}") == ROUTE_SERVICE);
    CHECK(svc_service_may_run("process_detail", 14, args("{\"pid\":4,\"include_command_line\":null}")));
    /* process_detail: command lines only with the user's own rights (Phase 9, batch 1 B) */
    CHECK(route("process_detail", "{\"pid\":4,\"include_command_line\":false}") == ROUTE_SERVICE);
    CHECK(route("process_detail", "{\"pid\":4,\"include_command_line\":true}") == ROUTE_FRONT_END);
    CHECK(route("process_detail", "{\"pid\":4,\"include_command_line\":\"yes\"}") == ROUTE_FRONT_END);
    CHECK(route("process_detail", "{\"pid\":4,\"include_arguments\":true}") == ROUTE_SERVICE); /* not its input */
    CHECK(route("services_overview", "{\"include_command_line\":true}") == ROUTE_SERVICE);   /* nor this one's */
    CHECK(!svc_service_may_run("process_detail", 14, args("{\"pid\":4,\"include_command_line\":true}")));
    /* unknown, or a prefix of a real name: never sent to the service */
    CHECK(route("trace_capture", NULL) == ROUTE_FRONT_END);
    CHECK(route("top_process", NULL) == ROUTE_FRONT_END);
    CHECK(svc_route_for("top_processes", 3, NULL) == ROUTE_FRONT_END);
    /* the service applies the same rule again */
    CHECK(svc_service_may_run("history", 7, NULL));
    CHECK(!svc_service_may_run("startup_items", 13, NULL));
    /* Phase 11 (DESIGN D21): the ping tool is the front-end's, whatever its arguments */
    CHECK(route("network_latency", NULL) == ROUTE_FRONT_END);
    CHECK(route("network_latency", "{\"count\":5}") == ROUTE_FRONT_END);
    CHECK(!svc_service_may_run("network_latency", 15, NULL));
    CHECK(!svc_service_may_run("network_latency", 15, args("{\"interface\":\"Wi-Fi\"}")));
    CHECK(!svc_service_may_run("services_overview", 17, args("{\"include_arguments\":true}")));
}

/* A new tool cannot reach the service without a decision: each registered tool must be
 * listed in the routing table (an unlisted one falls to ROUTE_FRONT_END, so this lists the
 * tools that are meant to stay there). */
static void test_every_tool_has_a_route(void)
{
    static const char *const front_end[] = {"server_info", "startup_items", "network_latency"};
    size_t i, k;
    for (i = 0; i < all_tools_count; i++) {
        const char *name = all_tools[i]->name;
        bool listed_front = false;
        for (k = 0; k < sizeof front_end / sizeof front_end[0]; k++) {
            listed_front = listed_front || strcmp(name, front_end[k]) == 0;
        }
        if (!listed_front) {
            CHECK(svc_route_for(name, strlen(name), NULL) != ROUTE_FRONT_END);
            if (svc_route_for(name, strlen(name), NULL) == ROUTE_FRONT_END) {
                (void)fprintf(stderr, "  tool without a route: %s\n", name);
            }
        }
    }
}

static void test_reveal(void)
{
    CHECK(svc_reveal_process(0, 1));  /* services */
    CHECK(svc_reveal_process(1, 1));  /* the caller's own session */
    CHECK(!svc_reveal_process(2, 1)); /* another user's session (fast user switching) */
    CHECK(!svc_reveal_process(1, 2));
}

static void test_caller(void)
{
    svc_caller c = {true, true, SVC_INTEGRITY_MEDIUM, false};
    CHECK(svc_check_caller(&c) == SVC_ACCEPT);
    c.integrity = 0x3000u; /* high: the same user, elevated */
    CHECK(svc_check_caller(&c) == SVC_ACCEPT);
    c.integrity = 0x1000u; /* low */
    CHECK(svc_check_caller(&c) == SVC_REFUSE_LOW_INTEGRITY);
    c.integrity = SVC_INTEGRITY_MEDIUM;
    c.app_container = true;
    CHECK(svc_check_caller(&c) == SVC_REFUSE_APP_CONTAINER);
    c.app_container = false;
    c.user_matches = false;
    CHECK(svc_check_caller(&c) == SVC_REFUSE_OTHER_USER);
    c.impersonated = false; /* nothing else can be trusted then */
    c.user_matches = true;
    CHECK(svc_check_caller(&c) == SVC_REFUSE_ANONYMOUS);
    CHECK(strcmp(svc_refusal_names[SVC_REFUSE_OTHER_USER], "other user") == 0);
}

static void test_server(void)
{
    svc_server_facts f = {true, false, true, 0, true, true};
    CHECK(svc_check_server(&f) == SVC_STATE_RUNNING);
    f.owner_expected = false; /* a squatter that took the name */
    CHECK(svc_check_server(&f) == SVC_STATE_UNVERIFIED_OWNER);
    f.owner_expected = true;
    f.owner_read = false;
    CHECK(svc_check_server(&f) == SVC_STATE_UNVERIFIED_OWNER);
    f.owner_read = true;
    f.session = 1; /* a server in a user's session cannot be the service */
    CHECK(svc_check_server(&f) == SVC_STATE_WRONG_SESSION);
    f.session = 0;
    f.session_read = false;
    CHECK(svc_check_server(&f) == SVC_STATE_WRONG_SESSION);
    f.connected = false;
    CHECK(svc_check_server(&f) == SVC_STATE_ABSENT);
    f.refused = true;
    CHECK(svc_check_server(&f) == SVC_STATE_REFUSED);
    CHECK(strcmp(svc_state_names[SVC_STATE_VERSION_MISMATCH], "version_mismatch") == 0);
}

static void test_identity(void)
{
    svc_identity a = {"0.6.0", 5, "0123456789abcdef", 16};
    svc_identity b = a;
    CHECK(svc_identity_equal(&a, &b));
    b.build_id = "0123456789abcdee"; /* same version, other schemas: two dev builds of 0.6.0 */
    CHECK(!svc_identity_equal(&a, &b));
    b = a;
    b.version = "0.6.1";
    CHECK(!svc_identity_equal(&a, &b));
    b = a;
    b.build_id_len = 15; /* a prefix is not a match */
    CHECK(!svc_identity_equal(&a, &b));
    b = a;
    b.version = NULL;
    b.version_len = 0;
    CHECK(!svc_identity_equal(&a, &b));
}

static void test_sddl(void)
{
    char out[320];
#define SVC "S-1-5-80-1-2-3-4-5"
    CHECK(svc_pipe_sddl(out, sizeof out, "S-1-5-21-1004336348-1177238915-682003330-1001", 0x0012008Bu, SVC, 0x0012019Fu));
    CHECK(strcmp(out, "O:SYG:SYD:P(D;;GA;;;NU)(A;;GA;;;SY)(A;;0x0012019F;;;S-1-5-80-1-2-3-4-5)"
                      "(A;;0x0012008B;;;S-1-5-21-1004336348-1177238915-682003330-1001)S:(ML;;NW;;;ME)") == 0);
    /* only plain SIDs: nothing else can be written into the descriptor */
    CHECK(!svc_pipe_sddl(out, sizeof out, "S-1-5-21-1)(A;;GA;;;WD", 1u, SVC, 1u) && out[0] == '\0');
    CHECK(!svc_pipe_sddl(out, sizeof out, "S-1-5-21-1", 1u, "S-1-5-80)(A;;GA;;;WD", 1u) && out[0] == '\0');
    CHECK(!svc_pipe_sddl(out, sizeof out, "WD", 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, sizeof out, "S-1-5--21", 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, sizeof out, "S-1-5-21-", 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, sizeof out, "S-1-", 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, sizeof out, "s-1-5-18", 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, sizeof out, NULL, 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, sizeof out, "S-1-5-18", 1u, NULL, 1u));
    CHECK(svc_pipe_sddl(out, sizeof out, "S-1-5-18", 1u, SVC, 1u));
    CHECK(!svc_pipe_sddl(out, 60, "S-1-5-18", 1u, SVC, 1u) && out[0] == '\0'); /* too small: nothing half-written */
#undef SVC

    /* the data folder: the service's SID may modify, the user may read, nothing inherited */
    CHECK(svc_data_dir_sddl(out, sizeof out, "S-1-5-80-1-2-3-4-5", "S-1-5-21-1-2-3-1001"));
    CHECK(strcmp(out, "O:BAG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x001301BF;;;S-1-5-80-1-2-3-4-5)"
                      "(A;OICI;FR;;;S-1-5-21-1-2-3-1001)") == 0);
    CHECK(!svc_data_dir_sddl(out, sizeof out, "S-1-5-80-1)(A;;FA;;;WD", "S-1-5-21-1") && out[0] == '\0');
    CHECK(!svc_data_dir_sddl(out, sizeof out, "S-1-5-80-1", "BU"));
    CHECK(!svc_data_dir_sddl(out, 60, "S-1-5-80-1", "S-1-5-21-1"));
    CHECK(svc_plain_sid("S-1-5-18") && !svc_plain_sid("S-1-5-18-") && !svc_plain_sid(""));
}

int main(void)
{
    arena_init(&A, 1024u * 1024u);
    test_sddl();
    test_routes();
    test_every_tool_has_a_route();
    test_reveal();
    test_caller();
    test_server();
    test_identity();
    arena_free(&A);
    return CHECK_DONE();
}
