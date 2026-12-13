/*
 * svc_client_win.c - the front-end's side of the pipe (svc_client_win.h).
 *
 * Sources (Microsoft Learn; COLLECTOR_NOTES 17): CreateFileW with SECURITY_SQOS_PRESENT |
 * SECURITY_IDENTIFICATION (without SQOS a server may impersonate the client fully),
 * WaitNamedPipeW, GetNamedPipeServerSessionId / GetNamedPipeServerProcessId (measured on a
 * client handle: COLLECTOR_NOTES 17.6), GetSecurityInfo(SE_KERNEL_OBJECT,
 * OWNER_SECURITY_INFORMATION), IsWellKnownSid, ReadFile / WriteFile with OVERLAPPED,
 * CancelIoEx, GetOverlappedResult.
 */
#include "svc/svc_client_win.h"

#include <aclapi.h>
#include <string.h>

#include "svc/pipe_win.h"
#include "tools/schemas.h"
#include "version.h"

#define BUSY_WAIT_MS 200u

/*
 * One overlapped read or write of up to `len` bytes, waiting at most `timeout_ms`. *done is
 * how many bytes moved. On a timeout the I/O is cancelled and drained before returning, so
 * the buffer is free again.
 */
static bool io_timed(HANDLE h, bool write, void *buf, DWORD len, DWORD timeout_ms, DWORD *done)
{
    OVERLAPPED ov;
    BOOL started;
    DWORD w;
    bool ok;
    *done = 0;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (ov.hEvent == NULL) return false;
    started = write ? WriteFile(h, buf, len, NULL, &ov) : ReadFile(h, buf, len, NULL, &ov);
    if (!started && GetLastError() != ERROR_IO_PENDING) {
        CloseHandle(ov.hEvent);
        return false;
    }
    w = WaitForSingleObject(ov.hEvent, timeout_ms);
    if (w != WAIT_OBJECT_0) {
        (void)CancelIoEx(h, &ov);
    }
    ok = GetOverlappedResult(h, &ov, done, TRUE) != FALSE && w == WAIT_OBJECT_0;
    CloseHandle(ov.hEvent);
    return ok;
}

static bool write_all(HANDLE h, const uint8_t *data, size_t len, DWORD timeout_ms)
{
    DWORD n;
    uint64_t end = GetTickCount64() + timeout_ms;
    while (len > 0) {
        uint64_t now = GetTickCount64();
        if (now >= end || !io_timed(h, true, (void *)data, (DWORD)(len > 65536u ? 65536u : len), (DWORD)(end - now), &n) ||
            n == 0) {
            return false;
        }
        data += n;
        len -= n;
    }
    return true;
}

static bool read_exact(HANDLE h, uint8_t *buf, size_t len, uint64_t end)
{
    DWORD n;
    while (len > 0) {
        uint64_t now = GetTickCount64();
        if (now >= end || !io_timed(h, false, buf, (DWORD)(len > 65536u ? 65536u : len), (DWORD)(end - now), &n) || n == 0) {
            return false;
        }
        buf += n;
        len -= n;
    }
    return true;
}

/* Read one reply frame: the length first, refused over the cap before anything is
 * allocated (the service is not trusted either). */
static pipe_error read_reply(HANDLE h, arena *a, DWORD timeout_ms, pipe_reply *reply)
{
    uint8_t hdr[PIPE_HEADER_BYTES];
    uint64_t end = GetTickCount64() + timeout_ms;
    uint32_t n;
    uint8_t *body;
    yyjson_doc *d;
    if (!read_exact(h, hdr, sizeof hdr, end)) return PIPE_ERR_BAD_FRAME;
    n = pipe_header_get(hdr);
    if (n == 0 || n > PIPE_RESPONSE_MAX) return PIPE_ERR_TOO_LARGE;
    if ((body = arena_alloc(a, n)) == NULL || !read_exact(h, body, n, end)) return PIPE_ERR_BAD_FRAME;
    if ((d = pipe_parse(a, body, n)) == NULL) return PIPE_ERR_BAD_FRAME;
    return pipe_decode_reply(d, reply);
}

static bool send_doc(HANDLE h, arena *a, yyjson_mut_doc *m, DWORD timeout_ms)
{
    uint8_t *frame;
    size_t len;
    return pipe_frame_out(a, m, PIPE_REQUEST_MAX, &frame, &len) == WP_OK && write_all(h, frame, len, timeout_ms);
}

static void copy_token(char *dst, size_t cap, const char *src, size_t len)
{
    if (len >= cap) len = cap - 1u;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/* The server checks of design 3.2: its session, its owner. */
static void read_facts(HANDLE h, svc_client_info *info)
{
    PSID owner = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    ULONG session = 0;
    info->facts.session_read = GetNamedPipeServerSessionId(h, &session) != FALSE;
    info->facts.session = (uint32_t)session;
    info->pid_read = GetNamedPipeServerProcessId(h, &info->server_pid) != FALSE;
    if (GetSecurityInfo(h, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, NULL, NULL, NULL, &sd) == ERROR_SUCCESS &&
        owner != NULL) {
        info->facts.owner_read = true;
        info->facts.owner_expected = IsWellKnownSid(owner, WinLocalSystemSid) != FALSE;
    }
    if (sd != NULL) LocalFree(sd);
}

svc_state svc_client_open(arena *a, HANDLE *pipe, svc_client_info *info)
{
    HANDLE h = INVALID_HANDLE_VALUE;
    yyjson_alc alc;
    yyjson_mut_doc *m;
    pipe_reply hello;
    svc_identity mine, theirs;
    int attempt;

    memset(info, 0, sizeof *info);
    *pipe = INVALID_HANDLE_VALUE;
    for (attempt = 0; attempt < 2 && h == INVALID_HANDLE_VALUE; attempt++) {
        /* exactly the rights the pipe grants (a generic write would ask for more, and fail) */
        h = CreateFileW(SVC_PIPE_NAME, SVC_PIPE_USER_MASK, 0, NULL, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            info->win_error = GetLastError();
            if (info->win_error != ERROR_PIPE_BUSY || !WaitNamedPipeW(SVC_PIPE_NAME, BUSY_WAIT_MS)) break;
        }
    }
    if (h == INVALID_HANDLE_VALUE) {
        info->facts.refused = info->win_error == ERROR_ACCESS_DENIED;
        info->state = svc_check_server(&info->facts);
        return info->state;
    }
    info->win_error = 0;
    info->facts.connected = true;
    read_facts(h, info);
    info->state = svc_check_server(&info->facts);
    if (info->state != SVC_STATE_RUNNING) { /* nothing is sent to a server that is not ours */
        CloseHandle(h);
        return info->state;
    }

    alc = json_arena_allocator(a);
    m = yyjson_mut_doc_new(&alc);
    memset(&hello, 0, sizeof hello);
    if (m == NULL || pipe_build_hello(m, WP_SERVER_VERSION, wp_build_id) != WP_OK ||
        !send_doc(h, a, m, SVC_CLIENT_HELLO_MS) || read_reply(h, a, SVC_CLIENT_HELLO_MS, &hello) != PIPE_OK ||
        hello.type != PIPE_REPLY_HELLO) {
        info->state = SVC_STATE_BROKEN;
        CloseHandle(h);
        return info->state;
    }
    copy_token(info->service_version, sizeof info->service_version, hello.version, hello.version_len);
    copy_token(info->service_build_id, sizeof info->service_build_id, hello.build_id, hello.build_id_len);
    info->pev = hello.pev; /* plain numbers, already checked by pipe_decode_reply */
    info->write_restricted = hello.write_restricted < 0 ? 0 : hello.write_restricted != 0 ? 1 : 2;
    mine.version = WP_SERVER_VERSION;
    mine.version_len = strlen(WP_SERVER_VERSION);
    mine.build_id = wp_build_id;
    mine.build_id_len = strlen(wp_build_id);
    theirs.version = hello.version;
    theirs.version_len = hello.version_len;
    theirs.build_id = hello.build_id;
    theirs.build_id_len = hello.build_id_len;
    if (!svc_identity_equal(&mine, &theirs)) {
        info->state = SVC_STATE_VERSION_MISMATCH;
        CloseHandle(h);
        return info->state;
    }
    *pipe = h;
    return info->state;
}

pipe_error svc_client_call(HANDLE pipe, arena *a, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                           bool has_foreground_pid, uint32_t foreground_pid, uint32_t timeout_ms, pipe_reply *reply)
{
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_mut_doc *m = yyjson_mut_doc_new(&alc);
    memset(reply, 0, sizeof *reply);
    if (m == NULL || pipe_build_call(m, id, tool, tool_len, args, has_foreground_pid, foreground_pid) != WP_OK ||
        !send_doc(pipe, a, m, SVC_CLIENT_HELLO_MS)) {
        return PIPE_ERR_BAD_FRAME;
    }
    return read_reply(pipe, a, timeout_ms, reply);
}

void svc_client_close(HANDLE pipe)
{
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
}
