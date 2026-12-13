/*
 * eventlog.h - recent Windows event log entries, grouped (docs/TOOLS.md "recent_events").
 *
 * Split, as for the other collectors:
 *   eventlog_win.c    queries the logs (wevtapi) and feeds each event to the grouper.
 *   eventlog_group.c  pure: filtering by provider, grouping, ordering, message cleaning.
 * Sources: docs/COLLECTOR_NOTES.md section 5.
 *
 * Safety (DESIGN.md section 7): the only text that goes into an event query is built here
 * from numbers (levels, milliseconds). Provider names from the caller are compared after
 * reading, never placed in a query. Messages come from other software: they are cleaned
 * and cut to EV_MESSAGE_MAX_CHARS before anything else sees them.
 */
#ifndef WP_CORE_EVENTLOG_H
#define WP_CORE_EVENTLOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define EV_PROVIDER_MAX 128u          /* bytes, including the terminating zero */
#define EV_MESSAGE_MAX_CHARS 300u     /* characters (not bytes) kept of a message */
#define EV_MESSAGE_MAX_BYTES (EV_MESSAGE_MAX_CHARS * 4u + 4u)
#define EV_MAX_PROVIDER_FILTERS 8u
#define EV_MAX_GROUPS 1024u           /* distinct log + provider + id keys kept */

/* Phase 10 item 6 (owner's B1, C1-C3, 2026-12-04). */
#define EV_MAX_EVENT_IDS 8u           /* event_ids: numbers placed in Windows' query */
#define EV_WIDE_MINUTES_MAX 1440u     /* minutes_back without event_ids or messages_of, at warning or info */
#define EV_NARROW_MINUTES_MAX 43200u  /* ... with them, or at error or critical: 30 days (Windows filters
                                       * by id or by level; Phase 12a item 4, build\p12a-batch5.md C6) */
#define EV_MSG_MAX_CHARS 1000u        /* characters kept of one listed message */
#define EV_MSG_MAX_BYTES (EV_MSG_MAX_CHARS * 4u + 4u)
#define EV_MSG_BUDGET_CHARS 11000u    /* the messages list's written size; the answer stays
                                       * within about 12 000 characters (test_recent_events) */
#define EV_MSG_ROW_OVERHEAD 100u      /* a row's keys, time and level, written */

/* Phase 12 item 3: this PC's names, for the account mask (ev_mask_accounts, A1); Phase 12a item 1
 * added the fully qualified name, for A5. 256 bytes: a fully qualified name may be 255 characters. */
#define EV_NAME_MAX 256u
#define EV_NAME_COUNT 3u
typedef struct ev_names {
    /* [0] the NetBIOS name, [1] the DNS host name, [2] the fully qualified name (only when it differs
     * from [1]); "" when unknown. A struct holding an array: copying the struct copies the names. */
    char name[EV_NAME_COUNT][EV_NAME_MAX];
} ev_names;

/* The logs this tool may read (an allow-list: never Security). */
typedef enum ev_log { EV_LOG_SYSTEM, EV_LOG_APPLICATION, EV_LOG_SETUP, EV_LOG_COUNT } ev_log;
extern const char *const ev_log_names[EV_LOG_COUNT];

/* Severity, "this level and worse". Windows levels 0 (LogAlways), 4 and 5 count as info. */
typedef enum ev_severity { EV_CRITICAL = 1, EV_ERROR = 2, EV_WARNING = 3, EV_INFO = 4 } ev_severity;
extern const char *const ev_severity_names[5]; /* index by ev_severity; [0] unused */

/* One event, as read from Windows. */
typedef struct ev_record {
    ev_log log;
    char provider[EV_PROVIDER_MAX]; /* UTF-8, sanitized */
    uint32_t event_id;
    uint8_t level_raw;              /* Windows level: 1 critical ... 5 verbose, 0 always */
    uint64_t time_filetime;         /* TimeCreated, FILETIME UTC */
    uint64_t record_id;             /* EventRecordID: unique in its log, rising (Phase 12 item 1) */
} ev_record;

typedef struct ev_group {
    ev_log log;
    char provider[EV_PROVIDER_MAX];
    uint32_t event_id;
    ev_severity severity;           /* of the newest event in the group */
    uint32_t count;
    uint64_t first_filetime;
    uint64_t last_filetime;
    char *message;                  /* newest event's message, cleaned; NULL if none */
    bool message_truncated;
    bool message_attempted;
} ev_group;

/* Collects events into groups. Events must be fed newest first (we query in reverse),
 * so the first event of a group is its newest and is the one whose message is kept. */
typedef struct ev_grouper {
    arena *arena;
    ev_group *groups;
    size_t group_count;
    uint32_t *slots;                /* hash table: group index + 1, 0 = empty */
    size_t slot_count;              /* a power of two */
    const char *const *providers;   /* filter (exact, case-insensitive); NULL = all */
    size_t provider_count;
    uint64_t matched;               /* events that passed the provider filter */
    uint64_t dropped;               /* matched events whose new group did not fit */
    const ev_names *names;          /* Phase 12 item 3: this PC's names for the account mask; set by
                                     * the reader during a read; NULL = none known */
} ev_grouper;

ev_severity ev_severity_of(uint8_t level_raw);

/* A provider name we accept as a filter: 1-127 bytes of letters, digits, space . _ - / */
bool ev_provider_name_ok(const char *s, size_t len);

wp_status ev_grouper_init(ev_grouper *g, arena *a, const char *const *providers, size_t provider_count);

/*
 * Add one event. *group_index receives its group, or -1 if the provider filter rejected it
 * or the group table is full. *is_new is true when this event started the group (so it is
 * that group's newest event: the caller formats its message then).
 */
wp_status ev_grouper_add(ev_grouper *g, const ev_record *r, long *group_index, bool *is_new);

/* Store a group's message (UTF-16 already converted to UTF-8 by the caller): account
 * SIDs masked (ev_mask_sids), then cleaned and cut to EV_MESSAGE_MAX_CHARS characters. */
wp_status ev_grouper_set_message(ev_grouper *g, size_t group_index, const char *utf8, size_t len);

/*
 * Clean a message for output: text_clean (core/text.h) with whitespace collapsed. CR, LF
 * and tabs become spaces, runs of spaces collapse to one, control and invisible
 * characters become '?', and the text is cut after `max_chars` characters (never inside
 * a UTF-8 sequence). Returns true if cut.
 */
bool ev_message_clean(char *dst, size_t cap, const char *src, size_t len, size_t max_chars);

/*
 * Mask SIDs in place, default-deny (owner's rules, 2026-11-27/28; COLLECTOR_NOTES section 5):
 *  - a fixed allow-list of well-known SIDs (S-1-5-18, S-1-5-32-<alias>, S-1-1-0, ...) is kept;
 *  - S-1-5-21-<a>-<b>-<c>-<RID> becomes S-1-5-21-*-<RID> (the RID still tells accounts apart);
 *  - any other SID with more than two sub-authorities becomes S-1-<authority>-<first>-*,
 *    e.g. Entra ID S-1-12-1-<a>-<b>-<c>-<d> becomes S-1-12-1-*;
 *  - one or two sub-authorities, not on the list: kept (too short to identify anyone).
 * Returns the new length (never longer). ev_grouper_set_message calls it before cleaning
 * and cutting, so a SID at the 300-character cut cannot slip through half-masked.
 */
size_t ev_mask_sids(char *s, size_t len);

/*
 * Mask device instance IDs in place (owner's decision, 2026-12-04; rules in eventlog_ids.c):
 * ENUMERATOR\device-part\instance-part keeps the enumerator and the device part and has the
 * instance part replaced with '*'; a standalone 12-hex-digit run in the device part (a
 * Bluetooth address: not next to another hex digit, not inside braces) becomes '*' too. Returns
 * the new length (never longer). Called after ev_mask_sids, before the cut.
 */
size_t ev_mask_instance_ids(char *s, size_t len);

/*
 * Phase 12 item 3 (owner and engineering team, 2026-12-05; build\p12-batch5.md, after the survey of
 * 30 days of the owner's logs): account names and addresses masked in event message text. Each mask
 * works in place and never lengthens the text; each is idempotent (fuzz_privacy).
 *
 * ev_mask_accounts (eventlog_accounts.c):
 *   A1  <this PC's name>\<account>           -> <this PC's name>\*     anywhere
 *   A2  <label> <domain>\<account>            -> <domain>\*            after "user", "user name",
 *       "username", "account", "account name" (and so "on behalf of user", "logon user"), for any domain
 *       but the well-known ones kept (ev_well_known_domains)
 *   A3  \Users\<name>\  /Users/<name>/        -> \Users\*\             except Public, Default,
 *       Default User, All Users; also at the end of the text or a token, and the 8.3 short form
 *   A4  local@domain.tld (strict shape)       -> *@*
 *   A1 skips a path (ev_in_path; Phase 12a item 1): "Microsoft Office\root\..." on a PC named OFFICE.
 * ev_mask_pc_names (eventlog_pcname.c; Phase 12a item 1, build\p12a-batch1.md and -batch2.md):
 *   A5  this PC's name, any form, any case, in a name position only -> *
 *       <PC>\<account> (not in a path), "computer <PC>", "(<PC>)", "<PC>$", "\\<PC>\"
 *       Runs last in ev_mask_accounts: A1 and A2 find the account by the name before the backslash,
 *       so masking the name first would leave the account showing.
 * ev_mask_addresses (eventlog_addresses.c):
 *   B3  a hardware address, aa:bb:cc:dd:ee:ff or aa-bb-...  -> *
 *   B2  an IPv6 address (with "::" or eight groups), zone included -> *    except ::1 and ::
 *   B1  an IPv4 address in an address context -> *.*.*.*      except 127.0.0.0/8 and 0.0.0.0
 * Not masked (accepted limits): this PC's name outside those positions (A5; 0 of 179 on the owner's
 * PC), a workgroup or domain name (A2 keeps domains: "WORKGROUP\*$"), host names (B4), and an IPv4
 * address after "from" or "to" with no port (B1: those words precede versions too).
 */
/* Where A5 found this PC's name (Phase 12a item 1), for the dump's oracle. */
typedef enum ev_pc_place {
    EV_PC_ACCOUNT, EV_PC_COMPUTER, EV_PC_PARENS, EV_PC_DOLLAR, EV_PC_UNC, EV_PC_PLACES
} ev_pc_place;
extern const char *const ev_pc_place_names[EV_PC_PLACES];

/* What the masks replaced, counted for the developer dump's oracle (st may be NULL). */
typedef struct ev_mask_stats {
    uint32_t pc_account, label_account, profile, email, mac, ipv6, ipv4;
    uint32_t marks_dropped, marks_kept; /* Phase 12 item 4: ev_drop_direction_marks */
    uint32_t pc_name[EV_PC_PLACES];     /* Phase 12a item 1: A5, by place */
    uint32_t pc_name_form[EV_NAME_COUNT]; /* ... and by form (names[] index; equal forms count once) */
} ev_mask_stats;

extern const char *const ev_well_known_domains[];
extern const size_t ev_well_known_domain_count;

size_t ev_mask_accounts(char *s, size_t len, const ev_names *names, ev_mask_stats *st);

/* Phase 12a item 1 (eventlog_pcname.c). A5 alone, in place, never longer; ev_mask_accounts calls it
 * last. ev_count_pc_names counts what A5 would mask, changing nothing (the dump's "left after
 * masking", which must be 0). ev_in_path: is a name written at s[w], with `after` the character
 * that ends the account after its backslash ('\0' at the end), inside a path? True when `after`
 * is '\\' or '/', or the word glued to the name or the word before it holds '\\' or '/'.
 * ev_is_account_stop: a character that ends an account name (eventlog_accounts.c). */
size_t ev_mask_pc_names(char *s, size_t len, const ev_names *names, ev_mask_stats *st);
size_t ev_count_pc_names(const char *s, size_t len, const ev_names *names);
bool ev_in_path(const char *s, size_t w, char after);
bool ev_is_account_stop(char c);
size_t ev_mask_addresses(char *s, size_t len, ev_mask_stats *st);

/* Phase 12 item 4 (eventlog_marks.c): the direction marks U+200E, U+200F and U+061C removed where
 * at least one neighbour is not a letter or digit (Windows puts them around the parts of dates);
 * a mark between two letters or digits is kept, and text_clean shows it as '?'. In place, never
 * longer; st may be NULL. */
size_t ev_drop_direction_marks(char *s, size_t len, ev_mask_stats *st);

/* Every mask, in the agreed order: direction marks (item 4), SIDs, instance IDs, accounts,
 * addresses. Used by the sample message (ev_grouper_set_message) and the listed messages
 * (ev_page_add); `names` may be NULL. */
size_t ev_mask_message(char *s, size_t len, const ev_names *names, ev_mask_stats *st);

/* Phase 12a item 2, rule P1 (build\p12a-batch3.md): the masks of event text for other text from other
 * software that holds a path or a command (image paths, command lines, startup entries, service
 * paths, WMI operations). The same masks in the same order, without removing direction marks:
 * outside event text a mark keeps its '?' (DESIGN section 7). In place, never longer, idempotent;
 * `names` may be NULL. */
size_t ev_mask_text(char *s, size_t len, const ev_names *names, ev_mask_stats *st);

/* Order groups for output: severity (critical first), then count, then newest. */
void ev_grouper_sort(ev_grouper *g);

/* The written size of a listed message row holding `text` (NULL: no message):
 * EV_MSG_ROW_OVERHEAD plus the text's bytes plus one for each character JSON escapes (" and \).
 * Phase 10 item 6b; since Phase 12 in eventlog_page.c, which adds a row's count and first_utc. */
size_t ev_message_row_chars(const char *text);

/* ---- Win32 (eventlog_win.c) ------------------------------------------------------------ */

/* This PC's names, read locally with GetComputerNameExW (nothing is sent): the masks' names for
 * event text and, through collector_ops.pc_names, for every other tool (Phase 12a). */
void ev_this_pc_names(ev_names *out);

/* One page of a group's messages (Phase 12 item 1; core/eventlog_page.h). Declared here only
 * by name, so the query can point to one: a pointer to a struct needs only its name. */
struct ev_page;

/* Phase 12 item 3, the developer dump's oracle (--dump masks): called with every event read, this
 * PC's names, and its formatted message (NULL when it could not be formatted), before any mask. The
 * text lives until the next call only. A pointer to a function: the reader calls whatever is put
 * here. */
typedef void (*ev_each_message)(void *ctx, const ev_record *r, const ev_names *names, const char *utf8,
                                size_t len);

typedef struct ev_query {
    bool logs[EV_LOG_COUNT];        /* which logs to read */
    uint32_t minutes_back;
    ev_severity severity;           /* this level and worse */
    uint32_t max_events_per_log;
    uint32_t event_ids[EV_MAX_EVENT_IDS]; /* Phase 10 item 6c: in the query, numbers only */
    size_t event_id_count;          /* 0: every id */
    struct ev_page *page;           /* Phase 12 item 1: one page of one group, or NULL. When its
                                     * before_record is set, "EventRecordID < n" joins the query */
    ev_each_message each;           /* Phase 12 item 3: NULL, or called with every event (a dump) */
    void *each_ctx;
} ev_query;

typedef struct ev_log_result {
    bool queried;
    bool ok;
    uint32_t error;                 /* Win32 error when !ok, for degraded[] */
    uint64_t scanned;
    uint64_t unreadable;            /* events that could not be rendered (counted, skipped) */
    bool hit_limit;                 /* stopped at max_events_per_log */
    bool reach_read;                /* Phase 10 item 6c: the log's oldest event was asked for */
    uint64_t oldest_filetime;       /* ... its time; 0 with reach_read: the log is empty */
    uint32_t reach_error;           /* !reach_read and queried: the Win32 error */
} ev_log_result;

/* Read the logs newest first into `g`. `query_filetime` receives the wall clock just
 * before the first query. Per-log failures are in `results`, not the return value. */
wp_status ev_read(const ev_query *q, ev_grouper *g, ev_log_result results[EV_LOG_COUNT],
                  uint64_t *query_filetime);

#endif
