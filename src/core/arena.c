/*
 * arena.c - see arena.h.
 *
 * Layout: each block is one malloc() holding a small header followed by usable bytes.
 * Allocation is "bump the offset": hand out the next free bytes of the current block, and
 * start a new block when it is full.
 */
#include "core/arena.h"

#include "core/mem.h" /* every block is counted: wp_mem_held() */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_ALIGN 16u                   /* enough for any built-in type on x64 */
#define ARENA_DEFAULT_BLOCK (64u * 1024u) /* most requests fit in one block */

struct arena_block {
    arena_block *prev; /* the block allocated before this one, or NULL */
    size_t size;       /* usable bytes after the header */
    size_t used;       /* bytes handed out so far */
    /* usable bytes follow; data() below computes where they start */
};

/* Size of the header rounded up so that the data area starts aligned. */
static size_t header_size(void)
{
    return (sizeof(arena_block) + (ARENA_ALIGN - 1)) & ~(size_t)(ARENA_ALIGN - 1);
}

/* A pointer to the first usable byte. `(unsigned char *)` lets us count in bytes. */
static unsigned char *block_data(arena_block *b)
{
    return (unsigned char *)b + header_size();
}

static size_t round_up(size_t n)
{
    return (n + (ARENA_ALIGN - 1)) & ~(size_t)(ARENA_ALIGN - 1);
}

void arena_init(arena *a, size_t cap_bytes)
{
    a->head = NULL;
    a->total_bytes = 0;
    a->cap_bytes = cap_bytes;
}

static arena_block *new_block(arena *a, size_t min_usable)
{
    size_t usable = min_usable > ARENA_DEFAULT_BLOCK ? min_usable : ARENA_DEFAULT_BLOCK;
    size_t bytes;
    arena_block *b;

    /* Every addition is checked for overflow before it happens: SIZE_MAX is the
     * largest size_t, and unsigned arithmetic silently wraps around past it. */
    if (usable > SIZE_MAX - header_size()) {
        return NULL;
    }
    bytes = header_size() + usable;
    if (bytes > a->cap_bytes - a->total_bytes) {
        /* Not enough room left under the cap for a default-size block; try an exact fit. */
        usable = min_usable;
        bytes = header_size() + usable;
        if (bytes > a->cap_bytes - a->total_bytes) {
            return NULL;
        }
    }
    b = malloc(bytes);
    if (b == NULL) {
        return NULL;
    }
    wp_mem_counted(bytes);
    b->prev = a->head;
    b->size = usable;
    b->used = 0;
    a->head = b;
    a->total_bytes += bytes;
    return b;
}

void *arena_alloc(arena *a, size_t size)
{
    arena_block *b = a->head;
    size_t need;
    unsigned char *p;

    if (size == 0) {
        size = 1; /* always return a distinct, usable pointer */
    }
    if (size > SIZE_MAX - ARENA_ALIGN) {
        return NULL;
    }
    need = round_up(size);

    if (b == NULL || b->size - b->used < need) {
        b = new_block(a, need);
        if (b == NULL) {
            return NULL;
        }
    }
    p = block_data(b) + b->used;
    b->used += need;
    memset(p, 0, need);
    return p;
}

void *arena_realloc(arena *a, void *ptr, size_t old_size, size_t new_size)
{
    void *fresh;

    if (ptr == NULL) {
        return arena_alloc(a, new_size);
    }
    if (new_size <= old_size) {
        return ptr; /* shrinking: keep the same memory */
    }

    /* Fast path: if `ptr` was the last thing allocated in the current block and the block
     * has room, just extend it in place. */
    if (a->head != NULL) {
        arena_block *b = a->head;
        unsigned char *last_end = block_data(b) + b->used;
        size_t old_rounded = round_up(old_size == 0 ? 1 : old_size);
        if ((unsigned char *)ptr + old_rounded == last_end && new_size <= SIZE_MAX - ARENA_ALIGN) {
            size_t new_rounded = round_up(new_size);
            size_t extra = new_rounded - old_rounded;
            if (b->size - b->used >= extra) {
                memset(last_end, 0, extra);
                b->used += extra;
                return ptr;
            }
        }
    }

    fresh = arena_alloc(a, new_size);
    if (fresh == NULL) {
        return NULL;
    }
    memcpy(fresh, ptr, old_size);
    return fresh;
}

void arena_free(arena *a)
{
    arena_block *b = a->head;
    while (b != NULL) {
        arena_block *prev = b->prev;
        wp_mem_released(header_size() + b->size);
        free(b);
        b = prev;
    }
    a->head = NULL;
    a->total_bytes = 0;
}
