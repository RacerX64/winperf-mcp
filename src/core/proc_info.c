/* proc_info.c - the pure part of proc_info.h. */
#include "core/proc_info.h"

const char *pi_stage_name(pi_stage s)
{
    switch (s) {
    case PI_STAGE_DONE: return "done";
    case PI_STAGE_OPEN_PROCESS: return "OpenProcess(PROCESS_QUERY_INFORMATION)";
    case PI_STAGE_OPEN_THREAD: return "OpenThread";
    case PI_STAGE_START_ADDRESS: return "NtQueryInformationThread(ThreadQuerySetWin32StartAddress)";
    case PI_STAGE_MAPPED_FILE: return "GetMappedFileNameW";
    case PI_STAGE_UNAVAILABLE: return "NtQueryInformationThread not available";
    }
    return "?";
}

/* Values from the GetPriorityClass page (Microsoft Learn); proc_info_win.c checks them. */
const char *pi_priority_name(uint32_t priority_class)
{
    switch (priority_class) {
    case 0x40u: return "Idle";
    case 0x4000u: return "BelowNormal";
    case 0x20u: return "Normal";
    case 0x8000u: return "AboveNormal";
    case 0x80u: return "High";
    case 0x100u: return "Realtime";
    }
    return NULL;
}

/*
 * Thread states and wait reasons: the kernel's KTHREAD_STATE and KWAIT_REASON values, as
 * Microsoft lists them for the CSwitch ETW event (learn.microsoft.com/windows/win32/etw/
 * cswitch, OldThreadState and OldThreadWaitReason, read 2026-11-27). The process snapshot
 * reports the same kernel values (COLLECTOR_NOTES section 8).
 *
 * C note: `static const char *const names[]` is an array of pointers to string literals.
 * `static` inside a function means the array is built once, when the program loads, not
 * on every call; the two `const`s mean neither the pointers nor the text can be changed.
 */
const char *pi_thread_state_name(uint32_t state)
{
    static const char *const names[] = {"Initialized", "Ready", "Running", "Standby",
                                        "Terminated", "Wait", "Transition", "DeferredReady"};
    return state < sizeof names / sizeof names[0] ? names[state] : NULL;
}

/* 0-36 as listed on the CSwitch page. The page's 37 is MaximumWaitReason, the end marker
 * of an older kernel; newer kernels use 37 and up for real reasons that Microsoft does not
 * document, so those stay "code N". */
const char *pi_wait_reason_name(uint32_t wait_reason)
{
    static const char *const names[] = {
        "Executive", "FreePage", "PageIn", "PoolAllocation", "DelayExecution",          /* 0-4 */
        "Suspended", "UserRequest", "WrExecutive", "WrFreePage", "WrPageIn",             /* 5-9 */
        "WrPoolAllocation", "WrDelayExecution", "WrSuspended", "WrUserRequest",          /* 10-13 */
        "WrEventPair", "WrQueue", "WrLpcReceive", "WrLpcReply", "WrVirtualMemory",       /* 14-18 */
        "WrPageOut", "WrRendezvous", "WrKeyedEvent", "WrTerminated", "WrProcessInSwap",  /* 19-23 */
        "WrCpuRateControl", "WrCalloutStack", "WrKernel", "WrResource", "WrPushLock",    /* 24-28 */
        "WrMutex", "WrQuantumEnd", "WrDispatchInt", "WrPreempted", "WrYieldExecution",   /* 29-33 */
        "WrFastMutex", "WrGuardedMutex", "WrRundown",                                    /* 34-36 */
    };
    return wait_reason < sizeof names / sizeof names[0] ? names[wait_reason] : NULL;
}
