/*
 * procev_queue.h - the one thing the ETW consumer thread and the service thread share (D18,
 * Phase 7): a fixed ring of slots with two indexes. Pure (no Windows headers): tested with real
 * threads in tests/test_procev_queue.c.
 *
 * Roles (the names are the queue's, not ETW's):
 *   producer  the ETW consumer thread: parses each event and pushes one item
 *   consumer  the service thread: pops everything at each 1 Hz tick
 *
 * Shared, and nothing else: `head` (written by the producer only), `tail` (written by the
 * consumer only) and the slots between them. A slot is written only while it is outside
 * [tail, head) and read only while inside, so the two threads never touch the same slot at the
 * same time; the acquire/release pair on the indexes (atomic32.h) orders the slot's bytes
 * against the index.
 *
 * The queue never blocks. When it is full, the producer drops the item and counts it in its
 * own `procev_producer` (not shared); as soon as a slot is free again, it first pushes one
 * PQ_DROPPED item carrying that count, so the loss reaches the service thread in order, through
 * the queue itself. A count still pending when the producer thread ends is read from its
 * `procev_producer` after the thread has been joined (procev_stop waits for it).
 *
 * Indexes are free-running 32-bit counters (they wrap); a slot is `index % PROCEV_QUEUE_CAP`,
 * which is exact because the capacity is a power of two.
 */
#ifndef WP_CORE_PROCEV_QUEUE_H
#define WP_CORE_PROCEV_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/procev_parse.h"

/* 2 048 slots: at the 248 events a second measured at the peak of a build (COLLECTOR_NOTES 20)
 * that is about 8 s of events, against a drain every second. Memory: 294 920 bytes (288 KiB;
 * 144 bytes an item since the queue time was added, x64), allocated once with the history; the
 * test holds it under 400 KiB. With the history's caps (11 MiB) that stays under DESIGN.md's
 * 12 MiB. */
#define PROCEV_QUEUE_CAP 2048u

typedef enum procev_item_kind {
    PQ_EVENT = 1,      /* `ev` holds a start or a stop */
    PQ_LOST_MARKER,    /* ETW lost events or buffers (ev.lost_opcode) */
    PQ_UNSUPPORTED,    /* a start or stop at a version with no table (id, version) */
    PQ_MALFORMED,      /* a supported version whose bytes did not fit (id, version) */
    PQ_DROPPED         /* `dropped` items did not fit in the queue */
} procev_item_kind;

typedef struct procev_item {
    uint8_t kind;          /* procev_item_kind */
    uint8_t version;       /* PQ_UNSUPPORTED / PQ_MALFORMED: the event's version */
    uint16_t id;           /* PQ_UNSUPPORTED / PQ_MALFORMED: the event's id */
    uint64_t ts_qpc;       /* the event's timestamp (QPC): when it happened */
    uint64_t enq_qpc;      /* when the producer pushed it (QPC): ETW's delay is enq - ts */
    uint64_t dropped;      /* PQ_DROPPED */
    procev_event ev;
} procev_item;

typedef struct procev_queue {
    volatile uint32_t head;              /* next slot to write; the producer writes it */
    volatile uint32_t tail;              /* next slot to read; the consumer writes it */
    procev_item slots[PROCEV_QUEUE_CAP];
} procev_queue;

/* The producer's own counts: touched by the producer thread only, until it has been joined. */
typedef struct procev_producer {
    uint64_t pending_dropped;  /* dropped and not yet reported through the queue */
    uint64_t dropped_total;
    uint64_t pushed_total;
} procev_producer;

/* Empty, with both indexes at `start` (0 in the service; the test starts near the wrap). */
void procev_queue_init(procev_queue *q, uint32_t start);

/* Producer only. false: the queue was full, `item` was dropped and counted in `p`. */
bool procev_queue_push(procev_queue *q, procev_producer *p, const procev_item *item);

/* Consumer only. Copies up to `max` items, oldest first, into `out`; returns how many. */
size_t procev_queue_pop(procev_queue *q, procev_item *out, size_t max);

/*
 * Consumer only. Pops in batches of `batch` items through `buf` and hands each item to `sink`,
 * until the queue is empty or PROCEV_QUEUE_CAP items have been taken: a producer that keeps
 * pushing cannot hold the consumer here longer than one queue's worth. Returns how many.
 * (In C, `void (*sink)(void *ctx, const procev_item *it)` is a pointer to a function: the
 * caller decides what happens to each item, this decides when to stop.)
 */
size_t procev_queue_drain(procev_queue *q, procev_item *buf, size_t batch,
                          void (*sink)(void *ctx, const procev_item *it), void *ctx);

#endif
