/* test_framing.c - splitting a byte stream into lines, with partial and oversized input. */
#include <stdlib.h>
#include <string.h>

#include "mcp/framing.h"
#include "support/check.h"

/* A reader that serves a fixed buffer `chunk` bytes at a time. */
typedef struct mem_reader {
    const char *data;
    size_t len;
    size_t pos;
    size_t chunk;
    bool fail_at_end; /* report an I/O error instead of EOF */
} mem_reader;

static wp_status mem_read(void *ctx, char *buf, size_t cap, size_t *got)
{
    mem_reader *m = ctx;
    size_t n = m->len - m->pos;
    if (n == 0 && m->fail_at_end) {
        return WP_ERR_IO;
    }
    if (n > cap) n = cap;
    if (n > m->chunk) n = m->chunk;
    memcpy(buf, m->data + m->pos, n);
    m->pos += n;
    *got = n;
    return WP_OK;
}

static bool line_is(const char *line, size_t len, const char *expect)
{
    return len == strlen(expect) && memcmp(line, expect, len) == 0;
}

static void run_basic(size_t chunk)
{
    static const char input[] = "{\"a\":1}\n\r\n\n  \n{\"b\":2}\r\n{\"c\":3}";
    mem_reader m = {input, sizeof input - 1, 0, chunk, false};
    framer f;
    const char *line = NULL;
    size_t len = 0;

    CHECK(framer_init(&f, mem_read, &m) == WP_OK);
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"a\":1}"));
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"b\":2}")); /* CR stripped, blanks skipped */
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"c\":3}")); /* unterminated final line */
    CHECK(framer_next(&f, &line, &len) == FRAME_EOF);
    CHECK(framer_next(&f, &line, &len) == FRAME_EOF);
    framer_free(&f);
}

static void run_oversized(size_t chunk, bool terminated)
{
    size_t big = FRAME_MAX_BYTES * 2u + 17u;
    size_t total = big + 64u;
    char *input = malloc(total);
    size_t n = 0;
    mem_reader m;
    framer f;
    const char *line = NULL;
    size_t len = 0;

    CHECK(input != NULL);
    if (input == NULL) return;
    memcpy(input + n, "{\"x\":0}\n", 8); n += 8;
    memset(input + n, 'a', big); n += big;
    if (terminated) {
        memcpy(input + n, "\n{\"y\":1}\n", 9); n += 9;
    }

    m.data = input; m.len = n; m.pos = 0; m.chunk = chunk; m.fail_at_end = false;
    CHECK(framer_init(&f, mem_read, &m) == WP_OK);
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"x\":0}"));
    CHECK(framer_next(&f, &line, &len) == FRAME_TOO_LONG);
    if (terminated) {
        CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"y\":1}"));
    }
    CHECK(framer_next(&f, &line, &len) == FRAME_EOF);
    framer_free(&f);
    free(input);
}

static void run_boundary(void)
{
    /* Exactly FRAME_MAX_BYTES is accepted; one more byte is not. */
    size_t sizes[2] = {FRAME_MAX_BYTES, FRAME_MAX_BYTES + 1u};
    int i;
    for (i = 0; i < 2; i++) {
        size_t n = sizes[i];
        char *input = malloc(n + 1);
        mem_reader m;
        framer f;
        const char *line = NULL;
        size_t len = 0;
        frame_kind k;

        CHECK(input != NULL);
        if (input == NULL) return;
        memset(input, 'b', n);
        input[n] = '\n';
        m.data = input; m.len = n + 1; m.pos = 0; m.chunk = 65536; m.fail_at_end = false;
        CHECK(framer_init(&f, mem_read, &m) == WP_OK);
        k = framer_next(&f, &line, &len);
        if (i == 0) {
            CHECK(k == FRAME_LINE && len == FRAME_MAX_BYTES);
        } else {
            CHECK(k == FRAME_TOO_LONG);
        }
        CHECK(framer_next(&f, &line, &len) == FRAME_EOF);
        framer_free(&f);
        free(input);
    }
}

static void run_io_error(void)
{
    static const char input[] = "{\"a\":1}\n{\"b\"";
    mem_reader m = {input, sizeof input - 1, 0, 4, true};
    framer f;
    const char *line = NULL;
    size_t len = 0;

    CHECK(framer_init(&f, mem_read, &m) == WP_OK);
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE);
    CHECK(framer_next(&f, &line, &len) == FRAME_IO_ERROR);
    framer_free(&f);
}

/* framer_buffered: what a client sent beyond the line just returned (the server logs it to
 * show a client that did not wait for a reply). */
static void run_buffered(void)
{
    static const char input[] = "{\"a\":1}\n{\"b\":2}\n";
    mem_reader m = {input, sizeof input - 1, 0, 65536, false};
    framer f;
    const char *line = NULL;
    size_t len = 0;

    CHECK(framer_init(&f, mem_read, &m) == WP_OK);
    CHECK(framer_buffered(&f) == 0);
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"a\":1}"));
    CHECK(framer_buffered(&f) == 8); /* the second message, newline included, read in the same chunk */
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE && line_is(line, len, "{\"b\":2}"));
    CHECK(framer_buffered(&f) == 0);
    framer_free(&f);

    /* one byte at a time: nothing read ahead */
    m.pos = 0;
    m.chunk = 1;
    CHECK(framer_init(&f, mem_read, &m) == WP_OK);
    CHECK(framer_next(&f, &line, &len) == FRAME_LINE);
    CHECK(framer_buffered(&f) == 0);
    framer_free(&f);
}

int main(void)
{
    run_buffered();
    run_basic(1);
    run_basic(3);
    run_basic(65536);
    run_oversized(65536, true);
    run_oversized(65536, false);
    run_oversized(1000003, true);
    run_boundary();
    run_io_error();
    return CHECK_DONE();
}
