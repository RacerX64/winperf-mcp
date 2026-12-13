/*
 * test_disk_net_activity.c - the disk_net_activity tool on fake collectors: disks (busy
 * clamped, _Total rates only), processes by I/O with their endpoint counts, physical
 * interfaces only (a filter row and a tunnel left out), endpoint totals with TIME_WAIT
 * rows of pid 0 kept out of the process list, the connection list without addresses
 * merged by process, state, port role and port, and scope unless addresses are asked
 * for, the 50-row cap, failures of each source, inputs, and the slot opened
 * before the window's first sample.
 */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/disk_counters.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_disk_net_activity;

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull

/* ---- fixtures ------------------------------------------------------------------------------ */

static pdh_result results[DM_COUNT];
static pdh_item items[DM_COUNT][3]; /* static: 176 bytes each (C6262) */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[8];
    proc_thread threads[8];
} snap;
static snap before, after;

static netif_row nets0[4], nets1[4];
static ep_row eps[64];

static void proc(snap *f, uint32_t pid, const char *name, uint64_t rd, uint64_t wr)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *t = &f->threads[f->s.thread_count++];
    p->pid = pid; p->create_time_100ns = T0 - 1000u * SECOND;
    p->first_thread = f->s.thread_count - 1u; p->thread_count = 1;
    p->io_read_bytes = rd; p->io_write_bytes = wr;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    t->tid = pid + 1u; t->create_time_100ns = p->create_time_100ns; t->state = 5;
}

static void snaps(void)
{
    snap *f[2] = {&before, &after};
    size_t i;
    for (i = 0; i < 2; i++) {
        memset(f[i], 0, sizeof *f[i]);
        f[i]->s.qpc = 100u * SECOND + i * 3u * SECOND; /* a 3 s window */
        f[i]->s.qpc_frequency = FREQ; f[i]->s.system_time_100ns = T0 + i * 3u * SECOND;
        f[i]->s.logical_processors = 4; f[i]->s.procs = f[i]->procs; f[i]->s.threads = f[i]->threads;
        proc(f[i], 0, "System Idle Process", 0, 0);
        proc(f[i], 100, "chrome.exe", i * 3000000u, 0);   /* 1 MB/s read */
        proc(f[i], 200, "svc.exe", 0, i * 300000u);       /* 100 kB/s written */
    }
    fake.snaps[0] = &before.s; fake.snaps[1] = &after.s; fake.snap_count = 2;
}

static void disk_item(disk_metric m, size_t i, const char *inst, double v)
{
    pdh_item *it = &items[m][i];
    (void)snprintf(it->instance, sizeof it->instance, "%s", inst);
    it->value = v;
    it->valid = true;
    results[m].count = i + 1u > results[m].count ? i + 1u : results[m].count;
}

static void disks(void)
{
    size_t m;
    memset(results, 0, sizeof results);
    memset(items, 0, sizeof items);
    for (m = 0; m < DM_COUNT; m++) {
        results[m].ok = true; results[m].path = disk_counter_paths[m]; results[m].items = items[m];
        disk_item((disk_metric)m, 0, "0 C:", 0.0);
        disk_item((disk_metric)m, 1, "1 D:", 0.012);   /* 12 ms */
        disk_item((disk_metric)m, 2, "_Total", 5.0);
    }
    items[DM_IDLE_PCT][0].value = 100.01;  /* idle disk: a little over 100 */
    items[DM_IDLE_PCT][1].value = 60.0;    /* D: 40% busy */
    items[DM_IDLE_PCT][2].value = 80.0;    /* _Total averages: not reported */
    items[DM_READ_BYTES][2].value = 5000000.0;
    fake.pdh_results = results;
}

static netif_row *net(netif_row *rows, size_t i, uint64_t luid, const char *alias, bool hw, bool filter, bool conn,
                      uint64_t in)
{
    netif_row *r = &rows[i];
    memset(r, 0, sizeof *r);
    r->luid = luid;
    (void)snprintf(r->alias, sizeof r->alias, "%s", alias);
    (void)snprintf(r->description, sizeof r->description, "%s adapter", alias);
    r->hardware = hw; r->filter = filter; r->connector = conn;
    r->oper_status = 1; r->rx_link_bps = r->tx_link_bps = 1000000000u;
    r->in_octets = in;
    return r;
}

static void nets(void)
{
    size_t i;
    for (i = 0; i < 2; i++) {
        netif_row *rows = i == 0 ? nets0 : nets1;
        uint64_t in = i * 30000000u; /* 10 MB/s over 3 s: 80 Mbit/s = 8% of 1 Gbit/s */
        netif_row *wifi;
        (void)net(rows, 0, 1, "Ethernet", true, false, true, in);
        (void)net(rows, 1, 2, "Ethernet-QoS Packet Scheduler-0000", false, true, false, in); /* filter row */
        (void)net(rows, 2, 3, "Tunnel", true, false, false, in);
        wifi = net(rows, 3, 4, "Wi-Fi", true, false, true, 0);
        wifi->oper_status = 2;
        wifi->rx_link_bps = wifi->tx_link_bps = 0;
        fake.netifs[i].rows = rows; fake.netifs[i].count = 4;
        fake.netifs[i].steady_us = 5000000u + i * 3000000u;
    }
    fake.netif_count = 2;
}

static size_t ep_n;
static ep_row *ep(uint32_t pid, uint8_t proto, uint8_t state, int a, int b, int c, int d, uint16_t rport)
{
    ep_row *r = &eps[ep_n++];
    memset(r, 0, sizeof *r);
    r->pid = pid; r->proto = proto; r->family = 4; r->state = state;
    r->local[0] = 192; r->local[1] = 168; r->local[2] = 1; r->local[3] = 5;
    r->local_port = (uint16_t)(50000u + ep_n);
    r->remote[0] = (uint8_t)a; r->remote[1] = (uint8_t)b; r->remote[2] = (uint8_t)c; r->remote[3] = (uint8_t)d;
    r->remote_port = rport;
    return r;
}

static void endpoints(void)
{
    ep_n = 0;
    ep(100, EP_TCP, EP_TCP_ESTABLISHED, 192, 168, 1, 10, 8009);   /* chrome: the LAN */
    ep(100, EP_TCP, EP_TCP_ESTABLISHED, 203, 0, 113, 9, 443);     /* chrome: the internet, twice */
    ep(100, EP_TCP, EP_TCP_ESTABLISHED, 203, 0, 113, 10, 443);
    ep(100, EP_TCP, EP_TCP_ESTABLISHED, 127, 0, 0, 1, 9222);      /* chrome: itself */
    ep(100, EP_TCP, 3, 198, 51, 100, 20, 443);                     /* chrome: SYN_SENT, half-open */
    ep(100, EP_UDP, 0, 0, 0, 0, 0, 0);
    ep(200, EP_TCP, EP_TCP_LISTEN, 0, 0, 0, 0, 0)->local_port = 80;   /* svc serves port 80 ... */
    ep(200, EP_TCP, EP_TCP_ESTABLISHED, 192, 168, 1, 20, 51000)->local_port = 80; /* ... to the LAN */
    ep(200, EP_TCP, EP_TCP_ESTABLISHED, 192, 168, 1, 20, 51001)->local_port = 80;
    ep(0, EP_TCP, EP_TCP_TIME_WAIT, 203, 0, 113, 9, 443);        /* closed: no owner */
    ep(0, EP_TCP, EP_TCP_TIME_WAIT, 203, 0, 113, 9, 443);
    ep(300, EP_TCP, EP_TCP_ESTABLISHED, 198, 51, 100, 7, 443);    /* exited after the window */
    fake.endpoints.rows = eps;
    fake.endpoints.count = ep_n;
}

static void setup(void)
{
    fake_reset(); snaps(); disks(); nets(); endpoints();
}

/* ---- calling the tool ---------------------------------------------------------------------- */

typedef struct run { arena a; tool_call call; wp_status st; } run;

static wp_log the_log;
static tool_ctx the_ctx;

static void call_tool(run *x, const char *json_args)
{
    yyjson_alc alc; yyjson_doc *d;
    log_init(&the_log, LOG_ERROR); the_log.to_stderr = 0;
    tool_ctx_init(&the_ctx, &collector_ops_fake, &the_log);
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a; x->call.doc = yyjson_mut_doc_new(&alc); x->call.args = yyjson_doc_get_root(d);
    x->call.log = &the_log; x->call.ctx = &the_ctx;
    x->st = tool_disk_net_activity.handler(&x->call);
}

static void done(run *x) { tool_ctx_close(&the_ctx); arena_free(&x->a); }

/* Small readers for the result. */
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static yyjson_mut_val *get(yyjson_mut_val *o, const char *key) { return yyjson_mut_obj_get(o, key); }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static yyjson_mut_val *row(run *x, const char *list, size_t i) { return yyjson_mut_arr_get(get(data(x), list), i); }
static double num(yyjson_mut_val *v) { return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v); }
static bool near(double a, double b) { return fabs(a - b) < 1e-6; }
static bool str(yyjson_mut_val *v, const char *s) { return v != NULL && yyjson_mut_equals_str(v, s); }

static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f; size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) {
                return yyjson_mut_get_str(get(e, "reason"));
            }
        }
    }
    return NULL;
}

/* ---- tests ----------------------------------------------------------------------------------- */

static void test_full(void)
{
    run x;
    yyjson_mut_val *d, *t, *s, *r;
    setup();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    d = data(&x);
    /* the slot opens before the window's first sample of any kind */
    CHECK(fake_first_call('O') < fake_first_call('C') && fake_first_call('O') < fake_first_call('N') &&
          fake_first_call('O') < fake_first_call('P') && fake_first_call('C') < fake_first_call('Z'));
    CHECK(fake_first_call('E') > fake_first_call('Z'));                      /* endpoints after the window */
    CHECK(num(get(x.call.structured, "window_ms_actual")) == 3000.0);

    /* disks: _Total is not a row; busy clamped at 0; seconds to milliseconds */
    CHECK(yyjson_mut_arr_size(get(d, "disks")) == 2);
    CHECK(str(get(row(&x, "disks", 0), "name"), "0 C:") && num(get(row(&x, "disks", 0), "busy_pct")) == 0.0);
    CHECK(near(num(get(row(&x, "disks", 1), "latency_ms")), 12.0) && near(num(get(row(&x, "disks", 1), "busy_pct")), 40.0));
    CHECK(num(get(get(d, "disk_total"), "read_bytes_per_s")) == 5000000.0 && get(get(d, "disk_total"), "busy_pct") == NULL);

    /* processes by I/O, with their endpoint counts */
    CHECK(str(get(row(&x, "processes", 0), "name"), "chrome.exe"));
    CHECK(near(num(get(row(&x, "processes", 0), "read_bytes_per_s")), 1000000.0));
    CHECK(num(get(row(&x, "processes", 0), "endpoint_count")) == 6.0);
    CHECK(str(get(row(&x, "processes", 1), "name"), "svc.exe") && num(get(row(&x, "processes", 1), "endpoint_count")) == 3.0);
    CHECK(near(num(get(row(&x, "processes", 1), "write_bytes_per_s")), 100000.0));

    /* physical interfaces only: the filter row and the tunnel are left out */
    CHECK(yyjson_mut_arr_size(get(d, "interfaces")) == 2 && num(get(d, "other_interface_count")) == 2.0);
    r = row(&x, "interfaces", 0);
    CHECK(str(get(r, "name"), "Ethernet") && yyjson_mut_get_bool(get(r, "connected")));
    CHECK(near(num(get(r, "rx_bytes_per_s")), 10000000.0) && near(num(get(r, "utilization_pct")), 8.0));
    r = row(&x, "interfaces", 1);
    CHECK(str(get(r, "name"), "Wi-Fi") && !yyjson_mut_get_bool(get(r, "connected")));
    CHECK(yyjson_mut_is_null(get(r, "utilization_pct")) && yyjson_mut_is_null(get(r, "link_rx_bits_per_s")) &&
          yyjson_mut_is_null(get(r, "link_tx_bits_per_s")));

    /* endpoint totals: pid 0's TIME_WAIT rows are counted but owned by no process */
    t = get(d, "endpoint_totals");
    CHECK(num(get(t, "tcp")) == 11.0 && num(get(t, "udp")) == 1.0 && num(get(t, "listening")) == 1.0);
    CHECK(num(get(t, "established")) == 7.0 && num(get(t, "time_wait")) == 2.0 && num(get(t, "unowned")) == 2.0);
    CHECK(num(get(t, "processes")) == 3.0);
    s = get(t, "connected_by_remote_scope");
    CHECK(num(get(s, "public")) == 4.0 && num(get(s, "private")) == 3.0 && num(get(s, "loopback")) == 1.0);
    CHECK(get(s, "unspecified") == NULL);
    CHECK(yyjson_mut_arr_size(get(d, "endpoints_by_process")) == 3);
    r = row(&x, "endpoints_by_process", 0);
    CHECK(num(get(r, "pid")) == 100.0 && num(get(r, "tcp")) == 5.0 && num(get(r, "remote_public")) == 3.0);
    CHECK(num(get(row(&x, "endpoints_by_process", 1), "pid")) == 200.0);
    CHECK(yyjson_mut_is_null(get(row(&x, "endpoints_by_process", 2), "name")));         /* pid 300 exited */

    /* the list: merged by key, largest count first, loopback left out, no addresses */
    CHECK(yyjson_mut_arr_size(get(d, "endpoints")) == 5 && num(get(d, "endpoint_list_connections")) == 7.0);
    r = row(&x, "endpoints", 0);                  /* chrome's two connections to public:443 */
    CHECK(num(get(r, "pid")) == 100.0 && str(get(r, "state"), "ESTABLISHED") && num(get(r, "count")) == 2.0);
    CHECK(str(get(r, "remote_scope"), "public") && str(get(r, "port_role"), "remote") && num(get(r, "port")) == 443.0);
    CHECK(get(r, "remote") == NULL && get(r, "local") == NULL);
    r = row(&x, "endpoints", 1);                  /* two LAN clients of svc's port 80 */
    CHECK(num(get(r, "pid")) == 200.0 && str(get(r, "port_role"), "local") && num(get(r, "port")) == 80.0);
    CHECK(num(get(r, "count")) == 2.0 && str(get(r, "remote_scope"), "private"));
    r = row(&x, "endpoints", 2);                  /* half-open: its own row, not merged with ESTABLISHED */
    CHECK(str(get(r, "state"), "SYN_SENT") && num(get(r, "port")) == 443.0 && num(get(r, "count")) == 1.0);
    CHECK(num(get(row(&x, "endpoints", 3), "port")) == 8009.0 && num(get(row(&x, "endpoints", 4), "pid")) == 300.0);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 0);
    done(&x);
}

static void test_addresses(void)
{
    run x;
    setup(); call_tool(&x, "{\"include_addresses\": true, \"window_seconds\": 1}");
    CHECK(ok_result(&x));
    /* one row per connection, each count 1 */
    CHECK(yyjson_mut_arr_size(get(data(&x), "endpoints")) == 7);
    CHECK(str(get(row(&x, "endpoints", 0), "remote"), "198.51.100.20:443"));      /* SYN_SENT sorts first */
    CHECK(str(get(row(&x, "endpoints", 1), "remote"), "203.0.113.9:443") && num(get(row(&x, "endpoints", 1), "count")) == 1.0);
    CHECK(str(get(row(&x, "endpoints", 2), "remote"), "203.0.113.10:443"));
    CHECK(str(get(row(&x, "endpoints", 3), "remote"), "192.168.1.10:8009"));
    CHECK(str(get(row(&x, "endpoints", 4), "local"), "192.168.1.5:80") && str(get(row(&x, "endpoints", 4), "port_role"), "local"));
    CHECK(fake.slept_ms == 1000u);
    done(&x);
}

static void test_no_endpoints(void)
{
    run x;
    setup(); call_tool(&x, "{\"include_endpoints\": false}");
    CHECK(ok_result(&x) && fake.endpoints_calls == 0);
    CHECK(yyjson_mut_is_null(get(data(&x), "endpoint_totals")) && yyjson_mut_is_null(get(data(&x), "endpoints")));
    CHECK(yyjson_mut_is_null(get(row(&x, "processes", 0), "endpoint_count")));
    done(&x);
}

/* A fresh fixture with 60 established connections from chrome to public addresses: to
 * one port (one merge key) or to 60 different ports (60 keys). */
static void sixty(bool distinct_ports)
{
    size_t i;
    setup();
    ep_n = 0;
    for (i = 0; i < 60; i++) {
        ep(100, EP_TCP, EP_TCP_ESTABLISHED, 203, 0, 113, (int)i, (uint16_t)(distinct_ports ? 1000u + i : 443u));
    }
    fake.endpoints.count = ep_n;
}

static void test_list_cap(void)
{
    run x;
    sixty(false);
    call_tool(&x, "{}");                          /* one key: one row, nothing cut */
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "endpoints")) == 1);
    CHECK(num(get(row(&x, "endpoints", 0), "count")) == 60.0 && !yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);
    sixty(false);
    call_tool(&x, "{\"include_addresses\": true}"); /* one row each: cut at 50 */
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "endpoints")) == 50);
    CHECK(yyjson_mut_get_bool(get(x.call.structured, "truncated")) && num(get(data(&x), "endpoint_list_connections")) == 60.0);
    done(&x);
    sixty(true);
    call_tool(&x, "{}");                          /* 60 keys: cut at 50 */
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "endpoints")) == 50);
    CHECK(yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);
}

static void test_failures(void)
{
    run x;
    const char *why;
    setup();
    fake.endpoints.errors[1] = 5;      /* the IPv6 TCP table refused */
    fake.netif_count = 0;              /* GetIfTable2 fails */
    fake.fail_open = true;             /* no disk counters */
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    why = degraded_for(&x, "endpoint_totals");
    CHECK(why != NULL && strstr(why, "IPv6") != NULL && strstr(why, "error 5") != NULL);
    why = degraded_for(&x, "interfaces");
    CHECK(why != NULL && strstr(why, "error 50") != NULL);
    CHECK(yyjson_mut_arr_size(get(data(&x), "interfaces")) == 0);
    CHECK(degraded_for(&x, "disks") != NULL && yyjson_mut_arr_size(get(data(&x), "disks")) == 0);
    CHECK(yyjson_mut_is_null(get(data(&x), "disk_total")));
    CHECK(get(data(&x), "processes") != NULL);  /* the rest still works */
    done(&x);

    setup();
    results[DM_QUEUE].ok = false;      /* one counter refused */
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && degraded_for(&x, "disks.queue") != NULL);
    CHECK(yyjson_mut_is_null(get(row(&x, "disks", 0), "queue")));
    done(&x);

    setup();
    fake.endpoints_status = WP_ERR_IO;
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && degraded_for(&x, "endpoint_totals") != NULL);
    CHECK(yyjson_mut_is_null(get(data(&x), "endpoints_by_process")));
    done(&x);

    setup();
    fake.snap_count = 1;               /* the second process snapshot fails */
    call_tool(&x, "{}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
}

static void test_inputs(void)
{
    run x;
    setup(); call_tool(&x, "{\"top_n\": 50, \"window_seconds\": 0}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(x.call.structured, "clamped")) == 2);
    done(&x);
    setup(); call_tool(&x, "{\"bogus\": 1}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
    setup(); call_tool(&x, "{\"include_addresses\": 1}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
}

int main(void)
{
    test_full(); test_addresses(); test_no_endpoints(); test_list_cap(); test_failures(); test_inputs();
    return CHECK_DONE();
}
