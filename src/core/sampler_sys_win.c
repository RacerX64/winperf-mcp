/*
 * sampler_sys_win.c - see sampler_sys.h. Win32 only.
 */
#include "core/sampler_sys.h"

#include <windows.h>
#include <psapi.h> /* GetPerformanceInfo */

#include <string.h>

static uint64_t ft_u64(FILETIME ft)
{
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

wp_status sampler_sys_take(sampler_sys *out)
{
    LARGE_INTEGER freq, q0, q1;
    FILETIME now, idle, kernel, user;
    PERFORMANCE_INFORMATION perf;
    uint64_t page;

    memset(out, 0, sizeof *out);
    if (!QueryPerformanceFrequency(&freq)) {
        return WP_ERR_IO;
    }
    out->qpc_frequency = (uint64_t)freq.QuadPart;
    out->logical_processors = (uint32_t)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    GetSystemTimePreciseAsFileTime(&now);
    out->system_time_100ns = ft_u64(now);
    QueryPerformanceCounter(&q0);
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return WP_ERR_IO;
    }
    QueryPerformanceCounter(&q1);
    out->qpc = (uint64_t)q0.QuadPart + (uint64_t)(q1.QuadPart - q0.QuadPart) / 2u;
    out->idle_100ns = ft_u64(idle);
    out->kernel_100ns = ft_u64(kernel);
    out->user_100ns = ft_u64(user);

    memset(&perf, 0, sizeof perf);
    perf.cb = sizeof perf;
    if (!GetPerformanceInfo(&perf, sizeof perf)) {
        return WP_ERR_IO;
    }
    page = perf.PageSize;
    out->available_bytes = (uint64_t)perf.PhysicalAvailable * page;
    out->commit_bytes = (uint64_t)perf.CommitTotal * page;
    out->commit_limit_bytes = (uint64_t)perf.CommitLimit * page;
    return WP_OK;
}

uint64_t sampler_thread_cycles(void)
{
    ULONG64 cycles = 0;
    if (!QueryThreadCycleTime(GetCurrentThread(), &cycles)) {
        return 0;
    }
    return (uint64_t)cycles;
}

void sampler_now(uint64_t *qpc, uint64_t *wall_100ns)
{
    LARGE_INTEGER q;
    FILETIME now;
    GetSystemTimePreciseAsFileTime(&now);
    QueryPerformanceCounter(&q);
    *qpc = (uint64_t)q.QuadPart;
    *wall_100ns = ft_u64(now);
}
