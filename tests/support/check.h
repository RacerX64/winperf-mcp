/*
 * check.h - a minimal test harness. Each test file is its own executable; ctest runs them.
 *
 *   CHECK(cond)        record a failure (with file:line) if cond is false, keep going
 *   CHECK_EQ_INT(a, b) same, printing both values
 *   CHECK_DONE()       return value for main(): 0 if every check passed
 *
 * Test output goes to stderr; tests never write to stdout.
 */
#ifndef WP_TESTS_CHECK_H
#define WP_TESTS_CHECK_H

#include <stdio.h>

/* `static` at file level makes a variable private to one .c file; each test executable
 * has exactly one of these counters. */
static int check_failures = 0;
static int check_count = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        check_count++;                                                           \
        if (!(cond)) {                                                           \
            check_failures++;                                                    \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

#define CHECK_EQ_INT(a, b)                                                       \
    do {                                                                         \
        long long check_a_ = (long long)(a);                                     \
        long long check_b_ = (long long)(b);                                     \
        check_count++;                                                           \
        if (check_a_ != check_b_) {                                              \
            check_failures++;                                                    \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s == %s (%lld vs %lld)\n", \
                          __FILE__, __LINE__, #a, #b, check_a_, check_b_);       \
        }                                                                        \
    } while (0)

#define CHECK_DONE()                                                             \
    ((void)fprintf(stderr, "%d checks, %d failed\n", check_count, check_failures), \
     check_failures == 0 ? 0 : 1)

#endif
