/*
 * logfile.h - the front-end's own log file (Phase 13, batch 2, decision 3; DESIGN.md D24).
 *
 * A front-end started without --log-file also writes its log lines to
 *   %LOCALAPPDATA%\winperf-mcp\logs\frontend.log
 * so a bug report can carry them (--diagnostics reads its end, by allow-list). The lines are
 * the ones the AI app's own log gets: which tools were called, with arguments masked, never an
 * answer. --no-log-file turns the file off.
 *
 * The rules (the design reviewer's conditions, 2026-12-08):
 *   - Size. The file never passes LOGFILE_CAP_BYTES. A line that would pass it first renames
 *     the file to "frontend.log.1" (replacing the one before), so at most two files, 512 KiB in
 *     total, exist. If the rename is refused (another program holds the file) the file is
 *     emptied instead; if that is refused too, the line is not written.
 *   - Several front-ends write to it at once (each AI app starts its own). Each line is one
 *     append, made while holding a lock all front-ends share, and the file is opened and closed
 *     for each line. So lines are never mixed together or lost, and no front-end keeps a
 *     handle that would block the rename.
 *   - Access. The folder and the files are created for the user's account only.
 *   - Never through a link: a file or folder that is a reparse point is refused.
 *
 * C note: `logfile` holds no Windows types, so this header can be included anywhere; the
 * handles are kept as `void *` and the Windows code (logfile_win.c) knows what they are.
 */
#ifndef WP_CORE_LOGFILE_H
#define WP_CORE_LOGFILE_H

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#include "core/status.h"

#define LOGFILE_CAP_BYTES (256u * 1024u) /* one file; with the older one, 512 KiB */
#define LOGFILE_PATH_CHARS 520u
#define LOGFILE_LOCK_WAIT_MS 500u        /* longer than this for the lock: the line is dropped */

/* Why lines were dropped, one count per reason (Phase 14; build\p13-issue-flakes.md). For a
 * test to print when it fails: never logged, never in a tool's answer, and nothing in the
 * program reads it. The six drop counts add up to logfile.dropped (rename_refused is not one of them).
 *
 * C note: this is a struct used as a member of another struct (logfile.why below). The
 * counts live inside each logfile, so memset in logfile_open sets them all to 0. */
typedef struct logfile_drops {
    uint64_t lock_timeout;      /* another writer held the lock longer than LOGFILE_LOCK_WAIT_MS */
    uint64_t lock_failed;       /* the wait for the lock itself failed */
    uint64_t open;              /* the file could not be opened */
    uint64_t open_after_rename; /* full, renamed to the older file, and the new file could not be opened */
    uint64_t empty;             /* full, the rename refused, and the file could not be emptied either */
    uint64_t write;             /* the write failed or was short */
    uint64_t rename_refused;    /* not a drop: how often a full file could not be renamed */
    uint32_t last_error;        /* the Windows error of the newest drop; 0 for a lock timeout */
} logfile_drops;

typedef struct logfile {
    wchar_t path[LOGFILE_PATH_CHARS];
    wchar_t older[LOGFILE_PATH_CHARS + 2]; /* path with ".1" */
    uint64_t cap;
    void *lock;      /* a named mutex shared by every front-end; NULL = closed */
    void *security;  /* the security descriptor a new file gets; NULL = the folder's */
    uint64_t dropped; /* lines not written (the lock, or a refused rename and truncation) */
    logfile_drops why; /* the same lines, counted by reason */
} logfile;

/* The default log's path. False when Windows does not give the folder. */
int logfile_default_path(wchar_t *out, size_t cap_chars);

/* Opens the default log: makes the folders, for the user only, and checks the file can be
 * appended to. On failure *win_error is the Windows error of the step that failed. */
wp_status logfile_open_default(logfile *f, uint32_t *win_error);

/* For the front-end: opens the default log and makes it `log`'s third place. On failure it
 * says why through `log` (to the app) and returns 0. logfile_say_where writes the one line
 * that tells whoever reads the app's log that this file exists and how to turn it off. */
struct wp_log;
int logfile_attach_default(logfile *f, struct wp_log *log);
void logfile_say_where(struct wp_log *log);

/* The same writer on any path, with its own cap and lock name (the tests). `user_only`: new
 * files are created for the user's account only. The folder must exist. */
wp_status logfile_open(logfile *f, const wchar_t *path, uint64_t cap, const wchar_t *lock_name, int user_only,
                       uint32_t *win_error);

/* One line (it ends with '\n'). The shape wp_log.sink wants: ctx is the logfile. */
void logfile_write(void *ctx, const char *line, size_t len);

void logfile_close(logfile *f);

#endif
