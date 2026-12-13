/*
 * fuzz_procev.c - the fuzz target for the Kernel-Process event parser (src/core/procev_parse.h):
 * bytes from the kernel, read in the service that runs as SYSTEM (D20).
 *
 * Input layout: byte 0 picks the source (Kernel-Process, Lost_Event, other), byte 1 the event id
 * (0-3), byte 2 the version (0-7), byte 3 the opcode; the rest is the event's data, copied into a
 * heap block of exactly its length, so under AddressSanitizer a read past it stops the run.
 *
 * It aborts when a rule breaks:
 *   - the result is one of the five values;
 *   - the name is zero-terminated inside its 48 bytes and is valid UTF-8 (a start's name is
 *     converted from UTF-16; a stop's has only ASCII and '?');
 *   - a parsed event is a start or a stop; any other result leaves pid, times and name empty;
 *   - parsing the same bytes twice gives the same answer.
 * Seeds: the masked real payloads (tests/fixtures/procev_fixtures.h), each with its header.
 */
#include <stdlib.h>
#include <string.h>

#include "core/procev_parse.h"
#include "fixtures/procev_fixtures.h"
#include "fuzz/fuzz_target.h"

#define HEADER 4u
#define SEED_CAP 1024u

/* true if `s` (zero-terminated) is well-formed UTF-8 */
static int valid_utf8(const unsigned char *s)
{
    while (*s != 0) {
        size_t k = *s < 0x80u ? 1u : (*s & 0xE0u) == 0xC0u ? 2u : (*s & 0xF0u) == 0xE0u ? 3u : (*s & 0xF8u) == 0xF0u ? 4u : 0u;
        size_t i;
        if (k == 0u) return 0;
        for (i = 1; i < k; i++) {
            if ((s[i] & 0xC0u) != 0x80u) return 0;
        }
        s += k;
    }
    return 1;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    procev_raw raw;
    procev_event a, b;
    procev_result ra, rb;
    uint8_t *copy = NULL;
    size_t n;
    if (size < HEADER) {
        return 0;
    }
    n = size - HEADER;
    if (n > 0) {
        copy = malloc(n);
        if (copy == NULL) return 0;
        memcpy(copy, data + HEADER, n);
    }
    raw.source = (uint8_t)(data[0] % 3u);
    raw.id = (uint16_t)(data[1] % 4u);
    raw.version = (uint8_t)(data[2] % 8u);
    raw.opcode = data[3];
    raw.data = copy;
    raw.len = n;

    ra = procev_parse(&raw, &a);
    rb = procev_parse(&raw, &b);
    if (ra > PROCEV_MALFORMED || ra != rb || memcmp(&a, &b, sizeof a) != 0) abort();
    if (memchr(a.name, '\0', sizeof a.name) == NULL || !valid_utf8((const unsigned char *)a.name)) abort();
    if (ra == PROCEV_PARSED && a.kind != PROCEV_KIND_START && a.kind != PROCEV_KIND_STOP) abort();
    if (ra != PROCEV_PARSED && (a.pid != 0 || a.create_100ns != 0 || a.exit_100ns != 0 || a.name[0] != '\0')) abort();
    free(copy);
    return 0;
}

const size_t fuzz_seed_count = PROCEV_FIXTURE_COUNT;

size_t fuzz_seed(size_t i, const unsigned char **out)
{
    static unsigned char seed[SEED_CAP];
    const procev_fixture *f = &procev_fixtures[i % PROCEV_FIXTURE_COUNT];
    size_t n = f->len < SEED_CAP - HEADER ? f->len : SEED_CAP - HEADER;
    seed[0] = 0; /* Kernel-Process */
    seed[1] = (unsigned char)f->id;
    seed[2] = f->version;
    seed[3] = (unsigned char)f->id;
    memcpy(seed + HEADER, f->data, n);
    *out = seed;
    return HEADER + n;
}
