/*
 * proc_cmdline_win.c - proc_cmdline.h with Win32 (Issue #4, option (b); COLLECTOR_NOTES 7).
 * Sources (Microsoft Learn, read 2026-12-03): NtQueryInformationProcess (winternl.h), which
 * does not list ProcessCommandLineInformation and says the function "may be altered or
 * unavailable in future versions of Windows"; OpenProcess; GetProcessTimes.
 */
#include "core/proc_cmdline.h"
#include "core/proc_cmdline_parse.h"

#include <windows.h>
#include <winternl.h>

#include <string.h>


/* ProcessCommandLineInformation: 60 in the kernel's public symbols (Windows 8.1 and later).
 * Not on Learn's page; the --dump access probe checks it against Win32_Process. */
#define WP_PROCESS_COMMAND_LINE_INFORMATION 60u

/* NTSTATUS codes that mean "a bigger buffer is needed; ReturnLength says how big". */
#define WP_STATUS_INFO_LENGTH_MISMATCH 0xC0000004u
#define WP_STATUS_BUFFER_TOO_SMALL 0xC0000023u
#define WP_STATUS_BUFFER_OVERFLOW 0x80000005u

/* A command line is at most 32 767 UTF-16 units (CreateProcessW's documented limit), so a
 * real answer is at most the header plus 65 534 bytes and a terminating zero. Anything
 * asking for more is not believed. */
#define PC_FIRST_TRY_BYTES 2048u
#define PC_MAX_ANSWER_BYTES (PC_US_SIZE + 65536u)

_Static_assert(sizeof(UNICODE_STRING) == PC_US_SIZE, "UNICODE_STRING is 16 bytes on x64");

typedef LONG(NTAPI *query_process_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);

static query_process_fn query_process_function(void)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    FARPROC p = ntdll != NULL ? GetProcAddress(ntdll, "NtQueryInformationProcess") : NULL;
    /* No import library (documented): looked up at run time, as proc_info_win.c does for
     * NtQueryInformationThread. */
    return (query_process_fn)(uintptr_t)p;
}

static uint64_t ft_u64(FILETIME f)
{
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

wp_status proc_cmdline_read(arena *a, uint32_t pid, uint64_t expected_create_100ns, unsigned flags,
                            size_t max_chars, proc_cmdline *out)
{
    /* A union lays its members over the same bytes: here it gives the 2 KiB first-try buffer
     * the alignment of a UNICODE_STRING, which Windows writes at its start. */
    union {
        UNICODE_STRING us;
        unsigned char bytes[PC_FIRST_TRY_BYTES];
    } first;
    query_process_fn query = query_process_function();
    unsigned char *buf = first.bytes;
    ULONG size = (ULONG)sizeof first.bytes, needed = 0;
    FILETIME created, exited, kernel, user;
    size_t offset = 0, units = 0;
    const uint16_t *text;
    HANDLE h;
    LONG ns;

    memset(out, 0, sizeof *out);
    if (query == NULL) {
        out->stage = PC_STAGE_UNAVAILABLE;
        return WP_OK;
    }
    /* The one right (DESIGN.md D11). Never PROCESS_VM_READ, never a second attempt. */
    h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h == NULL) {
        out->stage = PC_STAGE_OPEN;
        out->error = GetLastError();
        if (out->error == 0u) {
            out->error = ERROR_ACCESS_DENIED;
        }
        return WP_OK;
    }
    if (expected_create_100ns != 0u &&
        !(GetProcessTimes(h, &created, &exited, &kernel, &user) && ft_u64(created) == expected_create_100ns)) {
        CloseHandle(h);
        out->stage = PC_STAGE_NOT_SAME;
        return WP_OK;
    }
    ns = query(h, WP_PROCESS_COMMAND_LINE_INFORMATION, buf, size, &needed);
    if (((uint32_t)ns == WP_STATUS_INFO_LENGTH_MISMATCH || (uint32_t)ns == WP_STATUS_BUFFER_TOO_SMALL ||
         (uint32_t)ns == WP_STATUS_BUFFER_OVERFLOW) &&
        needed > size && needed <= PC_MAX_ANSWER_BYTES) {
        size = needed;
        buf = arena_alloc(a, size); /* aligned for any type (arena.h) */
        if (buf == NULL) {
            CloseHandle(h);
            return WP_ERR_NOMEM;
        }
        ns = query(h, WP_PROCESS_COMMAND_LINE_INFORMATION, buf, size, &needed);
    }
    CloseHandle(h);
    if (ns < 0) { /* !NT_SUCCESS */
        out->stage = PC_STAGE_QUERY;
        out->error = (uint32_t)ns;
        return WP_OK;
    }
    if (!pc_parse(buf, size, (uint64_t)(uintptr_t)buf, &offset, &units)) {
        out->stage = PC_STAGE_MALFORMED;
        return WP_OK;
    }
    /* offset is even and buf aligned, so this is a properly aligned UTF-16 pointer. */
    text = (const uint16_t *)(const void *)(buf + offset);
    if ((flags & PC_WANT_RAW) != 0u) {
        uint16_t *copy = arena_alloc(a, units * sizeof copy[0] + 1u);
        uint16_t max_length = 0;
        size_t visible = pc_visible_units(text, units);
        if (copy == NULL) {
            return WP_ERR_NOMEM;
        }
        if (units > 0u) {
            memcpy(copy, text, units * sizeof copy[0]);
        }
        memcpy(&max_length, buf + 2, sizeof max_length);
        out->raw = copy;
        out->length_units = (uint32_t)units;
        out->max_length_bytes = max_length;
        out->first_nul = visible < units ? (uint32_t)visible : PC_NO_NUL;
    }
    /* The visible part (up to the first NUL), its length, hash and text: pc_finish. */
    return pc_finish(a, text, units, flags, max_chars, out);
}
