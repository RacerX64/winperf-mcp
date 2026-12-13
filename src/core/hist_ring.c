/*
 * hist_ring.c - see hist_ring.h.
 */
#include "core/hist_ring.h"

#include <string.h>

void *hist_slots_push(hist_slots *s)
{
    size_t i;
    unsigned char *p;
    if (s->count == s->cap) {
        i = s->first;                          /* full: reuse the oldest slot */
        s->first = (s->first + 1u) % s->cap;
        s->overwritten++;
    } else {
        i = (s->first + s->count) % s->cap;
        s->count++;
    }
    p = s->data + i * s->size;
    memset(p, 0, s->size);
    return p;
}

void *hist_slots_at(const hist_slots *s, size_t i)
{
    if (i >= s->count) {
        return NULL;
    }
    return s->data + ((s->first + i) % s->cap) * s->size;
}

void *hist_slots_last(const hist_slots *s)
{
    return s->count > 0 ? hist_slots_at(s, s->count - 1u) : NULL;
}

static bool slots_init(hist_slots *s, arena *a, size_t size, size_t cap)
{
    memset(s, 0, sizeof *s);
    s->data = arena_alloc(a, size * cap);
    s->size = size;
    s->cap = cap;
    return s->data != NULL;
}

wp_status hist_ring_init(hist_ring *r, arena *a, uint64_t qpc_frequency)
{
    memset(r, 0, sizeof *r);
    r->qpc_frequency = qpc_frequency;
    if (!slots_init(&r->sys, a, sizeof(hist_sys_row), HIST_SYS_CAP) ||
        !slots_init(&r->proc, a, sizeof(hist_proc_row), HIST_PROC_CAP) ||
        !slots_init(&r->events, a, sizeof(hist_event), HIST_EVENT_CAP) ||
        !slots_init(&r->gaps, a, sizeof(hist_gap), HIST_GAP_CAP) ||
        !slots_init(&r->pev, a, sizeof(hist_pev_period), HIST_PEV_CAP)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

size_t hist_ring_bytes(const hist_ring *r)
{
    return r->sys.size * r->sys.cap + r->proc.size * r->proc.cap +
           r->events.size * r->events.cap + r->gaps.size * r->gaps.cap + r->pev.size * r->pev.cap;
}

void hist_copy_name(char dst[HIST_NAME_MAX], const char *src)
{
    size_t n = strlen(src);
    if (n > HIST_NAME_MAX - 1u) {
        n = HIST_NAME_MAX - 1u;
        /* a UTF-8 continuation byte is 10xxxxxx: step back to the start of that character */
        while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u) {
            n--;
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}
