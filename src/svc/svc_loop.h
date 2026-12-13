/*
 * svc_loop.h - the service's pipe connections as an event-driven state machine (design
 * sections 3.1, 5 and 7; DESIGN.md D18). Pure: the Windows layer (pipe_win.c) turns
 * overlapped-I/O completions, timer ticks and SCM controls into the calls below, and tests
 * drive the same calls with a fake.
 *
 * One connection's life:
 *   connected -> read hello -> [identify the caller, before parsing] -> write hello reply
 *             -> read call -> queued -> run (one at a time, oldest first) -> write reply
 *             -> closing (the client reads the reply and closes its end) -> close
 * Deadlines: 5 s from connect (or a reply) to the first byte, 5 s from a frame's first byte
 * to its last, 10 s for the client to take a reply, and 10 s more for it to close after the
 * last one. A completed write only means the bytes are in the pipe's buffer: disconnecting
 * at once would discard what the client has not read yet, and waiting for it in a blocking
 * call would let a client hold the service, so the service waits as a state with a deadline.
 * Any protocol error gets one error frame and a close; a refused caller gets no reply.
 *
 * A call's sampling window runs the loop again ("no dispatch" mode: svc_loop_run_next does
 * nothing while a call runs), so other connections are still read and queued, and a stop
 * or a suspend aborts the window: svc_loop_window_aborted() tells the service's sleep to
 * return, and the call's reply becomes an error (stopping / aborted_sleep).
 *
 * C note: svc_loop holds four 64 KiB read buffers (256 KiB), so it is never a local
 * variable: the service keeps it static or allocated, never on the stack.
 */
#ifndef WP_SVC_LOOP_H
#define WP_SVC_LOOP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/eventlog.h" /* ev_names (Phase 12a item 5) */
#include "core/log.h"
#include "core/status.h"
#include "svc/pipe_proto.h"
#include "svc/svc_policy.h"

#define SVC_MAX_CONNS 4u                         /* pipe instances: one per front-end */
#define SVC_FIRST_BYTE_MS 5000u
#define SVC_FRAME_MS 5000u
#define SVC_WRITE_MS 10000u
#define SVC_CONN_ARENA_CAP (32u * 1024u * 1024u) /* the same cap as an MCP request */

typedef enum svc_conn_state {
    CONN_IDLE = 0,  /* listening, no client */
    CONN_READING,   /* waiting for a frame */
    CONN_QUEUED,    /* a call waits to run */
    CONN_RUNNING,   /* its call is running */
    CONN_WRITING,   /* a reply is being written */
    CONN_CLOSING    /* the last reply is written; waiting for the client to close (a read is out) */
} svc_conn_state;

typedef struct svc_conn {
    svc_conn_state state;
    pipe_reader reader;
    uint8_t buf[PIPE_REQUEST_MAX];
    arena arena;              /* everything of this connection; freed when it closes */
    uint64_t deadline_ms;     /* 0 = none */
    bool frame_started;
    bool identified;          /* the caller's token was checked */
    bool hello_ok;            /* its hello matched this build exactly (D17) */
    uint32_t frames;
    pipe_request request;     /* the queued call; points into `arena` */
    uint32_t seq;             /* queue order */
    bool close_after_write;
    bool drop;                /* broke while its own call ran: closed when the call returns */
} svc_conn;

/* What the loop asks of Windows (pipe_win.c) or of a test. `ctx` is passed back. */
typedef struct svc_loop_ops {
    void *ctx;
    uint64_t (*now_ms)(void *ctx);
    /* Impersonate the client of `conn` at Identification level, read its token, revert. */
    svc_refusal (*identify)(void *ctx, size_t conn);
    /* Start writing; the bytes stay valid until svc_loop_write_done. A failure to start is
     * treated as a broken connection. */
    wp_status (*write)(void *ctx, size_t conn, const uint8_t *data, size_t len);
    /* Disconnect `conn`; the instance listens again. */
    void (*close)(void *ctx, size_t conn);
    /* Run one call from connection `conn` (svc_dispatch in the service). Returns WP_OK with a
     * frame in `a`. */
    wp_status (*dispatch)(void *ctx, size_t conn, arena *a, const pipe_request *q, uint8_t **frame, size_t *frame_len);
    /* The process-event state for the hello (Phase 7, P2-2). NULL: the hello has no "pev". */
    void (*pev)(void *ctx, procev_report *out);
    /* The hello's "wr" (D14): what the service found on its own token. 0 not known (nothing is
     * sent), 1 write-restricted, 2 not. A plain value beside the functions, because it is read
     * once at start and never changes; zero is "not known" so a zeroed struct claims nothing. */
    int write_restricted;
} svc_loop_ops;

typedef struct svc_loop_counts {
    uint32_t accepted, refused, timeouts, bad_frames, calls, aborted;
} svc_loop_counts;

typedef struct svc_loop {
    const svc_loop_ops *ops;
    wp_log *log;
    svc_identity self;        /* this build: version and build_id (D17) */
    uint32_t pid;
    svc_conn conns[SVC_MAX_CONNS];
    uint32_t next_seq;
    bool has_running;
    size_t running;           /* the connection whose call is running */
    bool stopping;
    bool abort_window;
    pipe_error abort_code;
    svc_loop_counts counts;
    /* Phase 12a item 5 (L2): this PC's names for the "pipe: call" line's masks; NULL after
     * svc_loop_init (A1 and A5 skipped), set by the service once it has read them */
    const ev_names *names;
} svc_loop;

/* `version` and `build_id` must outlive the loop (the build's own constants). */
void svc_loop_init(svc_loop *l, const svc_loop_ops *ops, wp_log *log, const char *version, const char *build_id,
                   uint32_t pid);

/* Events, from the Windows layer or a test. `i` < SVC_MAX_CONNS. */
void svc_loop_connected(svc_loop *l, size_t i);
void svc_loop_data(svc_loop *l, size_t i, const uint8_t *data, size_t len);
void svc_loop_write_done(svc_loop *l, size_t i, bool ok);
void svc_loop_broken(svc_loop *l, size_t i);
void svc_loop_check_timeouts(svc_loop *l);

/* Run the oldest queued call, if no call is running and the service is not stopping.
 * True when one ran. The Windows loop calls it after handling each batch of events. */
bool svc_loop_run_next(svc_loop *l);

/* SCM STOP / SHUTDOWN: no new calls; a running window is aborted ("stopping"), queued calls
 * get "stopping" (the proxy runs them in-process), connections waiting to read are closed.
 * Connections with a last reply keep it until the client has read it and closed. */
void svc_loop_stop(svc_loop *l);
/* True while a reply is being written or waits for its client to close (the stop drains
 * these for a short time before svc_loop_close_all). */
bool svc_loop_draining(const svc_loop *l);
/* PBT_APMSUSPEND: a running window is aborted ("aborted_sleep"). */
void svc_loop_suspend(svc_loop *l);
/* For the service's sleep: true when the running call's window must end now. */
bool svc_loop_window_aborted(const svc_loop *l);

/* The earliest deadline (for the wait's timeout), UINT64_MAX when there is none. */
uint64_t svc_loop_next_deadline(const svc_loop *l);
/* At the very end of a stop: close every connection. */
void svc_loop_close_all(svc_loop *l);

#endif
