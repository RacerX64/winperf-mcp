#include "mcp/framing.h"

#include "core/mem.h"
#include <string.h>

wp_status framer_init(framer *f, frame_reader_fn read, void *read_ctx)
{
    memset(f, 0, sizeof *f);
    f->read = read;
    f->read_ctx = read_ctx;
    f->cap = FRAME_MAX_BYTES + FRAME_READ_CHUNK;
    f->buf = wp_mem_calloc(1, f->cap); /* counted (core/mem.h) */
    return f->buf != NULL ? WP_OK : WP_ERR_NOMEM;
}

void framer_free(framer *f)
{
    wp_mem_free(f->buf);
    f->buf = NULL;
}

static bool is_blank(const char *s, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r') {
            return false;
        }
    }
    return true;
}

/* Move unconsumed bytes to the front of the buffer so there is room to read more. */
static void compact(framer *f)
{
    size_t pending = f->end - f->start;
    if (f->start > 0) {
        memmove(f->buf, f->buf + f->start, pending);
        f->start = 0;
        f->end = pending;
    }
}

/* Read one more chunk. Returns false on I/O error. Sets f->eof at end of input. */
static bool fill(framer *f)
{
    size_t got = 0;
    size_t room;

    compact(f);
    room = f->cap - f->end;
    if (room > FRAME_READ_CHUNK) {
        room = FRAME_READ_CHUNK;
    }
    if (f->read(f->read_ctx, f->buf + f->end, room, &got) != WP_OK) {
        return false;
    }
    if (got == 0) {
        f->eof = true;
    }
    f->end += got;
    return true;
}

frame_kind framer_next(framer *f, const char **line, size_t *len)
{
    for (;;) {
        char *from = f->buf + f->start + f->scanned;
        size_t avail = f->end - f->start - f->scanned;
        char *nl = avail > 0 ? memchr(from, '\n', avail) : NULL;

        if (nl != NULL) {
            /* Pointer subtraction gives the distance between two addresses in the same
             * array, here the line's length in bytes. */
            size_t n = (size_t)(nl - (f->buf + f->start));
            const char *s = f->buf + f->start;
            bool was_discarding = f->discarding;

            f->start += n + 1;
            f->scanned = 0;
            f->discarding = false;

            if (was_discarding) {
                return FRAME_TOO_LONG;
            }
            if (n > 0 && s[n - 1] == '\r') {
                n--;
            }
            if (n > FRAME_MAX_BYTES) {
                return FRAME_TOO_LONG;
            }
            if (is_blank(s, n)) {
                continue;
            }
            *line = s;
            *len = n;
            return FRAME_LINE;
        }

        f->scanned = f->end - f->start;

        if (f->scanned > FRAME_MAX_BYTES) {
            /* Too long and still no newline: drop what we have and keep dropping until
             * the newline arrives. */
            f->discarding = true;
            f->start = f->end;
            f->scanned = 0;
        }

        if (f->eof) {
            size_t n = f->end - f->start;
            const char *s = f->buf + f->start;
            bool was_discarding = f->discarding;

            f->start = f->end;
            f->scanned = 0;
            f->discarding = false;
            if (was_discarding) {
                return FRAME_TOO_LONG;
            }
            if (n > 0 && s[n - 1] == '\r') {
                n--;
            }
            if (n == 0 || is_blank(s, n)) {
                return FRAME_EOF;
            }
            *line = s;
            *len = n;
            return FRAME_LINE;
        }

        if (!fill(f)) {
            return FRAME_IO_ERROR;
        }
    }
}

size_t framer_buffered(const framer *f)
{
    return f->end > f->start ? f->end - f->start : 0u;
}
