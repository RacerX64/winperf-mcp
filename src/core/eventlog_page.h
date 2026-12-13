/*
 * eventlog_page.h - one page of an event group's messages, identical messages folded, continued
 * with a cursor (Phase 12 item 1; build\p12-batch1.md, approved by the owner and the engineering
 * team with conditions, 2026-12-05). Pure: tests/test_eventlog_page.c.
 *
 * How a page is read. The reader (eventlog_win.c) reads one group newest first, in falling
 * EventRecordID order. For every matching event it calls ev_page_take, which counts it and says
 * whether to format it; for those it formats the message and calls ev_page_add. A page is one
 * unbroken stretch of the group: it ends at the first event that does not fit (max_rows, the
 * 11 000-character budget, or max_format events formatted). Every later event is only counted.
 *
 * Progress (engineering team's condition on P5): the first event taken is always kept, so a page
 * always covers at least one event, and the next page starts below the oldest record this one
 * covered. Record numbers only fall, so following next_cursor can never loop.
 *
 * The cursor is text a caller sends back. It is parsed strictly into numbers (ev_cursor_parse),
 * and only those numbers reach Windows' query.
 */
#ifndef WP_CORE_EVENTLOG_PAGE_H
#define WP_CORE_EVENTLOG_PAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/eventlog.h"
#include "core/status.h"

#define EV_PAGE_MAX_ROWS 50u          /* max_messages' top (P4) */
#define EV_PAGE_MAX_FORMAT 5000u      /* events formatted a page (P5; M2: about 0.87 s worst case) */
#define EV_PAGE_SCRATCH_CAP (16u << 20) /* one event's formatting at most (a message is < 2^20 chars) */
#define EV_PAGE_COUNT_CHARS 9u        /* ,"count": written before the number */
#define EV_PAGE_FIRST_UTC_CHARS 39u   /* ,"first_utc":"2026-11-23T02:36:07.051Z" */
#define EV_CURSOR_MAX 80u             /* bytes of a cursor, with the terminating zero */

/* One row: one message, or several identical ones folded together. */
typedef struct ev_page_row {
    uint64_t time_filetime;           /* the row's newest event */
    uint64_t first_filetime;          /* its oldest (equal to time_filetime when count is 1) */
    uint32_t count;                   /* events in the row */
    ev_severity severity;
    char *text;                       /* masked, cleaned, cut at EV_MSG_MAX_CHARS; NULL if none */
    bool truncated;
    uint64_t hash;                    /* FNV-1a of the whole cleaned text, before the cut */
} ev_page_row;

/* A struct is a record of named fields kept together in memory; this one holds a page while
 * it is read. It is large (50 rows), so callers keep it in an arena or as a static, not on
 * the stack of a deep call. */
typedef struct ev_page {
    arena *arena;                     /* the call's: the rows kept live here */
    arena scratch;                    /* one event's formatting, emptied before the next event, so a
                                       * page of 5 000 events never holds 5 000 messages at once */
    bool fold;                        /* fold identical messages (P1) */
    uint32_t max_rows;                /* 1-EV_PAGE_MAX_ROWS */
    uint32_t max_format;              /* events formatted at most; 0 = no cap (developer dump) */
    uint64_t before_record;           /* 0: from the newest; else records below it only */
    uint64_t seen_before;             /* events earlier pages covered (from the cursor) */
    uint64_t cursor_time_s;           /* the time (seconds since 1601) the cursor's record had */
    const ev_names *names;            /* this PC's names for the account mask: set by the reader */
    ev_mask_stats *mask_stats;        /* NULL, or replacements counted per rule (developer dump) */

    ev_page_row rows[EV_PAGE_MAX_ROWS];
    size_t shown;                     /* rows kept */
    uint64_t total;                   /* matching events read (below before_record) */
    uint64_t covered;                 /* events the rows hold */
    uint64_t formatted;               /* events whose message was formatted */
    size_t used_chars;                /* the rows' written size, as the server counts it */
    bool done;                        /* the page ended; later events are only counted */
    bool more;                        /* an event remained after the page ended */
    bool stale;                       /* the cursor no longer fits the log (cleared): see .c */
    uint64_t oldest_record;           /* the oldest record covered: the next page goes below it */
    uint64_t oldest_time;             /* its time (FILETIME) */

    /* Measured for the developer dump (M2), not reported by the tool. */
    uint64_t first_record;            /* the first (newest) record read */
    uint64_t last_record;             /* the previous event's record */
    uint64_t last_time;               /* ... and time */
    uint64_t order_breaks;            /* records not falling (expected 0) */
    uint64_t time_rises;              /* times rising while records fall */
    uint64_t max_time_rise_100ns;     /* the largest such rise */
    uint64_t format_us;               /* the reader's time spent formatting */
} ev_page;

/* Start a page. max_rows is clamped to 1-EV_PAGE_MAX_ROWS by the caller's input rules. */
void ev_page_init(ev_page *p, arena *a, bool fold, uint32_t max_rows, uint32_t max_format);

/* Release the scratch memory. Call once the page has been read (its rows stay valid). */
void ev_page_close(ev_page *p);

/* The scratch arena, emptied: the reader formats one event's message into it before ev_page_add. */
arena *ev_page_scratch(ev_page *p);

/* Continue from a parsed cursor: only records below `before_record`. */
void ev_page_continue(ev_page *p, uint64_t before_record, uint64_t seen_before, uint64_t cursor_time_s);

/* Count one matching event (records arrive falling). True when the reader should format its
 * message and pass it to ev_page_add; false when the page has ended (it is only counted). */
bool ev_page_take(ev_page *p, uint64_t record_id, uint64_t time_filetime);

/* Add one formatted event (UTF-8, `len` bytes; NULL when its message could not be loaded):
 * SIDs and instance IDs masked, cleaned, folded into an identical row or kept as a new one,
 * or, when it does not fit, the page ends before it. */
wp_status ev_page_add(ev_page *p, uint64_t record_id, uint64_t time_filetime, uint8_t level_raw,
                      const char *utf8, size_t len);

/* A row's written size: ev_message_row_chars plus its count and, when count > 1, first_utc. */
size_t ev_page_row_chars(const ev_page_row *r);

/* True when a next page exists: next_cursor is given. */
bool ev_page_has_next(const ev_page *p);

/* ---- the cursor (P2) ---------------------------------------------------------------------
 * Text: "v1.<log>.<event id>.<provider hash, 8 lower-case hex>.<record>.<seen>.<time s>", for
 * example "v1.2.2.0a1b2c3d.98234.37.13410144967". Opaque to clients (TOOLS.md says so). */
typedef struct ev_cursor {
    ev_log log;
    uint32_t event_id;
    uint32_t provider_hash;           /* ev_provider_hash of the messages_of provider */
    uint64_t record;                  /* the next page reads records below this one */
    uint64_t seen;                    /* events the pages so far covered */
    uint64_t time_s;                  /* the time of `record`, seconds since 1601 (UTC) */
} ev_cursor;

/* FNV-1a (32 bits) of the provider name with A-Z folded, as providers are compared. */
uint32_t ev_provider_hash(const char *provider);

/* Write the cursor; false if `cap` is too small. */
bool ev_cursor_format(char *buf, size_t cap, const ev_cursor *c);

/* Parse strictly: the exact shape above, decimal numbers without signs or leading zeros, each in
 * range (log 0-2, event id 0-65535, record and seen at least 1, all below 2^63), at most
 * EV_CURSOR_MAX - 1 bytes. False for anything else; *out is then unchanged. */
bool ev_cursor_parse(const char *s, size_t len, ev_cursor *out);

#endif
