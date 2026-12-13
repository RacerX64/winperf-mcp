/* test_core.c - arena allocator, text sanitising, thread state and wait reason names. */
#include <stdint.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_info.h"
#include "core/text.h"
#include "core/timefmt.h"
#include "support/check.h"

static void test_arena_basic(void)
{
    arena a;
    unsigned char *p, *q;
    size_t i;

    arena_init(&a, 1024u * 1024u);
    p = arena_alloc(&a, 10);
    q = arena_alloc(&a, 10);
    CHECK(p != NULL && q != NULL && p != q);
    CHECK(((uintptr_t)p % 16u) == 0 && ((uintptr_t)q % 16u) == 0);
    for (i = 0; i < 10; i++) {
        CHECK(p[i] == 0); /* zero-filled */
    }
    memset(p, 0xAB, 10);

    /* realloc of the last allocation grows in place */
    q = arena_realloc(&a, q, 10, 100);
    CHECK(q != NULL);
    /* realloc of an older allocation copies */
    {
        unsigned char *p2 = arena_realloc(&a, p, 10, 50);
        CHECK(p2 != NULL && p2 != p && p2[9] == 0xAB && p2[10] == 0);
    }
    /* larger than a default block */
    CHECK(arena_alloc(&a, 200u * 1024u) != NULL);
    arena_free(&a);
    CHECK(a.head == NULL && a.total_bytes == 0);
}

static void test_arena_cap(void)
{
    arena a;
    arena_init(&a, 4096);
    CHECK(arena_alloc(&a, 1000) != NULL);
    CHECK(arena_alloc(&a, 5000) == NULL);    /* over the cap */
    CHECK(arena_alloc(&a, SIZE_MAX) == NULL); /* overflow guard */
    CHECK(a.total_bytes <= 4096);
    arena_free(&a);
}

static void test_text(void)
{
    char out[16];
    bool cut;

    cut = text_sanitize(out, sizeof out, "abc", 3, 64);
    CHECK(!cut && strcmp(out, "abc") == 0);

    cut = text_sanitize(out, sizeof out, "a\nb\x1b" "c\x7f", 6, 64);
    CHECK(!cut && strcmp(out, "a?b?c?") == 0);

    cut = text_sanitize(out, sizeof out, "abcdef", 6, 3);
    CHECK(cut && strcmp(out, "abc") == 0);

    /* "aé" = 61 C3 A9; cutting at 2 bytes must not leave half of the é */
    cut = text_sanitize(out, sizeof out, "a\xc3\xa9", 3, 2);
    CHECK(cut && strcmp(out, "a") == 0);

    /* destination smaller than the text */
    cut = text_sanitize(out, 4, "abcdef", 6, 64);
    CHECK(cut && strcmp(out, "abc") == 0);

    /* embedded zero byte becomes '?' */
    cut = text_sanitize(out, sizeof out, "a\0b", 3, 64);
    CHECK(!cut && strcmp(out, "a?b") == 0);
}

/* FILETIME -> ISO-8601, checked against Python's datetime for the same values. */
static void test_filetime_iso(void)
{
    char buf[32];
    wp_filetime_to_iso(116444736000000000ull, buf, sizeof buf);
    CHECK(strcmp(buf, "1970-01-01T00:00:00.000Z") == 0);
    wp_filetime_to_iso(133000000000000000ull, buf, sizeof buf);
    CHECK(strcmp(buf, "2022-06-18T04:26:40.000Z") == 0);
    wp_filetime_to_iso(134087910092484172ull, buf, sizeof buf);
    CHECK(strcmp(buf, "2025-11-28T08:10:09.248Z") == 0);
    wp_filetime_to_iso(125962560000000000ull, buf, sizeof buf);   /* a leap day */
    CHECK(strcmp(buf, "2000-02-29T00:00:00.000Z") == 0);
    wp_filetime_to_iso(5, buf, sizeof buf);                      /* before 1970: clamped */
    CHECK(strcmp(buf, "1970-01-01T00:00:00.000Z") == 0);
    wp_filetime_to_iso(133000000000000000ull, buf, 5);           /* small buffer: cut, terminated */
    CHECK(strlen(buf) == 4);
}

/* A second copy of the CSwitch page's lists (learn.microsoft.com/windows/win32/etw/cswitch),
 * so a typo in either copy fails. Live output in Phase 3 showed "code 13" and "code 15". */
static void test_thread_names(void)
{
    static const char *const states[] = {"Initialized", "Ready", "Running", "Standby", "Terminated",
                                         "Wait", "Transition", "DeferredReady"};
    static const char *const reasons[] = {
        "Executive", "FreePage", "PageIn", "PoolAllocation", "DelayExecution", "Suspended",
        "UserRequest", "WrExecutive", "WrFreePage", "WrPageIn", "WrPoolAllocation",
        "WrDelayExecution", "WrSuspended", "WrUserRequest", "WrEventPair", "WrQueue",
        "WrLpcReceive", "WrLpcReply", "WrVirtualMemory", "WrPageOut", "WrRendezvous",
        "WrKeyedEvent", "WrTerminated", "WrProcessInSwap", "WrCpuRateControl", "WrCalloutStack",
        "WrKernel", "WrResource", "WrPushLock", "WrMutex", "WrQuantumEnd", "WrDispatchInt",
        "WrPreempted", "WrYieldExecution", "WrFastMutex", "WrGuardedMutex", "WrRundown"};
    uint32_t i;

    CHECK_EQ_INT(sizeof states / sizeof states[0], 8);
    CHECK_EQ_INT(sizeof reasons / sizeof reasons[0], 37);
    for (i = 0; i < 8u; i++) {
        const char *n = pi_thread_state_name(i);
        CHECK(n != NULL && strcmp(n, states[i]) == 0);
    }
    for (i = 0; i < 37u; i++) {
        const char *n = pi_wait_reason_name(i);
        CHECK(n != NULL && strcmp(n, reasons[i]) == 0);
    }
    CHECK(strcmp(pi_wait_reason_name(13), "WrUserRequest") == 0); /* the live "code 13" */
    CHECK(strcmp(pi_wait_reason_name(15), "WrQueue") == 0);       /* the live "code 15" */
    /* past the documented lists: no name, the caller writes "code N" */
    CHECK(pi_thread_state_name(8) == NULL);
    CHECK(pi_wait_reason_name(37) == NULL);
    CHECK(pi_wait_reason_name(255) == NULL);
    CHECK(pi_wait_reason_name(UINT32_MAX) == NULL);
}

int main(void)
{
    test_filetime_iso();
    test_arena_basic();
    test_arena_cap();
    test_text();
    test_thread_names();
    return CHECK_DONE();
}
