/*
 * arena.h - a region ("arena") allocator.
 *
 * Normal C memory management pairs every malloc() with a free(); forgetting one leaks,
 * doing one twice crashes. An arena avoids that: you allocate many small pieces from it
 * during one request, then release *all* of them with a single arena_free(). Nothing
 * allocated from an arena is freed individually.
 *
 * Every request handled by the server gets its own arena (DESIGN.md section 9). The arena
 * also has a hard cap, so a hostile input cannot make the server eat unbounded memory:
 * once the cap is reached, arena_alloc() returns NULL and the request fails cleanly.
 */
#ifndef WP_CORE_ARENA_H
#define WP_CORE_ARENA_H

#include <stddef.h> /* size_t: the unsigned integer type C uses for sizes and counts */

/*
 * A `struct` groups related fields into one type. Here we only *declare* that a struct
 * called arena_block exists; its fields are private to arena.c. Code outside can hold a
 * pointer to one (a pointer is the memory address of a value, written `arena_block *`)
 * but cannot look inside.
 */
typedef struct arena_block arena_block;

typedef struct arena {
    arena_block *head;   /* most recent block; blocks form a linked list */
    size_t total_bytes;  /* bytes obtained from malloc so far, all blocks */
    size_t cap_bytes;    /* hard limit for total_bytes */
} arena;

/* Prepare an empty arena. No memory is taken until the first allocation. */
void arena_init(arena *a, size_t cap_bytes);

/* Allocate `size` bytes, aligned for any type, zero-filled. NULL if the cap is hit. */
void *arena_alloc(arena *a, size_t size);

/*
 * Grow an allocation. Returns a pointer to at least `new_size` bytes whose first
 * min(old_size, new_size) bytes match `ptr`. `ptr` may be NULL (then it is an alloc).
 * The old memory is not released until arena_free(). NULL if the cap is hit.
 */
void *arena_realloc(arena *a, void *ptr, size_t old_size, size_t new_size);

/* Release every block. The arena can be reused afterwards (it is empty again). */
void arena_free(arena *a);

#endif
