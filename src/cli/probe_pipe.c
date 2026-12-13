/*
 * probe_pipe.c - `--probe-pipe [TOOL [key=value ...]]` (debug builds only, like
 * --test-slow-ms): connect to the service as the proxy will, print what the checks found
 * (session, owner, server pid, the service's version and build), and with a TOOL make one
 * call and print its reply. It changes nothing.
 *
 * Measurements it serves (COLLECTOR_NOTES 17, items 5, 6 and 11): the owner and the session
 * read on a client handle; what a tool such as gpu_activity sees from session 0. And Part C:
 * run as another account, it must print "state: refused".
 *
 * Exit codes: 0 connected (and the call answered), 3 the service is not usable (the state
 * says why), 4 the call failed.
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump_args.h"
#include "core/desktop.h"
#include "core/platform.h"
#include "svc/svc_client_win.h"

int probe_pipe(int argc, char **argv);

static void line(const char *s)
{
    (void)platform_write_stdout(s, strlen(s));
    (void)platform_write_stdout("\n", 1);
}

static void print_info(const svc_client_info *i)
{
    char b[256];
    (void)snprintf(b, sizeof b, "state: %s", svc_state_names[i->state]);
    line(b);
    if (i->win_error != 0) {
        (void)snprintf(b, sizeof b, "windows error: %lu", (unsigned long)i->win_error);
        line(b);
    }
    if (!i->facts.connected) return;
    (void)snprintf(b, sizeof b, "server session: %s%lu", i->facts.session_read ? "" : "not read, ",
                   (unsigned long)i->facts.session);
    line(b);
    (void)snprintf(b, sizeof b, "server pid: %s%lu", i->pid_read ? "" : "not read, ", (unsigned long)i->server_pid);
    line(b);
    (void)snprintf(b, sizeof b, "pipe owner: %s",
                   !i->facts.owner_read ? "not read" : i->facts.owner_expected ? "SYSTEM" : "not SYSTEM");
    line(b);
    if (i->service_version[0] != '\0') {
        (void)snprintf(b, sizeof b, "service: %s, build %s", i->service_version, i->service_build_id);
        line(b);
    }
}

static int print_reply(arena *a, const pipe_reply *r)
{
    char b[1200];
    yyjson_alc alc = json_arena_allocator(a);
    size_t len = 0;
    char *json;
    if (r->type == PIPE_REPLY_TOOL_ERROR) {
        (void)snprintf(b, sizeof b, "tool error: %.*s", (int)r->text_len, r->text);
        line(b);
        return 0;
    }
    if (r->type == PIPE_REPLY_ERROR) {
        (void)snprintf(b, sizeof b, "service error: %s", pipe_error_codes[r->code]);
        line(b);
        return 4;
    }
    (void)snprintf(b, sizeof b, "result: via_service %s, elevated %s, %zu degraded entr%s",
                   yyjson_is_true(yyjson_obj_get(r->result, "via_service")) ? "true" : "false",
                   yyjson_is_true(yyjson_obj_get(r->result, "elevated")) ? "true" : "false",
                   yyjson_arr_size(yyjson_obj_get(r->result, "degraded")),
                   yyjson_arr_size(yyjson_obj_get(r->result, "degraded")) == 1 ? "y" : "ies");
    line(b);
    json = yyjson_val_write_opts(r->result, YYJSON_WRITE_PRETTY, &alc, &len, NULL);
    if (json != NULL) {
        (void)platform_write_stdout(json, len);
        (void)platform_write_stdout("\n", 1);
    }
    return 0;
}

int probe_pipe(int argc, char **argv)
{
    arena a;
    HANDLE h;
    svc_client_info info;
    yyjson_val *args = NULL;
    pipe_reply reply;
    pipe_error e;
    int code;

    arena_init(&a, 64u * 1024u * 1024u);
    if (svc_client_open(&a, &h, &info) != SVC_STATE_RUNNING) {
        print_info(&info);
        arena_free(&a);
        return 3;
    }
    print_info(&info);
    if (argc == 0) {
        svc_client_close(h);
        arena_free(&a);
        return 0;
    }
    if (dump_parse_args(argc - 1, argv + 1, &a, &args) != WP_OK) {
        svc_client_close(h);
        arena_free(&a);
        return 2;
    }
    e = svc_client_call(h, &a, 1, argv[0], strlen(argv[0]), args, true, desktop_foreground_pid(), 60000, &reply);
    svc_client_close(h);
    if (e != PIPE_OK) {
        char b[96];
        (void)snprintf(b, sizeof b, "call failed: %s", pipe_error_codes[e]);
        line(b);
        arena_free(&a);
        return 4;
    }
    code = print_reply(&a, &reply);
    arena_free(&a);
    return code;
}
