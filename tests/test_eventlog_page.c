/*
 * test_eventlog_page.c - one page of a group's messages (core/eventlog_page.c; Phase 12 item 1):
 * folding, page ends, progress and the strict cursor, with synthetic groups. The reader is
 * simulated: events arrive newest first, and those at or above the cursor's record are left out,
 * as Windows' query leaves them out ("EventRecordID < n").
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/eventlog_page.h"
#include "support/check.h"

#define T0 134410000000000000ull   /* a FILETIME in 2026 */
#define SEC 10000000ull

typedef struct sim_ev {
    uint64_t rec, t;
    uint8_t level;
    const char *msg;                /* NULL: the provider's text could not be loaded */
} sim_ev;

/* A page is about 3 KiB; `static` keeps it out of each function's stack. */
static ev_page P;
static sim_ev EV[4000];
static char LONG_A[1300], LONG_B[1300], BIG[8][1100];

static void set_ev(size_t i, uint64_t rec, uint64_t t, uint8_t level, const char *msg)
{
    EV[i].rec = rec;
    EV[i].t = t;
    EV[i].level = level;
    EV[i].msg = msg;
}

static void run_page(const sim_ev *e, size_t n, arena *a, bool fold, uint32_t rows, uint32_t cap,
                     const ev_cursor *c)
{
    size_t i;
    ev_page_init(&P, a, fold, rows, cap);
    if (c != NULL) ev_page_continue(&P, c->record, c->seen, c->time_s);
    for (i = 0; i < n; i++) {
        if (P.before_record != 0u && e[i].rec >= P.before_record) continue; /* Windows' filter */
        if (ev_page_take(&P, e[i].rec, e[i].t)) {
            (void)ev_page_scratch(&P); /* as the reader does before formatting */
            CHECK(ev_page_add(&P, e[i].rec, e[i].t, e[i].level, e[i].msg,
                              e[i].msg != NULL ? strlen(e[i].msg) : 0u) == WP_OK);
        }
    }
    ev_page_close(&P);
}

/* Follow next_cursor to the end, through the cursor's text form. Checks on every page: at least
 * one event covered, the cursor falls, the budget holds; at the end every event was covered once. */
static size_t walk(const sim_ev *e, size_t n, bool fold, uint32_t rows, uint32_t cap)
{
    arena a;
    ev_cursor c, *cp = NULL;
    char text[EV_CURSOR_MAX];
    uint64_t prev = UINT64_MAX, covered = 0;
    size_t pages = 0;
    memset(&c, 0, sizeof c);
    for (;;) {
        arena_init(&a, 64u << 20);
        run_page(e, n, &a, fold, rows, cap, cp);
        pages++;
        CHECK(P.covered >= 1u);                      /* progress (P5 condition) */
        CHECK(P.used_chars <= EV_MSG_BUDGET_CHARS || P.shown == 1u);
        CHECK(P.seen_before + P.total == n);         /* messages_total holds across pages */
        covered += P.covered;
        if (!ev_page_has_next(&P)) {
            arena_free(&a);
            break;
        }
        CHECK(P.oldest_record < prev);               /* the cursor always moves down */
        prev = P.oldest_record;
        c.log = EV_LOG_SYSTEM;
        c.event_id = 7045;
        c.provider_hash = ev_provider_hash("Service Control Manager");
        c.record = P.oldest_record;
        c.seen = P.seen_before + P.covered;
        c.time_s = P.oldest_time / SEC;
        CHECK(ev_cursor_format(text, sizeof text, &c));
        CHECK(ev_cursor_parse(text, strlen(text), &c));
        cp = &c;
        arena_free(&a);
        if (pages > n) {
            CHECK(pages <= n); /* following next_cursor did not end */
            break;
        }
    }
    CHECK(covered == n);                             /* no gap, no overlap */
    return pages;
}

static void fill_same(size_t n, const char *msg, bool same_time)
{
    size_t i;
    for (i = 0; i < n; i++) {
        EV[i].rec = 100000u - i;
        EV[i].t = same_time ? T0 : T0 - i * SEC;
        EV[i].level = 4;
        EV[i].msg = msg;
    }
}

/* Security-SPP 16394 on the owner's PC: 1 720 identical events (engineering team's case). */
static void test_slow_filling(void)
{
    arena a;
    fill_same(1720, "Offline downlevel migration succeeded.", false);
    arena_init(&a, 64u << 20);
    run_page(EV, 1720, &a, true, 50, 0, NULL);       /* no cap: one row holds them all */
    CHECK(P.shown == 1u && P.rows[0].count == 1720u && P.covered == 1720u && !ev_page_has_next(&P));
    CHECK(P.rows[0].first_filetime == T0 - 1719u * SEC && P.rows[0].time_filetime == T0);
    arena_free(&a);
    CHECK(walk(EV, 1720, true, 50, 500) == 4u);       /* a cap of 500: 500, 500, 500, 220 */
    CHECK(walk(EV, 1720, true, 50, 1) == 1720u);      /* the smallest cap still moves */
}

/* Servicing 2: hundreds of events in one millisecond. Records, not times, carry the cursor. */
static void test_same_time(void)
{
    size_t i;
    static char msgs[40][64];
    for (i = 0; i < 40; i++) (void)snprintf(msgs[i], sizeof msgs[i], "Package P%u was successfully changed.", (unsigned)i);
    fill_same(387, NULL, true);
    for (i = 0; i < 387; i++) EV[i].msg = msgs[i % 40u];
    CHECK(walk(EV, 387, true, 50, 0) == 1u);          /* 40 distinct: one page */
    CHECK(walk(EV, 387, true, 10, 0) > 1u);           /* 10 rows a page: several, by record */
    CHECK(walk(EV, 387, false, 50, 0) == 8u);         /* unfolded: 50 events a page */
}

static void test_budget_and_first_row(void)
{
    size_t i, k;
    arena a;
    for (k = 0; k < 8; k++) {                         /* 1 000 quote marks: each written twice */
        memset(BIG[k], '"', 1000);
        BIG[k][1000] = (char)('a' + k);
        BIG[k][1001] = '\0';
    }
    for (i = 0; i < 40; i++) {
        EV[i].rec = 500u - i;
        EV[i].t = T0 - i * SEC;
        EV[i].level = 4;
        EV[i].msg = BIG[i % 8u];
    }
    arena_init(&a, 64u << 20);
    run_page(EV, 8, &a, false, 50, 0, NULL);          /* about 2 100 a row: 5 fit in 11 000 */
    CHECK(P.shown == 5u && P.used_chars <= EV_MSG_BUDGET_CHARS && ev_page_has_next(&P));
    arena_free(&a);
    (void)walk(EV, 40, true, 50, 0);
    (void)walk(EV, 40, false, 1, 0);                  /* one row a page: one event a page */
}

/* Batch 1 F5: the fold key is the text before the cut. */
static void test_fold_key(void)
{
    arena a;
    memset(LONG_A, 'x', 1200);
    LONG_A[1200] = '\0';
    memset(LONG_B, 'x', 1200);                        /* the same text, built the same way */
    LONG_B[1200] = '\0';
    LONG_B[1100] = 'y';                               /* differs after character 1 000 only */
    set_ev(0, 10, T0, 4, LONG_A);
    set_ev(1, 9, T0 - SEC, 4, LONG_B);
    set_ev(2, 8, T0 - 2 * SEC, 4, LONG_A);
    set_ev(3, 7, T0 - 3 * SEC, 2, LONG_A);            /* same text, error level: its own row */
    set_ev(4, 6, T0 - 4 * SEC, 4, NULL);
    set_ev(5, 5, T0 - 5 * SEC, 4, NULL);              /* no text: fold together */
    arena_init(&a, 64u << 20);
    run_page(EV, 6, &a, true, 50, 0, NULL);
    CHECK(P.shown == 4u && P.covered == 6u);
    CHECK(P.rows[0].count == 2u && P.rows[0].truncated && strlen(P.rows[0].text) == 1000u);
    CHECK(P.rows[1].count == 1u && P.rows[1].truncated && strcmp(P.rows[0].text, P.rows[1].text) == 0);
    CHECK(P.rows[2].severity == EV_ERROR && P.rows[3].text == NULL && P.rows[3].count == 2u);
    CHECK(ev_page_row_chars(&P.rows[0]) == ev_message_row_chars(P.rows[0].text) + EV_PAGE_COUNT_CHARS + 1u +
                                               EV_PAGE_FIRST_UTC_CHARS);
    CHECK(ev_page_row_chars(&P.rows[1]) == ev_message_row_chars(P.rows[1].text) + EV_PAGE_COUNT_CHARS + 1u);
    arena_free(&a);
    arena_init(&a, 64u << 20);
    run_page(EV, 6, &a, false, 50, 0, NULL);          /* fold off: one row an event */
    CHECK(P.shown == 6u && P.rows[0].count == 1u);
    arena_free(&a);
}

/* A row's growth (first_utc appears at count 2) can end the page; the next page starts at it. */
static void test_fold_growth_at_the_edge(void)
{
    arena a;
    size_t i;
    for (i = 0; i < 5; i++) set_ev(i, 100u - i, T0 - i * SEC, 4, BIG[i]);
    set_ev(5, 95, T0 - 5 * SEC, 4, BIG[4]);           /* folds into row 5 if 39 more fit */
    arena_init(&a, 64u << 20);
    run_page(EV, 6, &a, true, 50, 0, NULL);
    if (P.used_chars + EV_PAGE_FIRST_UTC_CHARS > EV_MSG_BUDGET_CHARS) {
        CHECK(P.covered == 5u && ev_page_has_next(&P) && P.oldest_record == 96u);
    } else {
        CHECK(P.covered == 6u && P.rows[4].count == 2u);
    }
    arena_free(&a);
    (void)walk(EV, 6, true, 50, 0);
}

static void test_stale_and_empty(void)
{
    arena a;
    ev_cursor c;
    memset(&c, 0, sizeof c);
    fill_same(10, "m", false);
    c.record = 50;                                    /* every record (100 000 down) is above */
    c.seen = 30;
    c.time_s = T0 / SEC;
    arena_init(&a, 64u << 20);
    run_page(EV, 10, &a, true, 50, 0, &c);            /* nothing below: an empty last page */
    CHECK(P.covered == 0u && P.total == 0u && !ev_page_has_next(&P) && !P.stale);
    arena_free(&a);
    c.record = 200000;                                /* the log was cleared: numbering restarted */
    c.time_s = T0 / SEC - 3600u;                      /* the cursor's record was an hour older */
    arena_init(&a, 64u << 20);
    run_page(EV, 10, &a, true, 50, 0, &c);
    CHECK(P.stale && P.covered == 0u && !ev_page_has_next(&P));
    arena_free(&a);
}

/* Moved from test_eventlog.c with the old list (Phase 10 item 6b): the row size, the SID mask in
 * a listed message, and a row whose text could not be loaded. */
static void test_rows_masked_and_sized(void)
{
    arena a;
    CHECK(ev_message_row_chars(NULL) == EV_MSG_ROW_OVERHEAD);
    CHECK(ev_message_row_chars("a\"b\\c") == EV_MSG_ROW_OVERHEAD + 7u); /* five characters, " and \ twice */
    arena_init(&a, 1u << 20);
    ev_page_init(&P, &a, true, 3, 0);
    CHECK(ev_page_take(&P, 9, T0) && ev_page_add(&P, 9, T0, 4, "S-1-5-21-1-2-3-1013 logged on", 29) == WP_OK);
    CHECK(strcmp(P.rows[0].text, "S-1-5-21-*-1013 logged on") == 0); /* masked as sample messages */
    CHECK(ev_page_take(&P, 8, T0 - SEC) && ev_page_add(&P, 8, T0 - SEC, 2, NULL, 0) == WP_OK);
    CHECK(P.shown == 2u && P.rows[1].text == NULL && P.rows[1].severity == EV_ERROR);
    ev_page_close(&P);
    ev_page_init(&P, &a, true, 0, 0);
    CHECK(P.max_rows == 1u);
    ev_page_init(&P, &a, true, 99, 0);
    CHECK(P.max_rows == EV_PAGE_MAX_ROWS);
    arena_free(&a);
}

static void test_cursor_text(void)
{
    static const char *const bad[] = {
        "", "v1", "v1.", "v2.0.19.0a1b2c3d.5.1.1", "V1.0.19.0a1b2c3d.5.1.1",
        "v1.3.19.0a1b2c3d.5.1.1",                     /* log out of range */
        "v1.0.65536.0a1b2c3d.5.1.1",                  /* event id out of range */
        "v1.0.019.0a1b2c3d.5.1.1",                    /* leading zero */
        "v1.0.-19.0a1b2c3d.5.1.1", "v1.0.+19.0a1b2c3d.5.1.1", /* signs */
        "v1.0.19.0A1B2C3D.5.1.1",                     /* upper-case hex */
        "v1.0.19.0a1b2c3.5.1.1", "v1.0.19.0a1b2c3d9.5.1.1", /* 7 and 9 hex digits */
        "v1.0.19.0a1b2c3d.0.1.1",                     /* record 0 */
        "v1.0.19.0a1b2c3d.5.0.1",                     /* seen 0 */
        "v1.0.19.0a1b2c3d.9223372036854775808.1.1",   /* 2^63 */
        "v1.0.19.0a1b2c3d.18446744073709551616.1.1",  /* past 64 bits */
        "v1.0.19.0a1b2c3d.5.1", "v1.0.19.0a1b2c3d.5.1.1.", "v1.0.19.0a1b2c3d.5.1.1.7",
        "v1.0.19.0a1b2c3d.5. 1.1", "v1.0.19.0a1b2c3d.5.1.1 ", " v1.0.19.0a1b2c3d.5.1.1",
        "v1.0.19.0a1b2c3d.5.1.x", "v1..19.0a1b2c3d.5.1.1",
        "v1.0.19.0a1b2c3d.5.1.1') or 1=1", "v1.0.19.0a1b2c3d.5.1.1]] or *[System",
    };
    ev_cursor c, d;
    char text[EV_CURSOR_MAX], big[200];
    size_t i;
    memset(&c, 0, sizeof c);
    c.log = EV_LOG_SETUP;
    c.event_id = 65535;
    c.provider_hash = 0xffffffffu;
    c.record = 9223372036854775807ull;
    c.seen = 9223372036854775807ull;
    c.time_s = 9223372036854775807ull;
    CHECK(ev_cursor_format(text, sizeof text, &c));   /* the longest cursor fits */
    CHECK(ev_cursor_parse(text, strlen(text), &d) && memcmp(&c, &d, sizeof c) == 0);
    CHECK(!ev_cursor_format(text, 20, &c));           /* too small a buffer: refused */
    CHECK(ev_cursor_parse("v1.0.19.0a1b2c3d.5.1.0", 22, &d) && d.record == 5u && d.time_s == 0u);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(&d, 0x5a, sizeof d);
        CHECK(!ev_cursor_parse(bad[i], strlen(bad[i]), &d));
        CHECK(d.record == 0x5a5a5a5a5a5a5a5aull);     /* unchanged on refusal */
    }
    CHECK(!ev_cursor_parse(NULL, 0, &d));
    CHECK(!ev_cursor_parse("v1.0.19.0a1b2c3d.5\0.1.1", 23, &d)); /* a zero byte inside */
    memset(big, '1', sizeof big);                     /* oversized */
    memcpy(big, "v1.0.19.0a1b2c3d.", 17);
    CHECK(!ev_cursor_parse(big, sizeof big, &d));
    /* Another group's cursor: the tool compares log, event id and this hash (A-Z folded). */
    CHECK(ev_provider_hash("MsiInstaller") == ev_provider_hash("msiinstaller"));
    CHECK(ev_provider_hash("MsiInstaller") != ev_provider_hash("Service Control Manager"));
}

int main(void)
{
    test_slow_filling();
    test_same_time();
    test_budget_and_first_row();
    test_fold_key();
    test_fold_growth_at_the_edge();
    test_stale_and_empty();
    test_rows_masked_and_sized();
    test_cursor_text();
    return CHECK_DONE();
}
