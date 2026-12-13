/*
 * pipe_win.h - the Windows half of the service's pipe (design 3.1, DESIGN.md D15): the
 * instances, their security, overlapped I/O, and the caller check. Each completed I/O is
 * handed to the pure state machine (svc_loop.h), which decides what happens next.
 *
 * C note: "overlapped" I/O means ReadFile / WriteFile / ConnectNamedPipe return at once and
 * finish later; Windows then signals the event in the OVERLAPPED struct, which the service's
 * single thread waits for (WaitForMultipleObjects) together with everything else. So one
 * thread serves four pipe instances without ever blocking on one of them.
 */
#ifndef WP_SVC_PIPE_WIN_H
#define WP_SVC_PIPE_WIN_H

#include "svc/svc_win.h"

#include "svc/svc_loop.h"

#define SVC_PIPE_READ_BYTES 4096u

/* The installing user's rights on the pipe: individual rights only, never
 * FILE_CREATE_PIPE_INSTANCE (COLLECTOR_NOTES 17.4; checked at compile time in pipe_win.c). */
#define SVC_PIPE_USER_MASK (FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | FILE_READ_EA | READ_CONTROL | SYNCHRONIZE)

/* The service's own SID: what CreateNamedPipeW asks for on the existing pipe when it adds an
 * instance (duplex read and write, and FILE_CREATE_PIPE_INSTANCE, which FILE_GENERIC_WRITE
 * includes). Needed because the token is write-restricted: a write right must be granted to a
 * restricting SID too, and SYSTEM is not one (measured 2026-11-29: error 5 on instance 1). */
#define SVC_PIPE_SERVICE_MASK (FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_CREATE_PIPE_INSTANCE)

typedef enum svc_pipe_io {
    PIO_NONE = 0,
    PIO_CONNECT,       /* ConnectNamedPipe pending */
    PIO_CONNECTED_NOW, /* a client was already there: no OVERLAPPED result to read */
    PIO_READ,
    PIO_WRITE
} svc_pipe_io;

typedef struct svc_pipe {
    HANDLE h[SVC_MAX_CONNS];       /* INVALID_HANDLE_VALUE when not created */
    HANDLE ev[SVC_MAX_CONNS];      /* one manual-reset event per instance, made once */
    OVERLAPPED ov[SVC_MAX_CONNS];
    svc_pipe_io io[SVC_MAX_CONNS];
    size_t write_len[SVC_MAX_CONNS];
    ULONG client_session[SVC_MAX_CONNS]; /* from the kernel at the caller check; 0xFFFFFFFF if unread */
    uint8_t rbuf[SVC_MAX_CONNS][SVC_PIPE_READ_BYTES];
    PSECURITY_DESCRIPTOR sd;       /* from SDDL; LocalFree */
    PSID allowed;                  /* the installing user (owned by the caller) */
    svc_loop *loop;
    wp_log *log;
    bool ready;                    /* the instances exist */
} svc_pipe;

/* Prepare `p`: events, the security descriptor for `allowed_text` (the user's SID as text)
 * and `service_text` (the service's own SID). WP_ERR_INVALID when a SID text is not a plain
 * SID; no pipe is created yet. */
wp_status svc_pipe_init(svc_pipe *p, svc_loop *loop, wp_log *log, PSID allowed, const char *allowed_text,
                        const char *service_text);

/* Create the instances (the first with FILE_FLAG_FIRST_PIPE_INSTANCE) and start listening.
 * WP_ERR_IO when the name is taken (logged, with the holder's pid and session if they can be
 * read): try again later. */
wp_status svc_pipe_open(svc_pipe *p);

/* Close every instance and free what init made. */
void svc_pipe_close(svc_pipe *p);

/* The event of each instance, for WaitForMultipleObjects: SVC_MAX_CONNS of them, always. */
const HANDLE *svc_pipe_events(const svc_pipe *p);

/* Instance `i`'s event was signalled: finish its I/O and tell the loop. */
void svc_pipe_complete(svc_pipe *p, size_t i);

/* svc_loop_ops callbacks; `ctx` is the svc_pipe. */
svc_refusal svc_pipe_identify(void *ctx, size_t i);
wp_status svc_pipe_write(void *ctx, size_t i, const uint8_t *data, size_t len);
void svc_pipe_disconnect(void *ctx, size_t i);

#endif
