/*
 * pipe_win.c - the service's pipe instances (pipe_win.h).
 *
 * Sources (Microsoft Learn, read 2026-11-29; COLLECTOR_NOTES 17): CreateNamedPipeW,
 * ConnectNamedPipe, ReadFile / WriteFile with OVERLAPPED, GetOverlappedResult, CancelIoEx,
 * DisconnectNamedPipe, ImpersonateNamedPipeClient, OpenThreadToken, RevertToSelf,
 * GetTokenInformation (TokenUser, TokenIntegrityLevel, TokenIsAppContainer),
 * ConvertStringSecurityDescriptorToSecurityDescriptorW, "Named Pipe Security and Access
 * Rights", "Mandatory Integrity Control".
 */
#include "svc/pipe_win.h"

#include <sddl.h>
#include <string.h>

#include "svc/svc_names.h" /* Phase 12a item 5: the SIDs in the log, masked */
#include "svc/svc_policy.h"

/* The design's rule, checked when this file compiles: the user may never create an instance
 * of our pipe (FILE_CREATE_PIPE_INSTANCE is FILE_APPEND_DATA's value, so a generic write mask
 * would include it). */
_Static_assert((SVC_PIPE_USER_MASK & FILE_CREATE_PIPE_INSTANCE) == 0, "the user must not create pipe instances");
_Static_assert((SVC_PIPE_USER_MASK & (WRITE_DAC | WRITE_OWNER | DELETE | GENERIC_ALL | GENERIC_WRITE)) == 0,
               "the user must not change the pipe's security");

#define PIPE_BUFFER_BYTES (64u * 1024u)

static void reset_ov(svc_pipe *p, size_t i)
{
    memset(&p->ov[i], 0, sizeof p->ov[i]);
    p->ov[i].hEvent = p->ev[i];
    (void)ResetEvent(p->ev[i]);
}

/* Wait for instance i's I/O to end after a cancel, so its OVERLAPPED and buffer are free. */
static void cancel_io(svc_pipe *p, size_t i)
{
    DWORD n;
    if (p->io[i] == PIO_NONE || p->io[i] == PIO_CONNECTED_NOW || p->h[i] == INVALID_HANDLE_VALUE) {
        p->io[i] = PIO_NONE;
        return;
    }
    (void)CancelIoEx(p->h[i], &p->ov[i]);
    (void)GetOverlappedResult(p->h[i], &p->ov[i], &n, TRUE); /* returns when the cancel is done */
    p->io[i] = PIO_NONE;
}

/* Listen for the next client on instance i. */
static void start_connect(svc_pipe *p, size_t i)
{
    DWORD e;
    reset_ov(p, i);
    if (ConnectNamedPipe(p->h[i], &p->ov[i])) {
        p->io[i] = PIO_CONNECT; /* finished at once: the event is set too */
        return;
    }
    e = GetLastError();
    if (e == ERROR_IO_PENDING) {
        p->io[i] = PIO_CONNECT;
    } else if (e == ERROR_PIPE_CONNECTED) {
        p->io[i] = PIO_CONNECTED_NOW; /* a client came between create and connect */
        (void)SetEvent(p->ev[i]);
    } else if (e == ERROR_NO_DATA) {
        /* a client connected and already left: disconnect, and listen again on the next
         * pass (the event is signalled with no I/O outstanding) */
        (void)DisconnectNamedPipe(p->h[i]);
        p->io[i] = PIO_NONE;
        (void)SetEvent(p->ev[i]);
    } else {
        /* anything else would repeat at once: give up this instance rather than spin */
        log_msg(p->log, LOG_ERROR, "pipe: instance %u: ConnectNamedPipe error %lu; instance closed", (unsigned)i,
                (unsigned long)e);
        CloseHandle(p->h[i]);
        p->h[i] = INVALID_HANDLE_VALUE;
        p->io[i] = PIO_NONE;
    }
}

static void start_read(svc_pipe *p, size_t i)
{
    DWORD e;
    reset_ov(p, i);
    p->io[i] = PIO_READ;
    if (ReadFile(p->h[i], p->rbuf[i], SVC_PIPE_READ_BYTES, NULL, &p->ov[i])) return; /* the event is set */
    e = GetLastError();
    if (e == ERROR_IO_PENDING) return;
    p->io[i] = PIO_NONE;
    svc_loop_broken(p->loop, i); /* ERROR_BROKEN_PIPE and the like: the client left */
}

wp_status svc_pipe_init(svc_pipe *p, svc_loop *loop, wp_log *log, PSID allowed, const char *allowed_text,
                        const char *service_text)
{
    char sddl[512];
    wchar_t wsddl[512];
    size_t i;
    memset(p, 0, sizeof *p);
    p->loop = loop;
    p->log = log;
    p->allowed = allowed;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        p->h[i] = INVALID_HANDLE_VALUE;
        p->ev[i] = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (p->ev[i] == NULL) return WP_ERR_NOMEM;
    }
    if (!svc_pipe_sddl(sddl, sizeof sddl, allowed_text, (uint32_t)SVC_PIPE_USER_MASK, service_text,
                       (uint32_t)SVC_PIPE_SERVICE_MASK)) {
        char u[200], s[200]; /* masked (Phase 12a item 5, L1): the RID only */
        svc_sid_masked(u, sizeof u, allowed_text);
        svc_sid_masked(s, sizeof s, service_text);
        log_msg(log, LOG_ERROR, "pipe: a SID is not a plain SID (user %s, service %s)", u, s);
        return WP_ERR_INVALID;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, sddl, -1, wsddl, (int)(sizeof wsddl / sizeof wsddl[0])) <= 0 ||
        !ConvertStringSecurityDescriptorToSecurityDescriptorW(wsddl, SDDL_REVISION_1, &p->sd, NULL)) {
        log_msg(log, LOG_ERROR, "pipe: the security descriptor could not be built (error %lu)", (unsigned long)GetLastError());
        return WP_ERR_INVALID;
    }
    {
        /* Phase 12a item 5 (L1): the allowed user's SID keeps only its RID; before 0.12.1 it was whole */
        /* The format names the message, so the diagnostics file can tell what kind of line it
         * is (src/setup/diag_logkinds.h, DESIGN D23); the text logged is the same as before. */
        static const char start[] = "pipe: access for ";
        char line[512];
        size_t skip;
        svc_pipe_access_text(line, sizeof line, service_text, allowed_text, (unsigned long)SVC_PIPE_USER_MASK);
        skip = strlen(line) >= sizeof start - 1 && memcmp(line, start, sizeof start - 1) == 0 ? sizeof start - 1 : 0;
        log_msg(log, LOG_INFO, "pipe: access for %s", line + skip);
    }
    return WP_OK;
}

/* Someone else made the pipe first. Find out who, as a client that sends nothing. */
static void report_holder(svc_pipe *p)
{
    HANDLE c = CreateFileW(SVC_PIPE_NAME, GENERIC_READ, 0, NULL, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                           NULL);
    ULONG pid = 0, session = 0;
    if (c == INVALID_HANDLE_VALUE) {
        log_msg(p->log, LOG_WARN, "pipe: the name is taken by another process; its holder could not be opened (error %lu)",
                (unsigned long)GetLastError());
        return;
    }
    (void)GetNamedPipeServerProcessId(c, &pid);
    (void)GetNamedPipeServerSessionId(c, &session);
    CloseHandle(c);
    log_msg(p->log, LOG_WARN, "pipe: the name is taken by pid %lu in session %lu; not serving until it is free",
            (unsigned long)pid, (unsigned long)session);
}

wp_status svc_pipe_open(svc_pipe *p)
{
    SECURITY_ATTRIBUTES sa;
    size_t i;
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = p->sd;
    sa.bInheritHandle = FALSE;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        DWORD open_mode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (i == 0 ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0u);
        HANDLE h = CreateNamedPipeW(SVC_PIPE_NAME, open_mode,
                                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                    SVC_MAX_CONNS, PIPE_BUFFER_BYTES, PIPE_BUFFER_BYTES, 0, &sa);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            if (i == 0 && e == ERROR_ACCESS_DENIED) {
                report_holder(p);
            } else {
                log_msg(p->log, LOG_ERROR, "pipe: instance %u could not be created (error %lu)", (unsigned)i, (unsigned long)e);
            }
            if (i == 0) return WP_ERR_IO;
            break; /* serve with the instances that exist */
        }
        p->h[i] = h;
    }
    for (i = 0; i < SVC_MAX_CONNS && p->h[i] != INVALID_HANDLE_VALUE; i++) {
        start_connect(p, i);
    }
    p->ready = true;
    log_msg(p->log, LOG_INFO, "pipe: listening on \\\\.\\pipe\\winperf-mcp (%u of %u instances)", (unsigned)i,
            (unsigned)SVC_MAX_CONNS);
    return WP_OK;
}

void svc_pipe_close(svc_pipe *p)
{
    size_t i;
    for (i = 0; i < SVC_MAX_CONNS; i++) {
        cancel_io(p, i);
        if (p->h[i] != INVALID_HANDLE_VALUE) {
            (void)DisconnectNamedPipe(p->h[i]);
            CloseHandle(p->h[i]);
            p->h[i] = INVALID_HANDLE_VALUE;
        }
        if (p->ev[i] != NULL) {
            CloseHandle(p->ev[i]);
            p->ev[i] = NULL;
        }
    }
    if (p->sd != NULL) {
        LocalFree(p->sd);
        p->sd = NULL;
    }
    p->ready = false;
}

const HANDLE *svc_pipe_events(const svc_pipe *p)
{
    return p->ev;
}

void svc_pipe_complete(svc_pipe *p, size_t i)
{
    svc_pipe_io io;
    DWORD n = 0;
    BOOL ok;
    if (i >= SVC_MAX_CONNS) return;
    if (p->h[i] == INVALID_HANDLE_VALUE) {
        if (p->ev[i] != NULL) (void)ResetEvent(p->ev[i]);
        return;
    }
    io = p->io[i];
    if (io == PIO_NONE) {
        (void)ResetEvent(p->ev[i]); /* a connect that failed at once: listen again */
        start_connect(p, i);
        return;
    }
    ok = io == PIO_CONNECTED_NOW ? TRUE : GetOverlappedResult(p->h[i], &p->ov[i], &n, FALSE);
    if (!ok && GetLastError() == ERROR_IO_INCOMPLETE) return; /* not finished: a stray wake */
    p->io[i] = PIO_NONE;
    (void)ResetEvent(p->ev[i]);
    switch (io) {
    case PIO_CONNECT:
    case PIO_CONNECTED_NOW:
        if (ok) {
            svc_loop_connected(p->loop, i);
        } else {
            (void)DisconnectNamedPipe(p->h[i]);
            start_connect(p, i);
        }
        break;
    case PIO_READ:
        if (ok && n > 0) {
            svc_loop_data(p->loop, i, p->rbuf[i], n);
        } else if (!ok) {
            svc_loop_broken(p->loop, i);
        }
        break;
    case PIO_WRITE:
        svc_loop_write_done(p->loop, i, ok && n == p->write_len[i]);
        break;
    default:
        break;
    }
    /* whatever the loop decided: a connection that waits for bytes gets a read */
    if (p->io[i] == PIO_NONE &&
        (p->loop->conns[i].state == CONN_READING || p->loop->conns[i].state == CONN_CLOSING)) {
        start_read(p, i); /* in CLOSING, the read ends when the client closes (or sends anything) */
    }
}

/* ---- svc_loop_ops callbacks ------------------------------------------------------------------ */

svc_refusal svc_pipe_identify(void *ctx, size_t i)
{
    svc_pipe *p = ctx;
    svc_caller c;
    HANDLE tok = NULL;
    /* C note: a union puts its members at the same address, so the byte buffer is aligned
     * as the struct read from it needs (a plain BYTE array might not be). */
    union { TOKEN_USER v; BYTE b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } ubuf;
    union { TOKEN_MANDATORY_LABEL v; BYTE b[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE]; } lbuf;
    DWORD size, app = 0;

    memset(&c, 0, sizeof c);
    if (i < SVC_MAX_CONNS) {
        p->client_session[i] = 0xFFFFFFFFu; /* unread: every user session withheld (D16) */
        if (p->h[i] != INVALID_HANDLE_VALUE && !GetNamedPipeClientSessionId(p->h[i], &p->client_session[i])) {
            p->client_session[i] = 0xFFFFFFFFu;
        }
    }
    if (i >= SVC_MAX_CONNS || p->h[i] == INVALID_HANDLE_VALUE || !ImpersonateNamedPipeClient(p->h[i])) {
        return svc_check_caller(&c); /* not impersonated: anonymous */
    }
    /* OpenAsSelf TRUE: the token is opened with the service's own rights, not the client's */
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &tok)) tok = NULL;
    if (!RevertToSelf()) {
        /* The thread would keep the client's identity: nothing may run after this. */
        ExitProcess(3);
    }
    if (tok == NULL) return svc_check_caller(&c);
    c.impersonated = true;
    size = sizeof ubuf;
    if (GetTokenInformation(tok, TokenUser, &ubuf, size, &size)) {
        c.user_matches = EqualSid(ubuf.v.User.Sid, p->allowed) != FALSE;
    }
    size = sizeof lbuf;
    if (GetTokenInformation(tok, TokenIntegrityLevel, &lbuf, size, &size)) {
        PSID label = lbuf.v.Label.Sid;
        UCHAR count = *GetSidSubAuthorityCount(label);
        c.integrity = count > 0 ? (uint32_t)*GetSidSubAuthority(label, (DWORD)count - 1u) : 0u;
    }
    size = sizeof app;
    if (!GetTokenInformation(tok, TokenIsAppContainer, &app, size, &size)) {
        app = 1; /* unknown counts as an app container: refused */
    }
    c.app_container = app != 0;
    CloseHandle(tok);
    return svc_check_caller(&c);
}

wp_status svc_pipe_write(void *ctx, size_t i, const uint8_t *data, size_t len)
{
    svc_pipe *p = ctx;
    DWORD e;
    if (i >= SVC_MAX_CONNS || p->h[i] == INVALID_HANDLE_VALUE || len > MAXDWORD || p->io[i] != PIO_NONE) {
        return WP_ERR_IO;
    }
    reset_ov(p, i);
    p->write_len[i] = len;
    p->io[i] = PIO_WRITE;
    if (WriteFile(p->h[i], data, (DWORD)len, NULL, &p->ov[i])) return WP_OK; /* the event is set */
    e = GetLastError();
    if (e == ERROR_IO_PENDING) return WP_OK;
    p->io[i] = PIO_NONE;
    return WP_ERR_IO;
}

void svc_pipe_disconnect(void *ctx, size_t i)
{
    svc_pipe *p = ctx;
    if (i >= SVC_MAX_CONNS || p->h[i] == INVALID_HANDLE_VALUE) return;
    cancel_io(p, i);
    (void)DisconnectNamedPipe(p->h[i]);
    start_connect(p, i);
}
