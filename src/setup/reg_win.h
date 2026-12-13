/*
 * reg_win.h - the Windows half of client registration, shared by reg_file_win.c (the steps on
 * the client's file) and reg_cmd_win.c (finding the files, the record, the commands). Not a
 * public header.
 */
#ifndef WP_SETUP_REG_WIN_H
#define WP_SETUP_REG_WIN_H

#include <windows.h>

#include "setup/reg.h"

typedef struct reg_win {
    const reg_client *client;
    wchar_t path[REG_PATH_MAX];      /* the client's configuration file */
    char path8[REG_PATH_MAX * 3];    /* the same in UTF-8, for messages and the record */
    wchar_t temp[REG_PATH_MAX + 16]; /* the temporary file beside it */
    const char *orig;                /* what the last read returned (the caller's buffer) */
    size_t orig_len;
    char sddl[4096];                 /* the original's owner and access rules, as SDDL text */
    DWORD attrs;                     /* the original's attributes */
    reg_record *record;              /* written by `save` */
    wchar_t record_path[REG_PATH_MAX];
    wchar_t record_dir[REG_PATH_MAX];
} reg_win;

/* reg_file_win.c: fills `o` with the operations on w->path. */
void reg_win_ops(reg_ops *o, reg_win *w);

/* reg_cmd_win.c */
void reg_win_say(void *ctx, const char *line);     /* one masked line on the terminal */
bool reg_win_running(void *ctx);                   /* the client's program is running */
wp_status reg_win_save(void *ctx);                 /* writes the record, or removes it when empty */
/* Reads this program's record of registrations (a missing file is an empty record). False: a
 * file is there that this program would not have written. For --diagnostics, which shows only
 * the clients' names. */
bool reg_win_record_read(reg_record *r);
/* Clears `w`, points it at `r`, finds the record's place and reads it. False as above. */
bool reg_win_prepare(reg_win *w, reg_record *r);
/* Sets w->path (and its UTF-8 form): the client's file the operations work on. */
bool reg_win_use_path(reg_win *w, const wchar_t *path);
bool reg_win_utf8(const wchar_t *w, char *out, size_t cap);
bool reg_win_wide(const char *s, wchar_t *out, size_t cap);

/* reg_target_win.c: what is installed on this PC, found by reading only. */
typedef struct reg_win_found {
    reg_places p;                          /* for reg_target_pick; its texts point into this struct */
    wchar_t service_dir[REG_PATH_MAX];     /* <Program Files as Windows reports it>\winperf-mcp */
    wchar_t service_exe[REG_PATH_MAX];     /* ...\winperf-mcp.exe */
    wchar_t user_exe[REG_PATH_MAX];        /* %LOCALAPPDATA%\Programs\winperf-mcp\winperf-mcp.exe */
    char service8[REG_PATH_MAX * 3], user8[REG_PATH_MAX * 3], registered8[REG_PATH_MAX * 3];
    bool self_is_service, self_is_user;    /* this exe is one of the two installed copies */
} reg_win_found;
void reg_win_find(const wchar_t *self, reg_win_found *f);

/* reg_target_win.c: the copy of the program a registration names (reg.h, reg_target_pick).
 * `self`: this exe's path. On REG_TARGET_OK `out` is the path to write; otherwise the reason
 * has been printed, unless `quiet`. Reads only. */
reg_target reg_win_target(const wchar_t *self, char *out, size_t cap, bool quiet);

/* The whole file `path` equals bytes[0..len). */
bool reg_win_file_equals(const wchar_t *path, const char *bytes, size_t len);

#endif
