/*
 * test_procev_queue.c - the ETW event queue (src/core/procev_queue.h, D18).
 *
 * Single-thread checks: full queue, drops counted and reported in order, the 32-bit indexes
 * wrapping. Then the stress test the owner asked for (2026-12-01): a real producer thread and a
 * real consumer thread, millions of items numbered 1, 2, 3, ..., checked on arrival:
 *   - order: every item received carries a higher number than the one before;
 *   - counts: received + dropped (through PQ_DROPPED items, plus what is still pending when the
 *     producer has been joined) = sent, exactly;
 *   - a gap in the numbers is fully explained by the PQ_DROPPED item that arrives in its place.
 * Run twice: a consumer that keeps up, and one that pauses so the queue overflows. Under the
 * asan preset AddressSanitizer checks every slot access; in the sandbox it also runs under
 * ThreadSanitizer, which reports any access the two threads make without ordering.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* nanosleep and pthreads under -std=c17 (sandbox builds only) */
#endif
#include <stdlib.h>
#include <string.h>

#include "core/atomic32.h"
#include "core/procev_queue.h"
#include "support/check.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef HANDLE thread_t;
static void pause_ms(unsigned ms) { Sleep(ms); }
#else
#include <pthread.h>
#include <time.h>
typedef pthread_t thread_t;
static void pause_ms(unsigned ms)
{
    struct timespec t;
    t.tv_sec = (time_t)(ms / 1000u);
    t.tv_nsec = (long)(ms % 1000u) * 1000000L;
    (void)nanosleep(&t, NULL);
}
#endif

#define STRESS_ITEMS 3000000u
#define POP_BATCH 256u

static procev_item make(uint64_t n)
{
    procev_item it;
    memset(&it, 0, sizeof it);
    it.kind = PQ_EVENT;
    it.ts_qpc = n;
    it.ev.seq = n;
    it.ev.pid = (uint32_t)n;
    return it;
}

static void test_single_thread(void)
{
    /* A `static` local lives for the whole program, not on the stack: the queue is ~300 KiB. */
    static procev_queue q;
    static procev_item out[PROCEV_QUEUE_CAP + 8u];
    procev_producer p;
    uint32_t i;
    size_t n;

    CHECK(sizeof(procev_queue) < 400u * 1024u); /* the memory figure in procev_queue.h */
    (void)fprintf(stderr, "  procev_queue: %zu bytes, item %zu bytes\n", sizeof(procev_queue), sizeof(procev_item));

    /* start 5 below the wrap of the 32-bit indexes */
    procev_queue_init(&q, 0xFFFFFFFFu - 4u);
    memset(&p, 0, sizeof p);
    for (i = 1; i <= PROCEV_QUEUE_CAP; i++) {
        procev_item it = make(i);
        CHECK(procev_queue_push(&q, &p, &it));
    }
    {
        procev_item it = make(PROCEV_QUEUE_CAP + 1u); /* full: dropped and counted */
        CHECK(!procev_queue_push(&q, &p, &it));
        it = make(PROCEV_QUEUE_CAP + 2u);
        CHECK(!procev_queue_push(&q, &p, &it));
    }
    CHECK(p.pending_dropped == 2u && p.dropped_total == 2u && p.pushed_total == PROCEV_QUEUE_CAP);

    n = procev_queue_pop(&q, out, 10);
    CHECK(n == 10u && out[0].ev.seq == 1u && out[9].ev.seq == 10u);
    {
        procev_item it = make(PROCEV_QUEUE_CAP + 3u); /* the drop report goes first, then the item */
        CHECK(procev_queue_push(&q, &p, &it));
    }
    CHECK(p.pending_dropped == 0u);
    n = procev_queue_pop(&q, out, sizeof out / sizeof out[0]);
    CHECK(n == PROCEV_QUEUE_CAP - 10u + 2u);
    CHECK(out[0].ev.seq == 11u && out[n - 3u].ev.seq == PROCEV_QUEUE_CAP);
    CHECK(out[n - 2u].kind == PQ_DROPPED && out[n - 2u].dropped == 2u);
    CHECK(out[n - 1u].kind == PQ_EVENT && out[n - 1u].ev.seq == PROCEV_QUEUE_CAP + 3u);
    CHECK(q.head == q.tail && q.head < 0x1000u); /* wrapped past 0 */
    CHECK(procev_queue_pop(&q, out, 4) == 0u);
}

/* ---- two threads ---------------------------------------------------------------------------- */

typedef struct stress {
    procev_queue q;
    procev_producer p;        /* the producer's own; read by main only after the join */
    unsigned consumer_pause_every; /* 0: never pause */
    volatile uint32_t done;   /* set by the producer after its last push (release) */
    /* consumer results */
    uint64_t received, dropped_seen, order_errors, gap_errors, last;
} stress;

#if defined(_WIN32)
static DWORD WINAPI producer_main(LPVOID arg)
#else
static void *producer_main(void *arg)
#endif
{
    stress *s = arg;
    uint64_t n;
    for (n = 1; n <= STRESS_ITEMS; n++) {
        procev_item it = make(n);
        (void)procev_queue_push(&s->q, &s->p, &it);
    }
    wp_store_release_u32(&s->done, 1u);
#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

static void consume(stress *s, const procev_item *it, uint64_t *pending_gap)
{
    if (it->kind == PQ_DROPPED) {
        s->dropped_seen += it->dropped;
        *pending_gap += it->dropped; /* explains the next gap */
        return;
    }
    if (it->ev.seq <= s->last) {
        s->order_errors++;
    }
    if (it->ev.seq != s->last + 1u + *pending_gap) {
        s->gap_errors++;
    }
    *pending_gap = 0;
    s->last = it->ev.seq;
    s->received++;
}

static void run_stress(stress *s, unsigned pause_every)
{
    static procev_item batch[POP_BATCH];
    thread_t t;
    uint64_t pops = 0, pending_gap = 0;
    procev_queue_init(&s->q, 0);
    memset(&s->p, 0, sizeof s->p);
    s->consumer_pause_every = pause_every;
    s->done = 0;
    s->received = s->dropped_seen = s->order_errors = s->gap_errors = s->last = 0;

#if defined(_WIN32)
    t = CreateThread(NULL, 0, producer_main, s, 0, NULL);
    CHECK(t != NULL);
    if (t == NULL) return;
#else
    if (pthread_create(&t, NULL, producer_main, s) != 0) {
        CHECK(false);
        return;
    }
#endif
    for (;;) {
        uint32_t finished = wp_load_acquire_u32(&s->done); /* read BEFORE the pop: then an empty pop is final */
        size_t n = procev_queue_pop(&s->q, batch, POP_BATCH), i;
        for (i = 0; i < n; i++) {
            consume(s, &batch[i], &pending_gap);
        }
        if (n == 0 && finished) {
            break;
        }
        if (pause_every != 0 && ++pops % pause_every == 0) {
            pause_ms(1);
        }
    }
#if defined(_WIN32)
    CHECK(WaitForSingleObject(t, 60000) == WAIT_OBJECT_0);
    CloseHandle(t);
#else
    CHECK(pthread_join(t, NULL) == 0);
#endif
    /* joined: the producer's own counts are safe to read now */
    s->dropped_seen += s->p.pending_dropped;
    (void)fprintf(stderr, "  stress, pause every %u pops: received %llu, dropped %llu (producer counted %llu), "
                          "order errors %llu, unexplained gaps %llu\n",
                  pause_every, (unsigned long long)s->received, (unsigned long long)s->dropped_seen,
                  (unsigned long long)s->p.dropped_total, (unsigned long long)s->order_errors,
                  (unsigned long long)s->gap_errors);
    CHECK(s->order_errors == 0u);
    CHECK(s->gap_errors == 0u); /* drops at the very end leave no gap: they are in pending_dropped */
    CHECK(s->received + s->dropped_seen == STRESS_ITEMS);
    CHECK(s->dropped_seen == s->p.dropped_total);
    CHECK(s->received == s->p.pushed_total);
}

static void test_two_threads(void)
{
    stress *s = calloc(1, sizeof *s);
    CHECK(s != NULL);
    if (s == NULL) return;
    run_stress(s, 0);   /* a consumer that keeps up (drops possible, all accounted for) */
    run_stress(s, 64);  /* a consumer that pauses: the queue overflows */
    CHECK(s->dropped_seen > 0u);
    free(s);
}

/* procev_queue_drain: everything queued, in order, through the sink; and bounded: a producer
 * that keeps pushing (here the sink itself pushes one item for each it takes) cannot keep the
 * consumer draining for more than one queue's worth. */
typedef struct drain_ctx {
    procev_queue *q;
    procev_producer prod;
    uint64_t next_expected, taken, refill;
    bool in_order;
} drain_ctx;

static void sink(void *ctx, const procev_item *it)
{
    drain_ctx *d = ctx;
    d->in_order = d->in_order && it->ts_qpc == d->next_expected;
    d->next_expected++;
    d->taken++;
    if (d->refill > 0u) {
        procev_item more = make(d->refill++);
        (void)procev_queue_push(d->q, &d->prod, &more);
    }
}

static void test_drain(void)
{
    static procev_queue q;
    static procev_item buf[64];
    drain_ctx d;
    uint64_t i;
    procev_queue_init(&q, 0);
    memset(&d, 0, sizeof d);
    d.q = &q;
    d.in_order = true;
    for (i = 0; i < 500u; i++) {
        procev_item it = make(i);
        CHECK(procev_queue_push(&q, &d.prod, &it));
    }
    CHECK_EQ_INT(procev_queue_drain(&q, buf, 64, sink, &d), 500);
    CHECK(d.in_order && d.taken == 500u);
    CHECK_EQ_INT(procev_queue_pop(&q, buf, 64), 0);

    /* The bound: a full queue, refilled as fast as it is drained. */
    for (i = 0; i < PROCEV_QUEUE_CAP; i++) {
        procev_item it = make(500u + i);
        CHECK(procev_queue_push(&q, &d.prod, &it));
    }
    d.refill = 500u + PROCEV_QUEUE_CAP;
    CHECK_EQ_INT(procev_queue_drain(&q, buf, 64, sink, &d), PROCEV_QUEUE_CAP);
    CHECK(d.in_order && d.prod.dropped_total == 0u);
    CHECK_EQ_INT(procev_queue_pop(&q, buf, 64), 64); /* the "producer" kept it full: still there */
}

int main(void)
{
    test_single_thread();
    test_drain();
    test_two_threads();
    return CHECK_DONE();
}
