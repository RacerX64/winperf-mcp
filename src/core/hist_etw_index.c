/*
 * hist_etw_index.c - see hist_etw_index.h.
 */
#include "core/hist_etw_index.h"

#include "core/hist_etw.h"

/* ---- the index of recent ETW rows --------------------------------------------------------- */

/* A hash table over the recent entries ("open addressing with linear probing": a key's home
 * slot comes from its hash; if taken, the next slot is tried). It holds each entry's index + 1.
 * When the oldest entry is reused, its key is removed by "backward shift": the keys after it in
 * its probe run move back, so no lookup ever stops early at a hole it should have passed. */
static uint32_t home(uint32_t pid, uint64_t create)
{
    uint64_t h = (create ^ ((uint64_t)pid * 0x9E3779B97F4A7C15ull)) * 0xBF58476D1CE4E5B9ull;
    return (uint32_t)(h >> 40) & (HIST_ETW_HASH - 1u);
}

static uint32_t lookup_entry(const hist_sampler *s, uint32_t pid, uint64_t create)
{
    uint32_t h = home(pid, create);
    while (s->etw_hash[h] != 0u) {
        uint32_t k = (uint32_t)s->etw_hash[h] - 1u;
        if (s->etw_recent_pid[k] == pid && s->etw_recent_create[k] == create) return k;
        h = (h + 1u) & (HIST_ETW_HASH - 1u);
    }
    return UINT32_MAX;
}

static void hash_remove(hist_sampler *s, uint32_t k)
{
    uint32_t h = home(s->etw_recent_pid[k], s->etw_recent_create[k]), j;
    while (s->etw_hash[h] != 0u && (uint32_t)s->etw_hash[h] - 1u != k) {
        h = (h + 1u) & (HIST_ETW_HASH - 1u);
    }
    if (s->etw_hash[h] == 0u) return;
    s->etw_hash[h] = 0u;
    j = h;
    for (;;) {
        uint32_t m, want;
        j = (j + 1u) & (HIST_ETW_HASH - 1u);
        if (s->etw_hash[j] == 0u) return;
        m = (uint32_t)s->etw_hash[j] - 1u;
        want = home(s->etw_recent_pid[m], s->etw_recent_create[m]);
        /* Move it back into the hole if its home is not in (h, j], cyclically. */
        if ((h <= j) ? (want <= h || want > j) : (want <= h && want > j)) {
            s->etw_hash[h] = s->etw_hash[j];
            s->etw_hash[j] = 0u;
            h = j;
        }
    }
}

/* A row by its absolute number: NULL once it was overwritten. */
hist_event *hist_etw_row_at_abs(const hist_ring *r, uint64_t abs)
{
    const hist_slots *ev = &r->events;
    if (abs < ev->overwritten || abs - ev->overwritten >= ev->count) {
        return NULL;
    }
    return hist_slots_at(ev, (size_t)(abs - ev->overwritten));
}

/* The ETW row of this process among the recent ones, or NULL. */
hist_event *hist_etw_find_recent(const hist_sampler *s, uint32_t pid, uint64_t create)
{
    uint32_t k = lookup_entry(s, pid, create);
    hist_event *e;
    if (k == UINT32_MAX) return NULL;
    e = hist_etw_row_at_abs(s->ring, s->etw_recent_abs[k]);
    /* The row may have been overwritten and its slot reused: check it is still ours. */
    return e != NULL && e->source == HIST_SRC_ETW && e->pid == pid && e->create_100ns == create ? e : NULL;
}

/* A new ETW row, indexed. */
hist_event *hist_etw_push_row(hist_sampler *s, uint32_t pid, uint64_t create)
{
    hist_event *e = hist_slots_push(&s->ring->events);
    uint32_t k = s->etw_recent_next, h;
    if (s->etw_recent_n == HIST_ETW_RECENT) {
        hash_remove(s, k); /* the oldest entry is reused */
    } else {
        s->etw_recent_n++;
    }
    s->etw_recent_pid[k] = pid;
    s->etw_recent_create[k] = create;
    s->etw_recent_abs[k] = s->ring->events.overwritten + s->ring->events.count - 1u;
    h = home(pid, create);
    while (s->etw_hash[h] != 0u) h = (h + 1u) & (HIST_ETW_HASH - 1u);
    s->etw_hash[h] = (uint16_t)(k + 1u);
    s->etw_recent_next = (k + 1u) % HIST_ETW_RECENT;
    e->source = (uint8_t)HIST_SRC_ETW;
    e->pid = pid;
    e->create_100ns = create;
    return e;
}
