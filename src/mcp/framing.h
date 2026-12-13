/*
 * framing.h - split an incoming byte stream into newline-delimited messages.
 *
 * stdio MCP sends one JSON-RPC message per line (docs/PROTOCOL_NOTES.md section 2).
 * Bytes arrive in arbitrary chunks: one read may hold half a message, or three. The
 * framer buffers bytes and hands back one complete line at a time.
 *
 * Limits: a line longer than FRAME_MAX_BYTES is never buffered in full. The framer
 * discards it up to the next newline and reports FRAME_TOO_LONG, then carries on.
 */
#ifndef WP_MCP_FRAMING_H
#define WP_MCP_FRAMING_H

#include <stdbool.h>
#include <stddef.h>

#include "core/status.h"

#define FRAME_MAX_BYTES (1024u * 1024u) /* 1 MiB, DESIGN.md section 7 */
#define FRAME_READ_CHUNK (64u * 1024u)

/* Where the bytes come from: a function that fills `buf` (up to `cap` bytes), sets
 * *got, and returns a status. *got == 0 with WP_OK means end of input. */
typedef wp_status (*frame_reader_fn)(void *ctx, char *buf, size_t cap, size_t *got);

typedef enum frame_kind {
    FRAME_LINE,     /* *line / *len hold one message (without the newline) */
    FRAME_TOO_LONG, /* a line over FRAME_MAX_BYTES was discarded */
    FRAME_EOF,      /* input ended cleanly */
    FRAME_IO_ERROR  /* the reader failed */
} frame_kind;

typedef struct framer {
    frame_reader_fn read;
    void *read_ctx;
    char *buf;      /* FRAME_MAX_BYTES + FRAME_READ_CHUNK bytes, from malloc */
    size_t cap;
    size_t start;   /* first unconsumed byte */
    size_t end;     /* one past the last buffered byte */
    size_t scanned; /* bytes from `start` already searched for '\n' */
    bool discarding;
    bool eof;
} framer;

wp_status framer_init(framer *f, frame_reader_fn read, void *read_ctx);
void framer_free(framer *f);

/*
 * Get the next message. For FRAME_LINE, *line points into the framer's buffer and stays
 * valid until the next call. A trailing '\r' is removed. Blank lines are skipped.
 * A final line with no newline before end of input is returned as a normal FRAME_LINE.
 */
frame_kind framer_next(framer *f, const char **line, size_t *len);

/* Bytes read from the input but not yet returned as a line (the start of the next
 * message, if the client already sent it). */
size_t framer_buffered(const framer *f);

#endif
