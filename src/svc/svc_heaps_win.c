/*
 * svc_heaps_win.c - see svc_heaps.h.
 *
 * Microsoft Learn, read 2026-12-01: GetProcessHeaps returns the number of heaps and fills the
 * buffer with up to the number given (more heaps than room: the return value is larger; 0 is a
 * failure). HeapSummary(heap, 0, &summary) fills HEAP_SUMMARY (cb, cbAllocated, cbCommitted,
 * cbReserved, cbMaxReserve; cb set to its size first); it needs Windows 10 build 20348, so it is
 * looked up at run time and its absence reported, never assumed.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string.h>

#include "svc/svc_heaps.h"

/* HEAP_SUMMARY as Learn gives it, under our own name: older SDK headers do not declare it. */
typedef struct wp_heap_summary {
    DWORD cb;
    SIZE_T cbAllocated;
    SIZE_T cbCommitted;
    SIZE_T cbReserved;
    SIZE_T cbMaxReserve;
} wp_heap_summary;

/* A pointer to a function with HeapSummary's signature (WINAPI: the Windows calling
 * convention), filled from kernel32 at run time. */
typedef BOOL(WINAPI *heap_summary_fn)(HANDLE, DWORD, wp_heap_summary *);

/* One heap's summary. A heap that another part of the process destroys after GetProcessHeaps
 * listed it can make the call fail or fault (Learn: the handles may go stale); MSVC's
 * structured exception handling (__try/__except) turns that fault, an access violation, into
 * a failed read. Only that one: any other exception goes on as if we were not here
 * (EXCEPTION_CONTINUE_SEARCH), so nothing else is hidden. */
static bool summarise(heap_summary_fn fn, HANDLE heap, wp_heap_summary *s)
{
    BOOL ok = FALSE;
    memset(s, 0, sizeof *s);
    s->cb = (DWORD)sizeof *s;
#if defined(_MSC_VER)
    __try {
        ok = fn(heap, 0, s);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        ok = FALSE;
    }
#else
    ok = fn(heap, 0, s);
#endif
    return ok != FALSE;
}

void svc_heaps_read(svc_heaps *out)
{
    HANDLE heaps[SVC_HEAPS_MAX];
    HANDLE def = GetProcessHeap();
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    heap_summary_fn fn = NULL;
    DWORD n, i;

    memset(out, 0, sizeof *out);
    if (k32 != NULL) {
        /* GetProcAddress returns a generic function pointer; as in proc_snapshot_win.c, the
         * cast goes through a pointer-sized integer to the real signature. */
        fn = (heap_summary_fn)(uintptr_t)GetProcAddress(k32, "HeapSummary");
    }
    out->available = fn != NULL;
    if (fn == NULL) {
        return;
    }
    n = GetProcessHeaps(SVC_HEAPS_MAX, heaps);
    out->count = (uint32_t)n;
    out->truncated = n > SVC_HEAPS_MAX;
    if (n > SVC_HEAPS_MAX) {
        n = SVC_HEAPS_MAX;
    }
    for (i = 0; i < n; i++) {
        wp_heap_summary s;
        if (!summarise(fn, heaps[i], &s)) {
            continue;
        }
        out->read++;
        out->allocated += s.cbAllocated;
        out->committed += s.cbCommitted;
        if (heaps[i] == def) {
            out->default_allocated = s.cbAllocated;
            out->default_committed = s.cbCommitted;
        } else if (s.cbCommitted > out->largest_other_committed) {
            out->largest_other = (uintptr_t)heaps[i];
            out->largest_other_allocated = s.cbAllocated;
            out->largest_other_committed = s.cbCommitted;
        }
    }
}
