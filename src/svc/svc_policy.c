/*
 * svc_policy.c - Phase 6 decisions (svc_policy.h). Pure. Tests: tests/test_svc_policy.c.
 */
#include "svc/svc_policy.h"

#include <stdio.h>
#include <string.h>

/* Every registered tool must have a row: tests/test_svc_policy.c checks the table against
 * the tool registry, so a new tool cannot reach the service without a decision. */
typedef struct route_row {
    const char *tool;
    svc_route route;
} route_row;

static const route_row routes[] = {
    {"server_info", ROUTE_FRONT_END},       /* answered by the front-end, with a service block */
    {"startup_items", ROUTE_FRONT_END},     /* HKCU, the user's Startup folder, the user's tasks */
    {"system_snapshot", ROUTE_SERVICE},
    {"top_processes", ROUTE_SERVICE},
    {"find_processes", ROUTE_SERVICE},  /* Phase 10 item 2: one snapshot, no process opened */
    {"process_detail", ROUTE_SERVICE},      /* but not with include_command_line: below */
    {"cpu_core_activity", ROUTE_SERVICE},
    {"gpu_activity", ROUTE_SERVICE},        /* to confirm: DXGI in session 0 (COLLECTOR_NOTES 17.11) */
    {"disk_net_activity", ROUTE_SERVICE},
    {"recent_events", ROUTE_SERVICE},
    {"services_overview", ROUTE_SERVICE},   /* but not with include_arguments: below */
    {"drive_health", ROUTE_SERVICE},
    {"wmi_activity", ROUTE_SERVICE},
    {"history", ROUTE_SERVICE_ONLY},
    /* Phase 11 (DESIGN D21): sent by the front-end with the user's own rights, never by the
     * service, which refuses it if asked (svc_service_may_run) and never has its flag. */
    {"network_latency", ROUTE_FRONT_END},
};

/* Inputs that read with the user's own rights: any value but absent, null or false sends the
 * call to the front-end (a wrong type goes there too, to be refused by the tool). D16. Null
 * counts as absent, as it does for the tool that reads the input (tools/args.h, Phase 14):
 * the route and the tool must mean the same by "given". */
typedef struct own_rights_input {
    const char *tool;
    const char *input;
} own_rights_input;

static const own_rights_input own_rights[] = {
    {"services_overview", "include_arguments"},       /* Phase 6, A5 */
    {"process_detail", "include_command_line"},       /* Phase 9, Issue #4: owner, batch 1 B */
};

static bool name_is(const char *name, const char *tool, size_t tool_len)
{
    return strlen(name) == tool_len && memcmp(name, tool, tool_len) == 0;
}

svc_route svc_route_for(const char *tool, size_t tool_len, yyjson_val *args)
{
    size_t i;
    for (i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        if (name_is(routes[i].tool, tool, tool_len)) {
            size_t k;
            for (k = 0; k < sizeof own_rights / sizeof own_rights[0]; k++) {
                if (name_is(own_rights[k].tool, tool, tool_len)) {
                    yyjson_val *a = yyjson_obj_get(args, own_rights[k].input);
                    if (a != NULL && !yyjson_is_null(a) && !yyjson_is_false(a)) {
                        return ROUTE_FRONT_END; /* true, or a wrong type the front-end will refuse */
                    }
                }
            }
            return routes[i].route;
        }
    }
    return ROUTE_FRONT_END;
}

bool svc_service_may_run(const char *tool, size_t tool_len, yyjson_val *args)
{
    return svc_route_for(tool, tool_len, args) != ROUTE_FRONT_END;
}

bool svc_reveal_process(uint32_t process_session, uint32_t caller_session)
{
    return process_session == 0u || process_session == caller_session;
}

const char *const svc_refusal_names[SVC_REFUSAL_COUNT] = {
    "accepted", "anonymous", "other user", "below medium integrity", "app container",
};

svc_refusal svc_check_caller(const svc_caller *c)
{
    if (!c->impersonated) return SVC_REFUSE_ANONYMOUS;
    if (!c->user_matches) return SVC_REFUSE_OTHER_USER;
    if (c->app_container) return SVC_REFUSE_APP_CONTAINER;
    if (c->integrity < SVC_INTEGRITY_MEDIUM) return SVC_REFUSE_LOW_INTEGRITY;
    return SVC_ACCEPT;
}

const char *const svc_state_names[SVC_STATE_COUNT] = {
    "running", "absent", "refused", "wrong_session", "unverified_owner", "version_mismatch", "broken",
};

svc_state svc_check_server(const svc_server_facts *f)
{
    if (!f->connected) return f->refused ? SVC_STATE_REFUSED : SVC_STATE_ABSENT;
    if (!f->session_read || f->session != 0u) return SVC_STATE_WRONG_SESSION;
    if (!f->owner_read || !f->owner_expected) return SVC_STATE_UNVERIFIED_OWNER;
    return SVC_STATE_RUNNING;
}

bool svc_plain_sid(const char *s)
{
    size_t i, n = strlen(s);
    if (n < 5 || n > 184 || memcmp(s, "S-1-", 4) != 0) return false;
    for (i = 4; i < n; i++) {
        char c = s[i];
        if (c == '-') {
            if (s[i - 1] == '-' || i + 1 == n) return false;
        } else if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

bool svc_pipe_sddl(char *out, size_t cap, const char *user_sid, uint32_t user_mask, const char *service_sid,
                   uint32_t service_mask)
{
    int n;
    if (cap == 0) return false;
    out[0] = '\0';
    if (user_sid == NULL || service_sid == NULL || !svc_plain_sid(user_sid) || !svc_plain_sid(service_sid)) return false;
    n = snprintf(out, cap, "O:SYG:SYD:P(D;;GA;;;NU)(A;;GA;;;SY)(A;;0x%08X;;;%s)(A;;0x%08X;;;%s)S:(ML;;NW;;;ME)",
                 (unsigned)service_mask, service_sid, (unsigned)user_mask, user_sid);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return false;
    }
    return true;
}

bool svc_data_dir_sddl(char *out, size_t cap, const char *service_sid, const char *user_sid)
{
    int n;
    if (cap == 0) return false;
    out[0] = '\0';
    if (service_sid == NULL || user_sid == NULL || !svc_plain_sid(service_sid) || !svc_plain_sid(user_sid)) return false;
    /* 0x001301BF: modify = FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE
     * (delete is what the log's rotation, a rename over service.log.1, needs) */
    n = snprintf(out, cap, "O:BAG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x001301BF;;;%s)(A;OICI;FR;;;%s)", service_sid,
                 user_sid);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return false;
    }
    return true;
}

static bool same(const char *a, size_t al, const char *b, size_t bl)
{
    return a != NULL && b != NULL && al != 0 && al == bl && memcmp(a, b, al) == 0;
}

bool svc_identity_equal(const svc_identity *a, const svc_identity *b)
{
    return same(a->version, a->version_len, b->version, b->version_len) &&
           same(a->build_id, a->build_id_len, b->build_id, b->build_id_len);
}
