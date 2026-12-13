/*
 * procev_queue.c - the single-producer, single-consumer event queue (procev_queue.h). Pure.
 * Tests: tests/test_procev_queue.c (two real threads, millions of items, order and counts).
 *
 * Unsigned arithmetic wraps by definition in C, so `head - tail` is the number of items in the
 * queue even after the counters pass 4 294 967 295 and start again at 0.
 */
#include "core/procev_queue.h"

#include <string.h>

#include "core/atomic32.h"

/* A compile-time check: the slot arithmetic below relies on a power-of-two capacity. */
_Static_assert((PROCEV_QUEUE_CAP & (PROCEV_QUEUE_CAP - 1u)) == 0u, "PROCEV_QUEUE_CAP must be a power of two");

void procev_queue_init(procev_queue *q, uint32_t start)
{
    memset(q, 0, sizeof *q);
    q->head = start;
    q->tail = start;
}

/* Write one item at `head` if a slot is free (the producer's own `head` needs no atomic read). */
static bool put(procev_queue *q, const procev_item *item)
{
    uint32_t head = q->head;
    uint32_t tail = wp_load_acquire_u32(&q->tail); /* the consumer may have freed slots */
    if (head - tail >= PROCEV_QUEUE_CAP) {
        return false;
    }
    q->slots[head % PROCEV_QUEUE_CAP] = *item;
    wp_store_release_u32(&q->head, head + 1u); /* publish: the slot's bytes come first */
    return true;
}

bool procev_queue_push(procev_queue *q, procev_producer *p, const procev_item *item)
{
    if (p->pending_dropped > 0) {
        procev_item d;
        memset(&d, 0, sizeof d);
        d.kind = PQ_DROPPED;
        d.dropped = p->pending_dropped;
        if (!put(q, &d)) {
            p->pending_dropped++;
            p->dropped_total++;
            return false;
        }
        p->pending_dropped = 0;
    }
    if (!put(q, item)) {
        p->pending_dropped++;
        p->dropped_total++;
        return false;
    }
    p->pushed_total++;
    return true;
}

size_t procev_queue_pop(procev_queue *q, procev_item *out, size_t max)
{
    uint32_t tail = q->tail;
    uint32_t head = wp_load_acquire_u32(&q->head); /* the producer may have added items */
    size_t n = 0;
    while (tail != head && n < max) {
        out[n++] = q->slots[tail % PROCEV_QUEUE_CAP];
        tail++;
    }
    wp_store_release_u32(&q->tail, tail); /* free the slots: their bytes were read first */
    return n;
}

size_t procev_queue_drain(procev_queue *q, procev_item *buf, size_t batch,
                          void (*sink)(void *ctx, const procev_item *it), void *ctx)
{
    size_t total = 0, n, i;
    if (batch == 0u) {
        return 0;
    }
    do {
        size_t room = PROCEV_QUEUE_CAP - total;
        n = procev_queue_pop(q, buf, batch < room ? batch : room);
        for (i = 0; i < n; i++) {
            sink(ctx, &buf[i]);
        }
        total += n;
    } while (n == batch && total < PROCEV_QUEUE_CAP);
    return total;
}
