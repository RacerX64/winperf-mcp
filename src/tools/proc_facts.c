/* proc_facts.c - see proc_facts.h. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "core/privacy_text.h"
#include "core/text.h"
#include "tools/proc_facts.h"
#include "tools/tool_ctx.h"

#define WIN32_ACCESS_DENIED 5u
#define WIN32_GEN_FAILURE 31u

bool proc_facts_add_text(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *src,
                             size_t max_chars, unsigned flags, arena *a)
{
    char *buf;
    size_t cap;
    if (src == NULL) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    cap = max_chars * 4u + 1u;
    buf = arena_alloc(a, cap);
    if (buf == NULL) {
        return false;
    }
    (void)text_clean(buf, cap, src, strlen(src), max_chars, flags);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

void tool_pc_names(const tool_call *call, ev_names *out)
{
    memset(out, 0, sizeof *out);
    if (call != NULL && call->ctx != NULL && call->ctx->ops != NULL && call->ctx->ops->pc_names != NULL) {
        call->ctx->ops->pc_names(out);
    }
}

bool proc_facts_add_shown(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *raw,
                          size_t max_chars, unsigned flags, arena *a, const ev_names *names, bool *cut)
{
    const char *shown;
    if (cut != NULL) *cut = false;
    if (raw == NULL) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    shown = privacy_shown(a, raw, strlen(raw), max_chars, flags, names, NULL, cut);
    return shown != NULL && yyjson_mut_obj_add_strcpy(doc, o, key, shown);
}

/* ---- handle-based facts -------------------------------------------------------------- */

/* Why the limited open failed, for every field that needs it. */
void proc_facts_open_reason(const proc_info *pi, uint32_t pid, char *buf, size_t cap)
{
    if (pid == 0) {
        (void)snprintf(buf, cap, "System Idle Process: no process object to open (Win32 error %u)",
                       (unsigned)pi->open_error);
    } else if (!pi->same_process && pi->open_error == 0) {
        (void)snprintf(buf, cap, "the process exited and its pid was reused before it could be opened");
    } else if (pi->open_error == PI_OPEN_WITHHELD) {
        (void)snprintf(buf, cap, "%s", "belongs to another user's session; not revealed by the service (DESIGN.md D16)");
    } else if (pi->open_error == WIN32_ACCESS_DENIED) {
        (void)snprintf(buf, cap,
                       "OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) refused: access denied (Win32 error 5); "
                       "services and other users' processes need the server to run elevated");
    } else {
        (void)snprintf(buf, cap, "OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) failed (Win32 error %u)",
                       (unsigned)pi->open_error);
    }
}

static wp_status field_degraded(envelope *env, tool_call *call, const char *field, const char *call_name,
                                uint32_t error)
{
    char reason[160];
    if (error == WIN32_ACCESS_DENIED) {
        (void)snprintf(reason, sizeof reason, "%s refused: access denied (Win32 error 5)", call_name);
    } else {
        (void)snprintf(reason, sizeof reason, "%s failed (Win32 error %u)", call_name, (unsigned)error);
    }
    return envelope_degraded(env, call, field, reason);
}

wp_status proc_facts_add(tool_call *call, envelope *env, const proc_info *pi, uint32_t pid)
{
    static const char *const fields[] = {"image_path", "package", "priority_class", "affinity_mask", "eco_qos"};
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o = env->data;
    char buf[64];
    wp_status st;
    size_t i;

    if (pi->open_error != 0 || !pi->same_process) {
        char reason[200];
        proc_facts_open_reason(pi, pid, reason, sizeof reason);
        for (i = 0; i < sizeof fields / sizeof fields[0]; i++) {
            if (!yyjson_mut_obj_add_null(doc, o, fields[i])) {
                return WP_ERR_NOMEM;
            }
            if ((st = envelope_degraded(env, call, fields[i], reason)) != WP_OK) {
                return st;
            }
        }
        return WP_OK;
    }

    /* image_path, masked (Phase 12a, P1); pi->image_path itself stays whole for the version read */
    {
        ev_names names;
        const char *src = pi->image_path_raw != NULL ? pi->image_path_raw : pi->image_path;
        tool_pc_names(call, &names);
        if (!proc_facts_add_shown(doc, o, "image_path", pi->image.ok ? src : NULL, PI_PATH_MAX_CHARS,
                                  TEXT_KEEP_SPACES, call->arena, &names, NULL)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!pi->image.ok) {
        /* Measured (COLLECTOR_NOTES section 7): System, Registry, Memory Compression, Secure
         * System and vmmem open, but have no image file, and the call fails with error 31. */
        st = pi->image.error == WIN32_GEN_FAILURE
                 ? envelope_degraded(env, call, "image_path",
                                     "no image file: a minimal process (QueryFullProcessImageNameW, Win32 error 31)")
                 : field_degraded(env, call, "image_path", "QueryFullProcessImageNameW", pi->image.error);
        if (st != WP_OK) {
            return st;
        }
    }
    /* package: null for "not a packaged app" too (no degraded entry then) */
    if (!proc_facts_add_text(doc, o, "package", pi->package.ok && pi->packaged ? pi->package_full_name : NULL,
                          PI_PACKAGE_MAX_CHARS, 0u, call->arena)) {
        return WP_ERR_NOMEM;
    }
    if (!pi->package.ok &&
        (st = field_degraded(env, call, "package", "GetPackageFullName", pi->package.error)) != WP_OK) {
        return st;
    }
    /* priority_class */
    if (pi->priority.ok) {
        const char *n = pi_priority_name(pi->priority_class);
        if (n == NULL) {
            (void)snprintf(buf, sizeof buf, "code 0x%" PRIX32, pi->priority_class);
            n = buf;
        }
        if (!yyjson_mut_obj_add_strcpy(doc, o, "priority_class", n)) {
            return WP_ERR_NOMEM;
        }
    } else {
        if (!yyjson_mut_obj_add_null(doc, o, "priority_class")) {
            return WP_ERR_NOMEM;
        }
        if ((st = field_degraded(env, call, "priority_class", "GetPriorityClass", pi->priority.error)) != WP_OK) {
            return st;
        }
    }
    /* affinity_mask: hex, because it is a bit set */
    if (pi->affinity.ok) {
        (void)snprintf(buf, sizeof buf, "0x%" PRIX64, pi->affinity_mask);
        if (!yyjson_mut_obj_add_strcpy(doc, o, "affinity_mask", buf)) {
            return WP_ERR_NOMEM;
        }
    } else {
        if (!yyjson_mut_obj_add_null(doc, o, "affinity_mask")) {
            return WP_ERR_NOMEM;
        }
        if ((st = field_degraded(env, call, "affinity_mask", "GetProcessAffinityMask", pi->affinity.error)) != WP_OK) {
            return st;
        }
    }
    /* eco_qos: EXECUTION_SPEED (0x1) set in both masks = the process asked for EcoQoS
     * (COLLECTOR_NOTES section 7, "Power throttling, read back"). */
    if (pi->power.ok) {
        bool eco = (pi->power_control_mask & 0x1u) != 0 && (pi->power_state_mask & 0x1u) != 0;
        if (!yyjson_mut_obj_add_bool(doc, o, "eco_qos", eco)) {
            return WP_ERR_NOMEM;
        }
    } else {
        if (!yyjson_mut_obj_add_null(doc, o, "eco_qos")) {
            return WP_ERR_NOMEM;
        }
        if ((st = field_degraded(env, call, "eco_qos", "GetProcessInformation(ProcessPowerThrottling)",
                                 pi->power.error)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

