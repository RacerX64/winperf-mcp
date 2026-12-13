/*
 * test_svc_pending.c - the SCM handler's request word (src/svc/svc_pending.h): a request is a bit,
 * not a count (owner, 2026-12-01). Reloads that arrive while one is being handled collapse into
 * exactly one re-read afterwards.
 *
 * 1. In one thread, step by step: take (a reload) -> during the "work", many reloads -> take gives
 *    exactly one more -> take gives nothing.
 * 2. With two real threads: a "handler" thread sends a burst of reloads only while the service
 *    thread is inside a reload; the service thread then must see exactly one follow-up reload,
 *    every round, for many rounds. Other flags sent in the same burst are not lost.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* pthreads under -std=c17 (sandbox builds only) */
#endif
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "svc/svc_pending.h"
#include "support/check.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

#define ROUNDS 2000u
#define BURST 500u

static void test_steps(void)
{
    volatile uint32_t word = 0;
    uint32_t i, f, reloads_handled = 0;

    svc_pending_set(&word, SVC_PEND_RELOAD);              /* the first request */
    f = svc_pending_take(&word);                           /* the thread takes it... */
    CHECK(f == SVC_PEND_RELOAD);
    reloads_handled++;
    for (i = 0; i < 1000u; i++) {                          /* ...and while it re-reads, 1 000 more */
        svc_pending_set(&word, SVC_PEND_RELOAD);
    }
    svc_pending_set(&word, SVC_PEND_TIME);                 /* another request in the same burst */
    f = svc_pending_take(&word);
    CHECK(f == (SVC_PEND_RELOAD | SVC_PEND_TIME));         /* exactly one more reload, the other kept */
    reloads_handled++;
    CHECK(svc_pending_take(&word) == 0u);                  /* and then nothing */
    CHECK(reloads_handled == 2u);
    CHECK(SVC_CONTROL_RELOAD >= 128u && SVC_CONTROL_RELOAD <= 255u); /* Learn: the user-defined range */
}

/* ---- two threads ---------------------------------------------------------------------------- */

typedef struct shared {
    volatile uint32_t word;   /* the request word under test */
    volatile uint32_t phase;  /* round * 2 + 1 while the service thread is inside a reload */
    volatile uint32_t sent;   /* bursts sent (the handler thread's progress) */
} shared;

#if defined(_WIN32)
static DWORD WINAPI handler_main(LPVOID arg)
#else
static void *handler_main(void *arg)
#endif
{
    shared *s = arg;
    uint32_t round;
    for (round = 0; round < ROUNDS; round++) {
        uint32_t i;
        while (wp_load_acquire_u32(&s->phase) != round * 2u + 1u) { /* wait: reload in progress */
#if defined(_WIN32)
            YieldProcessor();
#else
            sched_yield();
#endif
        }
        for (i = 0; i < BURST; i++) {
            svc_pending_set(&s->word, SVC_PEND_RELOAD);
        }
        if (round % 7u == 0u) {
            svc_pending_set(&s->word, SVC_PEND_TIME);
        }
        wp_store_release_u32(&s->sent, round + 1u);
    }
#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

static void test_two_threads(void)
{
    shared *s = calloc(1, sizeof *s);
    uint32_t round, wrong = 0, time_seen = 0;
#if defined(_WIN32)
    HANDLE t;
#else
    pthread_t t;
#endif
    CHECK(s != NULL);
    if (s == NULL) return;
#if defined(_WIN32)
    t = CreateThread(NULL, 0, handler_main, s, 0, NULL);
    CHECK(t != NULL);
    if (t == NULL) return;
#else
    if (pthread_create(&t, NULL, handler_main, s) != 0) {
        CHECK(false);
        return;
    }
#endif
    for (round = 0; round < ROUNDS; round++) {
        uint32_t f;
        svc_pending_set(&s->word, SVC_PEND_RELOAD);           /* a reload request arrives */
        f = svc_pending_take(&s->word);                        /* the service thread takes it */
        if ((f & SVC_PEND_RELOAD) == 0) wrong++;
        wp_store_release_u32(&s->phase, round * 2u + 1u);     /* inside the reload now */
        while (wp_load_acquire_u32(&s->sent) != round + 1u) {  /* the burst arrives meanwhile */
#if defined(_WIN32)
            YieldProcessor();
#else
            sched_yield();
#endif
        }
        wp_store_release_u32(&s->phase, round * 2u + 2u);     /* reload done */
        f = svc_pending_take(&s->word);
        if ((f & SVC_PEND_RELOAD) == 0) wrong++;               /* exactly one follow-up... */
        if ((f & SVC_PEND_TIME) != 0) time_seen++;
        f = svc_pending_take(&s->word);
        if (f != 0u) wrong++;                                  /* ...and no second one */
    }
#if defined(_WIN32)
    CHECK(WaitForSingleObject(t, 60000) == WAIT_OBJECT_0);
    CloseHandle(t);
#else
    CHECK(pthread_join(t, NULL) == 0);
#endif
    (void)fprintf(stderr, "  %u rounds of %u reloads during a reload: %u wrong, other flag kept %u of %u times\n",
                  ROUNDS, BURST, wrong, time_seen, (ROUNDS + 6u) / 7u);
    CHECK(wrong == 0u);
    CHECK(time_seen == (ROUNDS + 6u) / 7u);
    free(s);
}

int main(void)
{
    test_steps();
    test_two_threads();
    return CHECK_DONE();
}
