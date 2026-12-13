/*
 * sys_snapshot_win.c - fill a sys_snapshot from Windows (docs/COLLECTOR_NOTES.md section 3).
 */
#include "core/sys_snapshot.h"

#include <windows.h>
#include <psapi.h>

#include <string.h>

static uint64_t ft_u64(FILETIME ft)
{
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

/* Count physical cores. The answer is a list of variable-length records, each starting
 * with its own size, so we step through it by that size rather than by sizeof. */
static uint32_t count_physical_cores(arena *a)
{
    DWORD len = 0;
    BYTE *buf;
    DWORD off = 0;
    uint32_t cores = 0;

    if (GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) {
        return 0;
    }
    buf = arena_alloc(a, len);
    if (buf == NULL ||
        !GetLogicalProcessorInformationEx(RelationProcessorCore,
                                          (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
        return 0;
    }
    while (off + sizeof(LOGICAL_PROCESSOR_RELATIONSHIP) + sizeof(DWORD) <= len) {
        const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *rec =
            (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *)(buf + off);
        if (rec->Size == 0 || off + rec->Size > len) {
            break; /* malformed: stop rather than read past the end */
        }
        if (rec->Relationship == RelationProcessorCore) {
            cores++;
        }
        off += rec->Size;
    }
    return cores;
}

wp_status sys_snapshot_take(arena *a, sys_snapshot *out)
{
    LARGE_INTEGER freq, q0, q1;
    FILETIME idle, kernel, user;
    PERFORMANCE_INFORMATION perf;
    MEMORYSTATUSEX mem;
    uint64_t page;

    memset(out, 0, sizeof *out);
    if (!QueryPerformanceFrequency(&freq)) {
        return WP_ERR_IO;
    }
    out->qpc_frequency = (uint64_t)freq.QuadPart;

    /* The CPU counters are what the window is about, so they get the QPC bracket. */
    {
        FILETIME now;
        GetSystemTimePreciseAsFileTime(&now);
        out->system_time_100ns = ft_u64(now);
    }
    QueryPerformanceCounter(&q0);
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return WP_ERR_IO;
    }
    QueryPerformanceCounter(&q1);
    out->qpc = (uint64_t)q0.QuadPart + (uint64_t)(q1.QuadPart - q0.QuadPart) / 2u;
    out->idle_100ns = ft_u64(idle);
    out->kernel_100ns = ft_u64(kernel);
    out->user_100ns = ft_u64(user);

    out->logical_processors = (uint32_t)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    out->physical_cores = count_physical_cores(a);
    out->uptime_ms = GetTickCount64();

    /* Many Win32 structs must be told their own size before the call (`cb`, `dwLength`),
     * so newer Windows versions can tell which version of the struct you were built with. */
    memset(&perf, 0, sizeof perf);
    perf.cb = sizeof perf;
    if (!GetPerformanceInfo(&perf, sizeof perf)) {
        return WP_ERR_IO;
    }
    page = perf.PageSize;
    out->page_size_bytes = page;
    out->physical_total_bytes = (uint64_t)perf.PhysicalTotal * page;
    out->physical_available_bytes = (uint64_t)perf.PhysicalAvailable * page;
    out->commit_bytes = (uint64_t)perf.CommitTotal * page;
    out->commit_limit_bytes = (uint64_t)perf.CommitLimit * page;
    out->commit_peak_bytes = (uint64_t)perf.CommitPeak * page;
    out->system_cache_bytes = (uint64_t)perf.SystemCache * page;
    out->kernel_paged_bytes = (uint64_t)perf.KernelPaged * page;
    out->kernel_nonpaged_bytes = (uint64_t)perf.KernelNonpaged * page;
    out->handle_count = perf.HandleCount;
    out->process_count = perf.ProcessCount;
    out->thread_count = perf.ThreadCount;

    memset(&mem, 0, sizeof mem);
    mem.dwLength = sizeof mem;
    if (!GlobalMemoryStatusEx(&mem)) {
        return WP_ERR_IO;
    }
    out->memory_load_pct = mem.dwMemoryLoad;
    return WP_OK;
}
