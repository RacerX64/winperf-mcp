/*
 * proc_snapshot_win.c - fill a proc_snapshot from NtQuerySystemInformation.
 *
 * One call returns every process, each immediately followed by its threads, with CPU times,
 * memory, handle counts and I/O totals (docs/COLLECTOR_NOTES.md section 1). It works
 * unelevated and does not open any process, so it cannot be refused per process.
 *
 * Everything that knows about Windows' memory layout is in this file; the arithmetic lives
 * in proc_delta.c, which is tested without Windows.
 */
#include "core/proc_snapshot.h"

#include <windows.h>
#include <winternl.h>

#include <stddef.h> /* offsetof */
#include <string.h>

#include "core/proc_delta.h" /* proc_snapshot_sort */
#include "core/text.h"

/*
 * The public header (winternl.h) hides most fields behind "Reserved" arrays. These are the
 * same structures with the reserved parts named. The layout is checked against the public
 * header below, so a wrong guess here stops the build instead of producing wrong numbers.
 */
typedef struct wp_thread_info {
    LARGE_INTEGER KernelTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER CreateTime;
    ULONG WaitTime;
    PVOID StartAddress;
    CLIENT_ID ClientId;
    LONG Priority;
    LONG BasePriority;
    ULONG ContextSwitches;
    ULONG ThreadState;
    ULONG WaitReason;
} wp_thread_info;

typedef struct wp_process_info {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;        /* in winternl.h's Reserved1[48] ... */
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;                   /* ... up to here */
    UNICODE_STRING ImageName;
    LONG BasePriority;
    HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId;
    ULONG HandleCount;
    ULONG SessionId;
    ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize;
    SIZE_T VirtualSize;
    ULONG PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
    SIZE_T PrivatePageCount;
    LARGE_INTEGER ReadOperationCount;           /* winternl.h's Reserved7[6] */
    LARGE_INTEGER WriteOperationCount;
    LARGE_INTEGER OtherOperationCount;
    LARGE_INTEGER ReadTransferCount;
    LARGE_INTEGER WriteTransferCount;
    LARGE_INTEGER OtherTransferCount;
} wp_process_info;

/*
 * _Static_assert(condition, message) is checked by the compiler, not at run time: if the
 * condition is false the build fails with the message. offsetof(type, field) is the byte
 * position of a field inside a struct.
 */
#define SAME_OFFSET(mine, theirs, field) \
    _Static_assert(offsetof(mine, field) == offsetof(theirs, field), #field " offset differs from winternl.h")
#if defined(_MSC_VER)
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, NextEntryOffset);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, NumberOfThreads);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, ImageName);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, UniqueProcessId);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, HandleCount);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, SessionId);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, PeakWorkingSetSize);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, WorkingSetSize);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, PagefileUsage);
SAME_OFFSET(wp_process_info, SYSTEM_PROCESS_INFORMATION, PrivatePageCount);
_Static_assert(sizeof(wp_process_info) == sizeof(SYSTEM_PROCESS_INFORMATION), "process struct size");
SAME_OFFSET(wp_thread_info, SYSTEM_THREAD_INFORMATION, StartAddress);
SAME_OFFSET(wp_thread_info, SYSTEM_THREAD_INFORMATION, ClientId);
SAME_OFFSET(wp_thread_info, SYSTEM_THREAD_INFORMATION, ThreadState);
SAME_OFFSET(wp_thread_info, SYSTEM_THREAD_INFORMATION, WaitReason);
_Static_assert(sizeof(wp_thread_info) == sizeof(SYSTEM_THREAD_INFORMATION), "thread struct size");
#endif
_Static_assert(sizeof(wp_process_info) == 0x100, "x64 SYSTEM_PROCESS_INFORMATION is 256 bytes");
_Static_assert(sizeof(wp_thread_info) == 0x50, "x64 SYSTEM_THREAD_INFORMATION is 80 bytes");

#define WP_SYSTEM_PROCESS_INFORMATION 5             /* SystemProcessInformation */
#define WP_STATUS_INFO_LENGTH_MISMATCH ((LONG)0xC0000004L)
#define FIRST_GUESS_BYTES (1024u * 1024u)
#define SLACK_BYTES (256u * 1024u)                  /* processes can appear between calls */
#define MAX_ATTEMPTS 5

typedef LONG(NTAPI *query_fn)(ULONG, PVOID, ULONG, PULONG);

/* The documentation asks callers to look the function up at run time (it has no import
 * library), so we do: ntdll.dll is loaded in every process. */
static query_fn query_function(void)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    FARPROC p = ntdll != NULL ? GetProcAddress(ntdll, "NtQuerySystemInformation") : NULL;
    /* Casting between function pointer types needs an intermediate cast through a plain
     * pointer-sized integer to keep the compiler's type checker quiet. */
    return (query_fn)(uintptr_t)p;
}

static uint64_t li_u64(LARGE_INTEGER v)
{
    return v.QuadPart < 0 ? 0u : (uint64_t)v.QuadPart;
}

static void copy_name(char *dst, size_t cap, const UNICODE_STRING *s, uint32_t pid)
{
    char utf8[PROC_NAME_MAX * 3];
    int chars = (int)(s->Length / sizeof(WCHAR));
    int n;

    if (s->Buffer == NULL || chars == 0) {
        (void)text_sanitize(dst, cap, pid == 0 ? "System Idle Process" : "",
                            pid == 0 ? 19u : 0u, cap - 1u);
        return;
    }
    if (chars > (int)PROC_NAME_MAX) {
        chars = (int)PROC_NAME_MAX;
    }
    /* UTF-16 -> UTF-8. Broken surrogate pairs become U+FFFD rather than failing. */
    n = WideCharToMultiByte(CP_UTF8, 0, s->Buffer, chars, utf8, (int)sizeof utf8, NULL, NULL);
    if (n <= 0) {
        n = 0;
    }
    (void)text_sanitize(dst, cap, utf8, (size_t)n, cap - 1u);
}

/* Ask Windows for the raw buffer, growing it until it fits. */
static wp_status query_raw(arena *a, query_fn query, BYTE **buf_out, ULONG *len_out,
                           proc_snapshot *out)
{
    ULONG cap = FIRST_GUESS_BYTES;
    int attempt;

    for (attempt = 0; attempt < MAX_ATTEMPTS; attempt++) {
        BYTE *buf = arena_alloc(a, cap);
        ULONG needed = 0;
        LARGE_INTEGER q0, q1;
        FILETIME now;
        LONG st;

        if (buf == NULL) {
            return WP_ERR_NOMEM;
        }
        /* Wall clock first: anything created after this moment counts as "new". */
        GetSystemTimePreciseAsFileTime(&now);
        QueryPerformanceCounter(&q0);
        st = query(WP_SYSTEM_PROCESS_INFORMATION, buf, cap, &needed);
        QueryPerformanceCounter(&q1);

        if (st >= 0) { /* NT_SUCCESS */
            out->system_time_100ns = ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
            out->qpc_call_ticks = (uint64_t)(q1.QuadPart - q0.QuadPart);
            out->qpc = (uint64_t)q0.QuadPart + out->qpc_call_ticks / 2u; /* midpoint */
            *buf_out = buf;
            *len_out = needed != 0 && needed <= cap ? needed : cap;
            return WP_OK;
        }
        if (st != WP_STATUS_INFO_LENGTH_MISMATCH || needed > 0x7FFFFFFFu - SLACK_BYTES) {
            return WP_ERR_IO;
        }
        cap = needed + SLACK_BYTES;
    }
    return WP_ERR_IO;
}

wp_status proc_snapshot_take(arena *a, proc_snapshot *out)
{
    query_fn query = query_function();
    LARGE_INTEGER freq;
    BYTE *buf = NULL;
    ULONG len = 0;
    size_t procs = 0;
    size_t threads = 0;
    size_t off;
    wp_status st;

    memset(out, 0, sizeof *out);
    if (query == NULL || !QueryPerformanceFrequency(&freq)) {
        return WP_ERR_IO;
    }
    out->qpc_frequency = (uint64_t)freq.QuadPart;
    out->logical_processors = (uint32_t)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);

    st = query_raw(a, query, &buf, &len, out);
    if (st != WP_OK) {
        return st;
    }

    /* Pass 1: count, and check every entry lies inside the buffer before trusting it. */
    off = 0;
    for (;;) {
        const wp_process_info *p = (const wp_process_info *)(buf + off);
        if (off + sizeof *p > len ||
            off + sizeof *p + (size_t)p->NumberOfThreads * sizeof(wp_thread_info) > len) {
            return WP_ERR_INTERNAL;
        }
        procs++;
        threads += p->NumberOfThreads;
        if (p->NextEntryOffset == 0) {
            break;
        }
        off += p->NextEntryOffset;
    }

    out->procs = arena_alloc(a, procs * sizeof out->procs[0]);
    out->threads = arena_alloc(a, (threads > 0 ? threads : 1u) * sizeof out->threads[0]);
    if (out->procs == NULL || out->threads == NULL) {
        return WP_ERR_NOMEM;
    }

    /* Pass 2: copy into our own plain structs. */
    off = 0;
    for (;;) {
        const wp_process_info *p = (const wp_process_info *)(buf + off);
        const wp_thread_info *t = (const wp_thread_info *)(buf + off + sizeof *p);
        proc_entry *e = &out->procs[out->proc_count++];
        ULONG i;

        e->pid = (uint32_t)(uintptr_t)p->UniqueProcessId;
        e->parent_pid = (uint32_t)(uintptr_t)p->InheritedFromUniqueProcessId;
        e->create_time_100ns = li_u64(p->CreateTime);
        e->session_id = p->SessionId;
        e->kernel_100ns = li_u64(p->KernelTime);
        e->user_100ns = li_u64(p->UserTime);
        e->handle_count = p->HandleCount;
        e->private_ws_bytes = li_u64(p->WorkingSetPrivateSize);
        e->commit_bytes = p->PagefileUsage;
        e->io_read_bytes = li_u64(p->ReadTransferCount);
        e->io_write_bytes = li_u64(p->WriteTransferCount);
        e->io_other_bytes = li_u64(p->OtherTransferCount);
        copy_name(e->name, sizeof e->name, &p->ImageName, e->pid);
        e->first_thread = out->thread_count;
        e->thread_count = p->NumberOfThreads;

        for (i = 0; i < p->NumberOfThreads; i++) {
            proc_thread *d = &out->threads[out->thread_count++];
            d->tid = (uint32_t)(uintptr_t)t[i].ClientId.UniqueThread;
            d->create_time_100ns = li_u64(t[i].CreateTime);
            d->kernel_100ns = li_u64(t[i].KernelTime);
            d->user_100ns = li_u64(t[i].UserTime);
            d->context_switches = t[i].ContextSwitches;
            d->priority = t[i].Priority;
            d->state = t[i].ThreadState;
            d->wait_reason = t[i].WaitReason;
        }
        if (p->NextEntryOffset == 0) {
            break;
        }
        off += p->NextEntryOffset;
    }

    proc_snapshot_sort(out);
    return WP_OK;
}

void proc_window_sleep(uint32_t ms)
{
    Sleep(ms);
}
