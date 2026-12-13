/*
 * dump.h - developer mode: `winperf-mcp --dump <collector> [key=value ...]`.
 *
 * Runs one collector once, prints its result as JSON on stdout and exits. No MCP is
 * involved, which makes it the way to check a collector's numbers by hand and from the
 * oracle scripts (tests/oracle/) before those numbers ever reach an MCP tool.
 *
 * Arguments are either key=value pairs (easy to type in PowerShell 5.1, which mangles
 * double quotes passed to programs) or a single JSON object. Values are read as JSON where
 * possible (2000, true, "text") and as plain text otherwise.
 */
#ifndef WP_CLI_DUMP_H
#define WP_CLI_DUMP_H

#include "cli/dump_args.h"
#include "core/gpu_adapters.h"
#include "core/log.h"

#define DUMP_COLLECTOR_NAMES "processes, system, cores, events, access, gpu, disknet, drive, wmi, startup, services, sampler, procevents, versions, link, gpuunload, route, nextproc, driver, ping, eventpage, boot, masks, pathmasks"

/* argv[0] is the collector name, argv[1..argc-1] its arguments. Returns the exit code:
 * 0 success, 1 the collector failed, 2 bad arguments. */
int dump_run(int argc, char **argv, wp_log *log);

/* Collectors (one file each). */
wp_status dump_processes(dump_ctx *ctx);
wp_status dump_system(dump_ctx *ctx);
wp_status dump_cores(dump_ctx *ctx);
wp_status dump_events(dump_ctx *ctx);
wp_status dump_access(dump_ctx *ctx);
wp_status dump_gpu(dump_ctx *ctx);
wp_status dump_disknet(dump_ctx *ctx);
wp_status dump_drive(dump_ctx *ctx);     /* Phase 5 */
wp_status dump_wmi(dump_ctx *ctx);
wp_status dump_startup(dump_ctx *ctx);
wp_status dump_services(dump_ctx *ctx);
wp_status dump_sampler(dump_ctx *ctx);   /* Phase 6: the history sampler's cost */
wp_status dump_procevents(dump_ctx *ctx); /* Phase 7 Step 0: the Kernel-Process ETW session */
wp_status dump_versions(dump_ctx *ctx);   /* Phase 9 item 4: version resources */
wp_status dump_link(dump_ctx *ctx);       /* Phase 9 item 2: link facts and the WLAN queries */
wp_status dump_gpuunload(dump_ctx *ctx);  /* Phase 9 item 3: unloading the GPU vendor library, measured */
wp_status dump_route(dump_ctx *ctx);     /* Phase 10 item 1: default routes and Windows' pick */
wp_status dump_nextproc(dump_ctx *ctx);   /* Phase 10 item 4: watching for the next process, measured */
wp_status dump_driver(dump_ctx *ctx);     /* Phase 10 item 6a: network adapters' drivers, measured */
wp_status dump_ping(dump_ctx *ctx);       /* Phase 11 item 1a: ICMP echo from the front-end, measured */
wp_status dump_masks(dump_ctx *ctx);      /* Phase 12 item 3: the masks over 30 days, counted */
wp_status dump_pathmasks(dump_ctx *ctx);  /* Phase 12a item 2: paths and command lines masked, counted */
wp_status dump_eventpage(dump_ctx *ctx);  /* Phase 12 item 1: one event group in folded pages, measured */
wp_status dump_boot(dump_ctx *ctx);       /* Phase 12 item 2: power-ons from the System log, measured */

/* dump_gpu_vendor.c, parts of --dump gpu: an adapter's PCI location fields; the NVML probe
 * and each adapter's vendor reading (two reads, the second timed). */
bool dump_gpu_location(dump_ctx *ctx, yyjson_mut_val *o, const gpu_adapter *g);
wp_status dump_gpu_vendor(dump_ctx *ctx, const gpu_adapter_list *adapters);

extern const char *const no_keys[]; /* collectors without arguments (dump_drive.c) */
extern const size_t no_key_count;
extern const char *const wmi_keys[];
extern const size_t wmi_key_count;
extern const char *const access_keys[];
extern const size_t access_key_count;
extern const char *const sampler_keys[];
extern const size_t sampler_key_count;
extern const char *const procevents_keys[];
extern const size_t procevents_key_count;
extern const char *const versions_keys[];
extern const size_t versions_key_count;
extern const char *const nextproc_keys[];
extern const size_t nextproc_key_count;
extern const char *const route_keys[];
extern const size_t route_key_count;
extern const char *const gpuunload_keys[];
extern const size_t gpuunload_key_count;
extern const char *const eventpage_keys[];
extern const size_t eventpage_key_count;
extern const char *const boot_keys[];
extern const size_t boot_key_count;
extern const char *const masks_keys[];
extern const size_t masks_key_count;

#endif
