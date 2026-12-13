/*
 * reg.h - registering this program with an AI client, and undoing it: the order of the steps
 * (Phase 13, decision 5; build\p13-batch1.md and the owner's conditions of 2026-12-07).
 *
 * The steps touch a file that belongs to another program, so the order is fixed here and
 * tested on fake operations (tests/test_reg.c), as the service install is (svc_install.h):
 *
 *   1. the client must not be running (it rewrites its own file);
 *   2. read the file: never through a link, only an ordinary file, under the size ceiling;
 *   3. work out the new text in memory (cfg_edit.h); any doubt is a refusal;
 *   4. say what will change, and its undo;
 *   5. note the intent in the record, so an entry is never left without one;
 *   6. make a backup beside the file and compare it byte for byte;
 *   7. write the new text to a temporary file beside the original, with the original's
 *      security and attributes, and read it back;
 *   8. check again that the client is not running, then rename the temporary file over the
 *      original: one step, so the file is never half-written;
 *   9. read the file back.
 * A failure at any step before 8 leaves the original untouched, removes the temporary file
 * and puts the record back. Nothing that was read from the client's file is ever printed,
 * logged or recorded.
 *
 * C note: `reg_ops` is a struct of function pointers. The real ones (reg_file_win.c) call
 * Windows; the tests supply fakes that can fail at any step.
 */
#ifndef WP_SETUP_REG_H
#define WP_SETUP_REG_H

#include "core/status.h"
#include "setup/reg_record.h"

/* What reading the client's file found. */
typedef enum reg_file {
    REG_FILE_OK = 0,
    REG_FILE_ABSENT,
    REG_FILE_LINK,         /* the file or its folder is a symbolic link or junction */
    REG_FILE_NOT_ORDINARY, /* a folder, a device, read-only, or one of several names for the same file */
    REG_FILE_TOO_LARGE,    /* over CFG_MAX_BYTES */
    REG_FILE_UNREADABLE
} reg_file;

typedef struct reg_ops {
    void *ctx;
    void (*say)(void *ctx, const char *line); /* one line for the person; the implementation masks it */
    bool (*running)(void *ctx);               /* the client's program is running */
    reg_file (*read)(void *ctx, char *buf, size_t cap, size_t *len);
    wp_status (*backup)(void *ctx, char *name, size_t cap); /* a copy beside the file, compared; its path in `name` */
    void (*drop_backup)(void *ctx, const char *name);
    wp_status (*write_temp)(void *ctx, const char *text, size_t len);
    wp_status (*commit)(void *ctx);           /* the rename */
    void (*discard_temp)(void *ctx);
    wp_status (*verify)(void *ctx, const char *text, size_t len); /* the file now reads as `text`, security as before */
    wp_status (*save)(void *ctx);             /* write the record */
    const char *(*path)(void *ctx);           /* the client's file, for messages and the record */
} reg_ops;

/* Working memory, from the caller: two texts of `cap` bytes (at least CFG_MAX_BYTES +
 * CFG_ADD_ROOM) and the editor's workspace. */
typedef struct reg_mem {
    char *text, *out;
    size_t cap;
    cfg_work *work;
    char *spare; /* a third text of `cap` bytes: the file without the old entry, while one is replaced */
} reg_mem;

/*
 * Which copy of the program a registration names (batch 2, decision 2, option C; DESIGN.md
 * D22): never the copy the command happens to run from, always the copy the AI apps should
 * run. `reg_places` is what the command found on this PC.
 *   1. the service is installed and its file is in Program Files: that file
 *   2. otherwise the user's copy, %LOCALAPPDATA%\Programs\winperf-mcp\winperf-mcp.exe
 *   3. neither: not installed, nothing is registered
 * A service registered with any other program than that file (or one whose registration cannot
 * be read, or whose file is missing) is not this program's install: nothing is registered, and
 * the command says where the service is registered.
 * The copy chosen must be byte for byte the copy that is running; if not (an upgrade that did
 * not finish, or a developer's build beside an older installed one) nothing is registered.
 * So a build folder's exe is never the path written.
 */
typedef struct reg_places {
    bool service_elsewhere;   /* a service named winperf-mcp is registered, but not as service_path's file */
    const char *service_registered; /* ... what it is registered as (its command), or why that is unknown */
    bool service;             /* the service is installed and its file is service_path */
    bool service_same;        /* ... and that file is byte for byte the running exe */
    const char *service_path; /* %ProgramFiles%\winperf-mcp\winperf-mcp.exe */
    bool user;                /* the user's copy exists */
    bool user_same;
    const char *user_path;
} reg_places;

typedef enum reg_target {
    REG_TARGET_OK, REG_TARGET_NOT_INSTALLED, REG_TARGET_DIFFERS, REG_TARGET_SERVICE_ELSEWHERE
} reg_target;

/* *path: the copy chosen (also for REG_TARGET_DIFFERS, for the message); what the service is
 * registered as for REG_TARGET_SERVICE_ELSEWHERE; NULL when not installed. */
reg_target reg_target_pick(const reg_places *p, const char **path);

/* What --verify-install says of one registration in the record (reads only). */
typedef enum reg_state {
    REG_STATE_OK,          /* the entry is this program's own and names `target` (D22) */
    REG_STATE_OTHER_COPY,  /* this program's own, but for another copy than `target` */
    REG_STATE_CHANGED,     /* an entry of that name is there; its command no longer names this program's copy */
    REG_STATE_GONE,        /* the entry, or the whole file, is gone */
    REG_STATE_UNREADABLE   /* the file cannot be read as this program requires (a link, not JSON...) */
} reg_state;
/* *more: the entry holds more than this program wrote (arguments or keys added since). */
reg_state reg_entry_state(const reg_ops *o, const reg_entry *e, const char *target, const reg_mem *m, bool *more);

/* Exit codes of both commands. */
#define REG_DONE 0     /* done, or nothing to do */
#define REG_FAILED 1   /* a step failed; what was undone is printed */
#define REG_REFUSED 3  /* not attempted: the reason and the manual steps are printed */

/* Adds the entry for `command` (this program's path) to the client's file. `e`: this client's
 * record entry, updated. */
int reg_register(const reg_ops *o, const reg_client *c, reg_entry *e, const char *command, const reg_mem *m);

/* Removes the entry this program recorded in `e`, whole, if its command still names the copy
 * the record holds (D22); what the person added inside it goes with it, and that is said. */
int reg_unregister(const reg_ops *o, const reg_client *c, reg_entry *e, const reg_mem *m);

/* One line about the client's file for --list-clients: what is there and whose it is. */
void reg_describe(const reg_ops *o, const reg_client *c, const reg_entry *e, const char *command, const reg_mem *m);

/* The manual steps for a client, printed with every refusal. */
void reg_say_steps(const reg_ops *o, const reg_client *c, const char *command);

#endif
