/*
 * test_mem.c - the count of bytes our own code holds (core/mem.h): arena blocks and
 * wp_mem_calloc blocks are counted when taken and uncounted when released, exactly; and two
 * threads changing the count at once lose nothing.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* pthreads under -std=c17 (sandbox builds only) */
#endif
#include <stdbool.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/mem.h"
#include "support/check.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

static void test_arena_blocks(void)
{
    uint64_t before = wp_mem_held();
    arena a;
    arena_init(&a, 1024u * 1024u);
    CHECK(wp_mem_held() == before);                  /* no memory before the first allocation */
    CHECK(arena_alloc(&a, 10) != NULL);
    CHECK(wp_mem_held() == before + a.total_bytes);  /* one block, header included */
    CHECK(arena_alloc(&a, 200u * 1024u) != NULL);    /* bigger than a default block: a second one */
    CHECK(wp_mem_held() == before + a.total_bytes);
    CHECK(a.total_bytes > 200u * 1024u);
    arena_free(&a);
    CHECK(wp_mem_held() == before);
    /* The exact-fit block near the cap is counted the same way. */
    arena_init(&a, 70u * 1024u);
    CHECK(arena_alloc(&a, 60u * 1024u) != NULL);
    CHECK(arena_alloc(&a, 5u * 1024u) != NULL);       /* no room for a default block: exact fit */
    CHECK(wp_mem_held() == before + a.total_bytes);
    arena_free(&a);
    CHECK(wp_mem_held() == before);
}

static void test_direct_blocks(void)
{
    uint64_t before = wp_mem_held();
    unsigned char *p = wp_mem_calloc(100, 3);
    unsigned char *q;
    size_t i;
    bool zero = true;
    CHECK(p != NULL);
    if (p == NULL) return;
    for (i = 0; i < 300; i++) zero = zero && p[i] == 0;
    CHECK(zero);
    CHECK(((uintptr_t)p & 15u) == 0);              /* aligned like malloc's */
    CHECK(wp_mem_held() == before + 300u + 16u);   /* the size plus its 16-byte header */
    q = wp_mem_calloc(1, 5);
    CHECK(q != NULL && wp_mem_held() == before + 316u + 21u);
    wp_mem_free(p);
    CHECK(wp_mem_held() == before + 21u);
    wp_mem_free(q);
    wp_mem_free(NULL);
    CHECK(wp_mem_held() == before);
    CHECK(wp_mem_calloc(SIZE_MAX / 2u, 4u) == NULL); /* the size would overflow */
    CHECK(wp_mem_held() == before);
}

#define ROUNDS 1000000u

#if defined(_WIN32)
static DWORD WINAPI churn(LPVOID arg)
#else
static void *churn(void *arg)
#endif
{
    uint32_t i;
    (void)arg;
    for (i = 0; i < ROUNDS; i++) {
        wp_mem_counted(48u);
        wp_mem_released(48u);
        wp_mem_counted(1u);
    }
#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

/* Two threads, each adding 1 net byte a million times: exactly two million in the end. */
static void test_two_threads(void)
{
    uint64_t before = wp_mem_held();
#if defined(_WIN32)
    HANDLE t = CreateThread(NULL, 0, churn, NULL, 0, NULL);
    CHECK(t != NULL);
    if (t == NULL) return;
    (void)churn(NULL);
    CHECK(WaitForSingleObject(t, 60000) == WAIT_OBJECT_0);
    CloseHandle(t);
#else
    pthread_t t;
    if (pthread_create(&t, NULL, churn, NULL) != 0) {
        CHECK(false);
        return;
    }
    (void)churn(NULL);
    (void)pthread_join(t, NULL);
#endif
    CHECK(wp_mem_held() == before + 2u * ROUNDS);
    wp_mem_released(2u * ROUNDS);
    CHECK(wp_mem_held() == before);
}

int main(void)
{
    test_arena_blocks();
    test_direct_blocks();
    test_two_threads();
    return CHECK_DONE();
}
