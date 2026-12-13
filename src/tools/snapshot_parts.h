/*
 * snapshot_parts.h - private to the system_snapshot tool. Shared by system_snapshot.c (the
 * window and the handler), snapshot_sections.c (host, cpu, memory, volumes),
 * snapshot_devices.c (disks, net, gpu: Phase 4) and snapshot_top.c (the top lists). No
 * other file includes it.
 *
 * C note: a function marked `static` is visible only inside its own .c file. Once the
 * sections live in their own files they cannot be static any more, so they are declared
 * here, in a header all three files include: the compiler then checks that each call and
 * the definition agree on the parameters. Non-static names share one namespace in the
 * whole program, hence the `snap_` prefix.
 */
#ifndef WP_TOOLS_SNAPSHOT_PARTS_H
#define WP_TOOLS_SNAPSHOT_PARTS_H

#include "core/disk_counters.h"
#include "core/netif.h"
#include "core/proc_snapshot.h"
#include "core/sys_counters.h"
#include "core/sys_snapshot.h"
#include "tools/envelope.h"
#include "tools/gpu_window.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

/* What the window produced. */
typedef struct snap_sample {
    sys_snapshot sys0, sys1;
    proc_snapshot proc0, proc1;
    wp_status proc_status;      /* WP_OK, or why the top lists are missing */
    wp_status pdh_status;       /* WP_OK, or why every PDH figure is unknown */
    pdh_result pdh[SC_COUNT];
    /* Phase 4: the shared `disks` and `gpu` sets (decision D9) and the interfaces, sampled
     * in the same window. Each has its own status: one failing source never hides another. */
    wp_status disk_status;      /* WP_OK, or why data.disks is empty */
    pdh_result disk[DM_COUNT];
    gpu_window gpu;             /* gpu.summary NULL: no GPU figures (gpu.status says why) */
    wp_status net_status;       /* WP_OK, or why data.net is null */
    netif_list net0, net1;
} snap_sample;

/* snapshot_sections.c: data.host, data.cpu, data.memory, data.volumes. */
wp_status snap_add_host(tool_call *call, envelope *env, tool_ctx *ctx, const sys_snapshot *s);
wp_status snap_add_cpu(tool_call *call, envelope *env, const snap_sample *s, const sys_counters *c);
wp_status snap_add_memory(tool_call *call, envelope *env, const snap_sample *s, const sys_counters *c);
wp_status snap_add_volumes(tool_call *call, envelope *env, tool_ctx *ctx);

/* snapshot_devices.c: data.disks, data.net, data.gpu (Phase 4). */
wp_status snap_add_disks(tool_call *call, envelope *env, const snap_sample *s);
wp_status snap_add_net(tool_call *call, envelope *env, const snap_sample *s);
wp_status snap_add_gpu(tool_call *call, envelope *env, tool_ctx *ctx, const snap_sample *s);

/* snapshot_top.c: data.top. */
wp_status snap_add_top(tool_call *call, envelope *env, const snap_sample *s);

#endif
