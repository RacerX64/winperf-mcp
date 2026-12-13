/*
 * fuzz_main.c - a small built-in fuzz driver for builds without libFuzzer.
 *
 * It starts from the target's seed messages (fuzz_seed, fuzz_target.h), applies random
 * edits (flip bits, insert JSON tokens and zero bytes, cut, duplicate, splice two seeds)
 * and runs each result through LLVMFuzzerTestOneInput. The random generator is seeded, so a run can be repeated exactly.
 *
 *   fuzz_server                  20 000 runs, seed 1 (what ctest and CI run; fuzz_pipe alike)
 *   fuzz_server -runs=1000000 -seed=7
 *   fuzz_server crash-file ...   replay saved inputs once each
 *
 * See tests/fuzz/README.md for the libFuzzer build, which explores much further.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuzz/fuzz_target.h"

#define MAX_LEN 8192

static const char *const tokens[] = {
    "{", "}", "[", "]", ",", ":", "\"", "\\", "\\u0000", "\\ud800", "\n", "\r\n", "null", "true",
    "1e999", "-0", "18446744073709551616", "\"_meta\"", "\"params\"", "\"id\"", "\"method\"",
    "\"io.modelcontextprotocol/protocolVersion\"", "\"2026-07-28\"", "\"tools/call\"",
    "\"initialize\"", "\"arguments\"", "\xff", "\xc3\xa9", "\xf0\x9f\x98\x80",
    /* pipe protocol (fuzz_pipe.c) */
    "\"v\":1", "\"v\":2", "\"type\"", "\"call\"", "\"hello\"", "\"ctx\"", "\"foreground_pid\"",
    "\"build_id\"", "4294967296", "\"include_arguments\":true", "\"startup_items\"",
};

/* xorshift64: a tiny, fast pseudo-random generator; the same seed gives the same sequence. */
static unsigned long long rng_state = 1;
static unsigned long long rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}
static size_t below(size_t n) { return n == 0 ? 0 : (size_t)(rnd() % n); }

static size_t insert(unsigned char *buf, size_t len, size_t at, const void *src, size_t n)
{
    if (len + n > MAX_LEN) return len;
    memmove(buf + at + n, buf + at, len - at);
    memcpy(buf + at, src, n);
    return len + n;
}

static size_t mutate(unsigned char *buf, size_t len)
{
    int edits = 1 + (int)below(8);
    while (edits-- > 0) {
        size_t at = below(len + 1);
        switch (below(7)) {
        case 0: if (len > 0) buf[below(len)] ^= (unsigned char)(1u << below(8)); break;
        case 1: if (len > 0) buf[below(len)] = (unsigned char)rnd(); break;
        case 2: {
            const char *t = tokens[below(sizeof tokens / sizeof tokens[0])];
            len = insert(buf, len, at, t, strlen(t));
            break;
        }
        case 3: { /* delete a range */
            size_t n = below(len - (at < len ? at : len) + 1);
            if (at < len) { memmove(buf + at, buf + at + n, len - at - n); len -= n; }
            break;
        }
        case 4: { /* duplicate a range */
            size_t from = below(len + 1);
            size_t n = below(len - from + 1);
            unsigned char tmp[MAX_LEN];
            memcpy(tmp, buf + from, n);
            len = insert(buf, len, at, tmp, n);
            break;
        }
        case 5: { /* splice in another seed */
            const unsigned char *s;
            size_t n = fuzz_seed(below(fuzz_seed_count), &s);
            size_t from = below(n);
            len = insert(buf, len, at, s + from, below(n - from + 1));
            break;
        }
        default: { /* a zero byte: C strings stop here, JSON does not */
            unsigned char z = 0;
            len = insert(buf, len, at, &z, 1);
            break;
        }
        }
    }
    return len;
}

static int replay(const char *path)
{
    static unsigned char data[16u * 1024u * 1024u];
    size_t n;
    FILE *f = NULL;
#if defined(_MSC_VER)
    if (fopen_s(&f, path, "rb") != 0) f = NULL; /* MSVC's /sdl refuses plain fopen */
#else
    f = fopen(path, "rb");
#endif
    if (f == NULL) {
        fprintf(stderr, "cannot open %s\n", path);
        return 1;
    }
    n = fread(data, 1, sizeof data, f);
    fclose(f);
    LLVMFuzzerTestOneInput(data, n);
    fprintf(stderr, "replayed %s (%zu bytes): ok\n", path, n);
    return 0;
}

int main(int argc, char **argv)
{
    static unsigned char buf[MAX_LEN + 2];
    unsigned long long runs = 20000, seed = 1, i;
    int a, replayed = 0;

    for (a = 1; a < argc; a++) {
        if (strncmp(argv[a], "-runs=", 6) == 0) {
            runs = strtoull(argv[a] + 6, NULL, 10);
        } else if (strncmp(argv[a], "-seed=", 6) == 0) {
            seed = strtoull(argv[a] + 6, NULL, 10);
        } else if (argv[a][0] == '-') {
            fprintf(stderr, "unknown option %s (built-in driver: -runs=N -seed=N, or files)\n", argv[a]);
            return 2;
        } else {
            if (replay(argv[a]) != 0) return 1;
            replayed++;
        }
    }
    if (replayed > 0) return 0;

    rng_state = seed != 0 ? seed : 1;
    /* Each seed once, unmutated, with every read size and arena size. */
    for (i = 0; i < fuzz_seed_count * 64u; i++) {
        const unsigned char *s;
        size_t n = fuzz_seed((size_t)(i % fuzz_seed_count), &s);
        buf[0] = (unsigned char)(i / 8u);
        buf[1] = (unsigned char)(i / 7u);
        memcpy(buf + 2, s, n);
        LLVMFuzzerTestOneInput(buf, n + 2);
    }
    for (i = 0; i < runs; i++) {
        const unsigned char *s;
        size_t len = fuzz_seed(below(fuzz_seed_count), &s);
        memcpy(buf + 2, s, len);
        len = mutate(buf + 2, len);
        buf[0] = (unsigned char)rnd();
        buf[1] = (unsigned char)rnd();
        LLVMFuzzerTestOneInput(buf, len + 2);
        if (runs >= 10 && (i + 1) % (runs / 10) == 0) {
            fprintf(stderr, "fuzz: %llu/%llu\n", i + 1, runs);
        }
    }
    fprintf(stderr, "fuzz: %llu mutated inputs, seed %llu: no crash, every reply valid\n", runs, seed);
    return 0;
}
