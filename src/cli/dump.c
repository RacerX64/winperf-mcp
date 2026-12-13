#include "cli/dump.h"

#include <string.h>

#include "cli/dump_ping.h"
#include "core/platform.h"
#include "core/text.h"
#include "version.h"

#define DUMP_ARENA_CAP (256u * 1024u * 1024u) /* snapshots of thousands of threads */

typedef struct collector {
    const char *name;
    wp_status (*run)(dump_ctx *ctx);  /* a pointer to the collector's function */
    const char *const *keys;           /* the arguments it accepts */
    const size_t *key_count;           /* a pointer, because a count defined in another .c
                                        * file is not a compile-time constant here */
} collector;

static const collector collectors[] = {
    {"processes", dump_processes, processes_keys, &processes_key_count},
    {"system", dump_system, system_keys, &system_key_count},
    {"cores", dump_cores, system_keys, &system_key_count}, /* same one argument: window_ms */
    {"events", dump_events, events_keys, &events_key_count},
    {"access", dump_access, access_keys, &access_key_count},
    {"gpu", dump_gpu, system_keys, &system_key_count}, /* window_ms only */
    {"disknet", dump_disknet, system_keys, &system_key_count},
    {"drive", dump_drive, no_keys, &no_key_count},
    {"wmi", dump_wmi, wmi_keys, &wmi_key_count},
    {"startup", dump_startup, no_keys, &no_key_count},
    {"services", dump_services, no_keys, &no_key_count},
    {"sampler", dump_sampler, sampler_keys, &sampler_key_count},
    {"procevents", dump_procevents, procevents_keys, &procevents_key_count},
    {"versions", dump_versions, versions_keys, &versions_key_count},
    {"link", dump_link, no_keys, &no_key_count},
    {"gpuunload", dump_gpuunload, gpuunload_keys, &gpuunload_key_count},
    {"route", dump_route, route_keys, &route_key_count},
    {"nextproc", dump_nextproc, nextproc_keys, &nextproc_key_count},
    {"driver", dump_driver, no_keys, &no_key_count},
    {"ping", dump_ping, ping_keys, &ping_key_count}, /* Phase 11 item 1a: sends ICMP echo */
    {"eventpage", dump_eventpage, eventpage_keys, &eventpage_key_count}, /* Phase 12 item 1: M2 */
    {"boot", dump_boot, boot_keys, &boot_key_count},                     /* Phase 12 item 2: M4 */
    {"masks", dump_masks, masks_keys, &masks_key_count},                 /* Phase 12 item 3: the oracle */
    {"pathmasks", dump_pathmasks, no_keys, &no_key_count},              /* Phase 12a item 2: P1's oracle */
};

/* ---- running a collector -------------------------------------------------------------- */

static int run_collector(const collector *c, int argc, char **argv, wp_log *log, arena *a)
{
    yyjson_alc alc = json_arena_allocator(a);
    dump_ctx ctx;
    char when[PLATFORM_ISO_TIME_CAP];
    uint64_t cpu0 = platform_process_cpu_us();
    uint64_t cost_us;
    wp_status st;
    char *text;
    size_t len = 0;

    memset(&ctx, 0, sizeof ctx);
    ctx.arena = a;
    ctx.log = log;
    st = dump_parse_args(argc, argv, a, &ctx.args);
    if (st != WP_OK) {
        return st == WP_ERR_INVALID ? 2 : 1;
    }
    if (!dump_check_keys(ctx.args, c->keys, *c->key_count)) {
        return 2;
    }
    ctx.doc = yyjson_mut_doc_new(&alc);
    ctx.root = ctx.doc != NULL ? yyjson_mut_obj(ctx.doc) : NULL;
    ctx.clamped = ctx.doc != NULL ? yyjson_mut_arr(ctx.doc) : NULL;
    ctx.degraded = ctx.doc != NULL ? yyjson_mut_arr(ctx.doc) : NULL;
    platform_utc_now_iso(when, sizeof when);
    if (ctx.root == NULL || ctx.clamped == NULL || ctx.degraded == NULL ||
        !yyjson_mut_obj_add_str(ctx.doc, ctx.root, "collector", c->name) ||
        !yyjson_mut_obj_add_str(ctx.doc, ctx.root, "server_version", WP_SERVER_VERSION) ||
        !yyjson_mut_obj_add_strcpy(ctx.doc, ctx.root, "captured_at_utc", when) ||
        !yyjson_mut_obj_add_bool(ctx.doc, ctx.root, "elevated", platform_is_elevated()) ||
        !yyjson_mut_obj_add_uint(ctx.doc, ctx.root, "self_pid", platform_pid())) {
        return 1;
    }
    yyjson_mut_doc_set_root(ctx.doc, ctx.root);

    st = c->run(&ctx);
    if (st == WP_ERR_INVALID) {
        dump_error_line(ctx.error[0] != '\0' ? ctx.error : "invalid arguments", "");
        return 2;
    }
    if (st != WP_OK) {
        log_msg(log, LOG_ERROR, "collector %s failed: %s", c->name, wp_status_name(st));
        return 1;
    }

    /* cost: CPU time this process spent on the whole dump, not wall time (the window is
     * mostly sleeping). */
    cost_us = platform_process_cpu_us() - cpu0;
    if (!yyjson_mut_obj_add_uint(ctx.doc, ctx.root, "cost_ms", (cost_us + 500u) / 1000u) ||
        !yyjson_mut_obj_add_uint(ctx.doc, ctx.root, "cost_us", cost_us) ||
        !yyjson_mut_obj_add_val(ctx.doc, ctx.root, "clamped", ctx.clamped) ||
        !yyjson_mut_obj_add_val(ctx.doc, ctx.root, "degraded", ctx.degraded)) {
        return 1;
    }
    text = yyjson_mut_write_opts(ctx.doc, YYJSON_WRITE_PRETTY_TWO_SPACES, &alc, &len, NULL);
    if (text == NULL) {
        return 1;
    }
    text[len] = '\n'; /* yyjson left room for a terminating zero; we use it for the newline */
    return platform_write_stdout(text, len + 1u) == WP_OK ? 0 : 1;
}

int dump_run(int argc, char **argv, wp_log *log)
{
    size_t i;
    for (i = 0; i < sizeof collectors / sizeof collectors[0]; i++) {
        if (strcmp(argv[0], collectors[i].name) == 0) {
            arena a;
            int code;
            arena_init(&a, DUMP_ARENA_CAP);
            code = run_collector(&collectors[i], argc - 1, argv + 1, log, &a);
            arena_free(&a);
            return code;
        }
    }
    dump_error_line("unknown collector (available: " DUMP_COLLECTOR_NAMES "): ", argv[0]);
    return 2;
}
