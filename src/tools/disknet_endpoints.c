/*
 * disknet_endpoints.c - disk_net_activity's endpoint sections (docs/TOOLS.md section 6).
 *
 * Who this PC talks to is personal, so by default no address leaves the server: each
 * connection carries only the *scope* of its remote address (loopback, private, public,
 * ...) and the remote port. include_addresses adds the addresses. Nothing is ever resolved
 * to a host name (DESIGN.md section 7).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/text.h"
#include "tools/disknet_parts.h"
#include "tools/proc_rows.h"

static int cmp_row(const void *x, const void *y)
{
    const ep_row *a = x, *b = y;
    if (a->pid != b->pid) return a->pid < b->pid ? -1 : 1;
    if (a->proto != b->proto) return a->proto < b->proto ? -1 : 1;
    if (a->remote_port != b->remote_port) return a->remote_port < b->remote_port ? -1 : 1;
    return a->local_port < b->local_port ? -1 : (a->local_port > b->local_port ? 1 : 0);
}

static int cmp_proc(const void *x, const void *y)
{
    const ep_proc *a = x, *b = y;
    uint32_t na = a->tcp + a->udp, nb = b->tcp + b->udp;
    if (na != nb) return na > nb ? -1 : 1;
    return a->pid < b->pid ? -1 : (a->pid > b->pid ? 1 : 0);
}

/* A TCP endpoint with a peer: not listening and not a closed connection waiting out TIME_WAIT. */
static bool connected(const ep_row *r)
{
    return r->proto == EP_TCP && r->state != EP_TCP_LISTEN && r->state != EP_TCP_TIME_WAIT;
}

wp_status ep_summarize(ep_list *l, arena *a, ep_summary *s)
{
    size_t i;
    memset(s, 0, sizeof *s);
    s->procs = arena_alloc(a, (l->count + 1u) * sizeof *s->procs);
    if (s->procs == NULL) {
        return WP_ERR_NOMEM;
    }
    if (l->count > 1u) {
        qsort(l->rows, l->count, sizeof l->rows[0], cmp_row);
    }
    for (i = 0; i < l->count; i++) {
        const ep_row *r = &l->rows[i];
        ep_proc *p;
        bool tcp = r->proto == EP_TCP;
        s->tcp += tcp ? 1u : 0u;
        s->udp += tcp ? 0u : 1u;
        s->listening += tcp && r->state == EP_TCP_LISTEN ? 1u : 0u;
        s->established += tcp && r->state == EP_TCP_ESTABLISHED ? 1u : 0u;
        s->time_wait += tcp && r->state == EP_TCP_TIME_WAIT ? 1u : 0u;
        if (connected(r)) {
            s->scope[ep_address_scope(r->family, r->remote)]++;
        }
        if (r->pid == 0) {
            s->unowned++;
            continue;
        }
        if (s->proc_count == 0 || s->procs[s->proc_count - 1u].pid != r->pid) {
            memset(&s->procs[s->proc_count], 0, sizeof s->procs[0]);
            s->procs[s->proc_count++].pid = r->pid;
        }
        p = &s->procs[s->proc_count - 1u];
        p->tcp += tcp ? 1u : 0u;
        p->udp += tcp ? 0u : 1u;
        p->listening += tcp && r->state == EP_TCP_LISTEN ? 1u : 0u;
        p->established += tcp && r->state == EP_TCP_ESTABLISHED ? 1u : 0u;
        p->remote_public += connected(r) && ep_address_scope(r->family, r->remote) == EP_SCOPE_PUBLIC ? 1u : 0u;
    }
    if (s->proc_count > 1u) {
        qsort(s->procs, s->proc_count, sizeof s->procs[0], cmp_proc);
    }
    return WP_OK;
}

const ep_proc *ep_summary_find(const ep_summary *s, uint32_t pid)
{
    size_t i;
    for (i = 0; i < s->proc_count; i++) {
        if (s->procs[i].pid == pid) {
            return &s->procs[i];
        }
    }
    return NULL;
}

void dn_process_name(const proc_snapshot *snap, uint32_t pid, char *buf, size_t cap)
{
    size_t i;
    buf[0] = '\0';
    for (i = 0; snap != NULL && i < snap->proc_count; i++) {
        if (snap->procs[i].pid == pid) {
            const char *n = snap->procs[i].name;
            (void)text_clean(buf, cap, n, strlen(n), PROC_NAME_MAX - 1u, 0u);
            return;
        }
    }
}

static bool add_name(yyjson_mut_doc *doc, yyjson_mut_val *o, const proc_snapshot *snap, uint32_t pid)
{
    char name[PROC_NAME_MAX];
    dn_process_name(snap, pid, name, sizeof name);
    /* a process that exited after the window has no name: null, not "" */
    return name[0] != '\0' ? yyjson_mut_obj_add_strcpy(doc, o, "name", name) : yyjson_mut_obj_add_null(doc, o, "name");
}

static wp_status add_totals(tool_call *call, envelope *env, const ep_summary *s)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *scopes = yyjson_mut_obj(doc);
    size_t k;
    if (o == NULL || scopes == NULL) return WP_ERR_NOMEM;
    for (k = 0; k < EP_SCOPE_COUNT; k++) {
        if (k != EP_SCOPE_UNSPECIFIED && !yyjson_mut_obj_add_uint(doc, scopes, ep_scope_names[k], s->scope[k])) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_uint(doc, o, "tcp", s->tcp) && yyjson_mut_obj_add_uint(doc, o, "udp", s->udp) &&
                   yyjson_mut_obj_add_uint(doc, o, "listening", s->listening) &&
                   yyjson_mut_obj_add_uint(doc, o, "established", s->established) &&
                   yyjson_mut_obj_add_uint(doc, o, "time_wait", s->time_wait) &&
                   yyjson_mut_obj_add_uint(doc, o, "unowned", s->unowned) &&
                   yyjson_mut_obj_add_uint(doc, o, "processes", s->proc_count) &&
                   yyjson_mut_obj_add_val(doc, o, "connected_by_remote_scope", scopes) &&
                   yyjson_mut_obj_add_val(doc, env->data, "endpoint_totals", o)
               ? WP_OK
               : WP_ERR_NOMEM;
}

static wp_status add_by_process(tool_call *call, envelope *env, const ep_summary *s, const proc_snapshot *snap,
                                uint32_t top_n)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    if (arr == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < s->proc_count && i < top_n; i++) {
        const ep_proc *p = &s->procs[i];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", p->pid) || !add_name(doc, o, snap, p->pid) ||
            !yyjson_mut_obj_add_uint(doc, o, "tcp", p->tcp) || !yyjson_mut_obj_add_uint(doc, o, "udp", p->udp) ||
            !yyjson_mut_obj_add_uint(doc, o, "listening", p->listening) ||
            !yyjson_mut_obj_add_uint(doc, o, "established", p->established) ||
            !yyjson_mut_obj_add_uint(doc, o, "remote_public", p->remote_public) || !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, env->data, "endpoints_by_process", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* One row of the `endpoints` list: a connection, or (merged) every connection with the
 * same key. The key: pid, proto, state, port role and port, remote scope. */
typedef struct ep_item {
    const ep_row *row;      /* the first connection (the only one with include_addresses) */
    uint32_t pid;
    uint8_t state;
    bool inbound;           /* the local port is one this process listens on */
    uint16_t port;          /* the local port if inbound, else the remote port */
    ep_scope scope;
    uint32_t count;
} ep_item;

/* The merge key. Every row in the list is TCP, so proto needs no comparison. */
static int cmp_key(const ep_item *a, const ep_item *b)
{
    if (a->pid != b->pid) return a->pid < b->pid ? -1 : 1;
    if (a->inbound != b->inbound) return a->inbound ? 1 : -1;   /* remote role first */
    if (a->port != b->port) return a->port < b->port ? -1 : 1;
    if (a->state != b->state) return a->state < b->state ? -1 : 1;
    if (a->scope != b->scope) return a->scope < b->scope ? -1 : 1;
    return 0;
}

/* The key, then (rows kept separate) the remote address and port. */
static int cmp_item(const void *x, const void *y)
{
    const ep_item *a = x, *b = y;
    int c = cmp_key(a, b);
    if (c != 0) return c;
    if (a->row->family != b->row->family) return a->row->family < b->row->family ? -1 : 1;
    if ((c = memcmp(a->row->remote, b->row->remote, 16)) != 0) return c < 0 ? -1 : 1;
    return a->row->remote_port < b->row->remote_port ? -1 : (a->row->remote_port > b->row->remote_port ? 1 : 0);
}

/* Largest count first; ties in key order. */
static int cmp_count_item(const void *x, const void *y)
{
    const ep_item *a = x, *b = y;
    if (a->count != b->count) return a->count > b->count ? -1 : 1;
    return cmp_item(x, y);
}

/* Does `pid` listen on TCP `port`? */
static bool listens(const ep_list *l, uint32_t pid, uint16_t port)
{
    size_t i;
    for (i = 0; i < l->count; i++) {
        const ep_row *r = &l->rows[i];
        if (r->pid == pid && r->proto == EP_TCP && r->state == EP_TCP_LISTEN && r->local_port == port) {
            return true;
        }
    }
    return false;
}

static yyjson_mut_val *item_json(yyjson_mut_doc *doc, const ep_item *it, const proc_snapshot *snap, bool addresses)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    const char *state = ep_tcp_state_name(it->state);
    char addr[64];
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", it->pid) || !add_name(doc, o, snap, it->pid) ||
        !yyjson_mut_obj_add_str(doc, o, "proto", "tcp") ||
        !yyjson_mut_obj_add_str(doc, o, "state", state != NULL ? state : "UNKNOWN") ||
        !yyjson_mut_obj_add_str(doc, o, "remote_scope", ep_scope_names[it->scope]) ||
        !yyjson_mut_obj_add_str(doc, o, "port_role", it->inbound ? "local" : "remote") ||
        !yyjson_mut_obj_add_uint(doc, o, "port", it->port) || !yyjson_mut_obj_add_uint(doc, o, "count", it->count)) {
        return NULL;
    }
    if (addresses) {
        ep_format_address(addr, sizeof addr, it->row->family, it->row->local, it->row->local_port);
        if (!yyjson_mut_obj_add_strcpy(doc, o, "local", addr)) return NULL;
        ep_format_address(addr, sizeof addr, it->row->family, it->row->remote, it->row->remote_port);
        if (!yyjson_mut_obj_add_strcpy(doc, o, "remote", addr)) return NULL;
    }
    return o;
}

wp_status dn_add_connection_list(tool_call *call, envelope *env, const ep_list *l, const proc_snapshot *snap,
                                 bool include_addresses, bool one_pid, uint32_t pid, size_t max_rows)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    ep_item *items = arena_alloc(call->arena, (l->count + 1u) * sizeof *items);
    size_t i, n = 0, rows = 0;
    if (arr == NULL || items == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < l->count; i++) {
        const ep_row *r = &l->rows[i];
        ep_scope scope = ep_address_scope(r->family, r->remote);
        ep_item *it;
        if (!connected(r) || r->pid == 0 || scope == EP_SCOPE_LOOPBACK || (one_pid && r->pid != pid)) {
            continue;
        }
        it = &items[n++];
        it->row = r;
        it->pid = r->pid;
        it->state = r->state;
        it->inbound = listens(l, r->pid, r->local_port);
        it->port = it->inbound ? r->local_port : r->remote_port;
        it->scope = scope;
        it->count = 1;
    }
    if (n > 1u) qsort(items, n, sizeof items[0], cmp_item);
    if (!include_addresses) {                      /* merge runs with the same key */
        for (i = 0; i < n; i++) {
            if (rows > 0 && cmp_key(&items[rows - 1u], &items[i]) == 0) {
                items[rows - 1u].count++;
            } else {
                items[rows++] = items[i];
            }
        }
    } else {
        rows = n;
    }
    if (rows > 1u) qsort(items, rows, sizeof items[0], cmp_count_item);
    if (rows > max_rows) {
        env->truncated = true;                     /* endpoint_list_connections has the full count */
        rows = max_rows;
    }
    for (i = 0; i < rows; i++) {
        if (!yyjson_mut_arr_append(arr, item_json(doc, &items[i], snap, include_addresses))) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_val(doc, env->data, "endpoints", arr) &&
                   yyjson_mut_obj_add_uint(doc, env->data, "endpoint_list_connections", n)
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status dn_add_endpoints(tool_call *call, envelope *env, const ep_list *l, const ep_summary *s,
                           const proc_snapshot *snap, uint32_t top_n, bool include_addresses)
{
    static const char *const tables[4] = {
        "GetExtendedTcpTable (IPv4)", "GetExtendedTcpTable (IPv6)",
        "GetExtendedUdpTable (IPv4)", "GetExtendedUdpTable (IPv6)",
    };
    wp_status st;
    size_t k;
    for (k = 0; k < 4u; k++) {
        char reason[112];
        if (l->errors[k] == 0) continue;
        (void)snprintf(reason, sizeof reason, "%s failed (Win32 error %u): endpoint counts are low", tables[k],
                       (unsigned)l->errors[k]);
        if ((st = envelope_degraded(env, call, "endpoint_totals", reason)) != WP_OK) return st;
    }
    if ((st = add_totals(call, env, s)) != WP_OK || (st = add_by_process(call, env, s, snap, top_n)) != WP_OK) {
        return st;
    }
    return dn_add_connection_list(call, env, l, snap, include_addresses, false, 0, DN_ENDPOINT_LIST_MAX);
}
