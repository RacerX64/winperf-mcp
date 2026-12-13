/*
 * diag.h - the text of the diagnostics file (`--diagnostics FILE`; Phase 13, decision 9 and the
 * design reviewer's conditions of 2026-12-08). Pure: tests/test_diag.c.
 *
 * This is the one output of the program that is meant to be posted in public, so it is written
 * the other way round from a tool's answer: nothing is in it unless a function here puts it
 * there, and every line passes the masks on its way in, whoever wrote the text.
 *
 * What a line goes through (diag_add), in this order:
 *   1. cut at DIAG_LINE_MAX bytes, on a whole UTF-8 character; control characters become '?'
 *   2. the masks every tool uses (ev_mask_text): SIDs, <PC>\account, \Users\<name>\, e-mail
 *      addresses, hardware and IP addresses in an address context
 *   3. this PC's own words (diag_names: the account name, the profile folder's name, the PC's
 *      names), wherever one stands as a whole word, in any letter case -> *
 *   4. every dotted IPv4 address, in any context -> *.*.*.*   (not on a line added with
 *      DIAG_KEEP_DOTTED, which is for a version number this program read itself)
 *
 * The cap: the file never passes `cap` bytes. A line that would not fit whole is left out with
 * every line after it, and diag_end says so on a last line of its own, so the file always ends
 * on a whole line.
 *
 * C note: `diag_out` does not own its buffer. The caller hands in the memory and its size
 * (a pointer and a length travel together in C; the pointer alone does not know how much room
 * it points at) and reads the finished text back from the same place.
 */
#ifndef WP_SETUP_DIAG_H
#define WP_SETUP_DIAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/eventlog.h" /* ev_names, the masks */
#include "core/log.h"      /* WP_FORMAT_STRING */
#include "mcp/json.h"
#include "setup/reg_record.h"

#define DIAG_CAP (256u * 1024u)  /* the whole file */
#define DIAG_LINE_MAX 2200u      /* one line, before the masks: a whole log line (LOG_LINE_MAX) fits */
#define DIAG_END_ROOM 160u       /* kept free for the line that says the file was cut */
#define DIAG_WORDS 6u
#define DIAG_LOG_LINES 120u      /* the most lines taken from the end of one log */

#define DIAG_FIRST_LINE                                                                                      \
    "winperf-mcp diagnostics file. It holds this program's version, the Windows version, the CPU, memory "    \
    "and GPU model names, whether each tool ran, and the last lines of this program's own logs, with names "   \
    "and addresses masked. It holds no tool's answers, no program names and nothing from an AI app's "         \
    "configuration. Nothing was sent anywhere. Read it before you attach it to anything."

#define DIAG_KEEP_DOTTED 1u /* diag_add flag: a version number read by this program; step 4 is skipped */

/* This PC's own words. word[] holds the account name and the profile folder's name (and
 * anything else the caller knows to be personal); "" entries are skipped. */
typedef struct diag_names {
    ev_names pc;
    char word[DIAG_WORDS][EV_NAME_MAX];
} diag_names;

typedef struct diag_out {
    char *buf;
    size_t cap, len;
    bool cut;             /* a line did not fit: nothing more is added */
    unsigned left_out;    /* lines not added because of the cut */
    const diag_names *names;
} diag_out;

/* Starts the file in buf[0..cap) with DIAG_FIRST_LINE. cap is at most DIAG_CAP and at least
 * the first line plus DIAG_END_ROOM (a smaller buffer gives an empty, cut file). */
void diag_begin(diag_out *d, char *buf, size_t cap, const diag_names *names);

/* One line (a '\n' is added; one inside `text` becomes '?'). */
void diag_add(diag_out *d, unsigned flags, const char *text);
void diag_addf(diag_out *d, unsigned flags, WP_FORMAT_STRING const char *fmt, ...) WP_PRINTF_ATTR(3, 4);

/* Ends the file: when lines were left out, the last line says so. Returns the length. */
size_t diag_end(diag_out *d);

/* Step 3 and step 4 alone, in place, never longer (for the tests). Returns the new length. */
size_t diag_mask_words(char *s, size_t len, const diag_names *names);
size_t diag_mask_ipv4(char *s, size_t len);

/* For log lines only: "0x" and nine or more hex digits -> "0x*", so nothing shaped like a
 * pointer into this program's memory stays, and an eight-digit error code or access mask does.
 * In place, never longer. */
size_t diag_mask_pointers(char *s, size_t len);

/* The facts of server_info's answer (`data`, the tool's "data" object): this program's version
 * and build, and the service's state, version, build and process-event state. Values are read
 * by key; nothing else of the answer is written. */
void diag_server_facts(diag_out *d, yyjson_mut_val *data);

/* One tool's outcome: "ran" with its time, whether the service answered, and each degraded[]
 * reason with the number of fields it covers; or "failed" with the tool's error text. Nothing
 * of the answer's data is written. `result` is the whole answer (NULL when the tool failed).
 * `wall_ms`: how long the call took. */
void diag_tool(diag_out *d, const char *name, bool handled, bool is_error, const char *error_text,
               yyjson_mut_val *result, uint64_t wall_ms);

/* Which AI apps this program registered itself with: the clients' names and nothing else of
 * the record (not the file edited, the command written or the backup's name). NULL: the record
 * could not be read. */
void diag_clients(diag_out *d, const reg_record *r);

/* The last lines of one of this program's logs, by allow-list (diag_logkinds.h lists every log
 * message this program writes, and its kind). `text[0..len)` is the end of the log file;
 * `from_start` says it begins at the file's first byte (otherwise its first, partial, line is
 * dropped). A line is shown only when it is of a listed kind that is shown; text a caller
 * supplied (a tool's arguments, a method name) is replaced by a note; of a kind marked "last
 * two", only the last two lines are shown; the last DIAG_LOG_LINES of what remains are shown.
 * A line that names a program, and a line of no listed kind, is left out; the last line of the
 * section counts each. Every line shown then goes through diag_add like any other. */
void diag_log_tail(diag_out *d, const char *title, const char *text, size_t len, bool from_start);

#endif
