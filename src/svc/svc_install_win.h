/*
 * svc_install_win.h - the Windows operations behind svc_install.h, shared by
 * svc_install_win.c (paths, folders, the copy, the entry point) and svc_scm_win.c (the
 * Service Control Manager and the Parameters key). Not a public header.
 */
#ifndef WP_SVC_INSTALL_WIN_H
#define WP_SVC_INSTALL_WIN_H

#include "svc/svc_win.h"

#include <winsvc.h>

#include "svc/svc_install.h"

#define INST_PATH_CHARS 520u

typedef struct inst_win {
    wchar_t wpath[INST_PATH_COUNT][INST_PATH_CHARS]; /* indexed by inst_path */
    char upath[INST_PATH_COUNT][INST_PATH_CHARS * 3];/* the same in UTF-8, for messages */
    wchar_t exe_new[INST_PATH_CHARS];                /* INST_EXE + ".new" */
    wchar_t self[INST_PATH_CHARS];                   /* this running exe */
    wchar_t user_sid[200];                           /* the allowed user's SID */
    char user_text[400];                             /* who, in words, masked (Phase 12a item 5) */
    bool other_user;                                 /* the command runs as another account than the allowed, signed-in one */
    char service_sid[200];                           /* NT SERVICE\winperf-mcp, once registered */
    SC_HANDLE scm;
} inst_win;

/* svc_scm_win.c: the inst_ops members that talk to the SCM and the registry. */
inst_svc_state inst_win_service_state(void *ctx);
wp_status inst_win_stop_service(void *ctx);
wp_status inst_win_start_service(void *ctx);
wp_status inst_win_create_service(void *ctx);
wp_status inst_win_update_service(void *ctx);
wp_status inst_win_configure_service(void *ctx);
wp_status inst_win_set_allowed_user(void *ctx);
wp_status inst_win_delete_service(void *ctx, bool *marked);

/* The ProcessEvents switch (svc_install_win.c): 1 present, 0 absent, -1 unreadable. */
int inst_win_pev_read(void *ctx, uint32_t *value);
wp_status inst_win_pev_write(void *ctx, uint32_t value);
wp_status inst_win_pev_delete(void *ctx);

/* svc_allowed_win.c: fills user_sid, user_text and other_user. `name8` is --allow-user's name or
 * NULL. False, with a line printed when there is something to say, if no account can be settled. */
bool inst_win_allowed_user(inst_win *w, const char *name8);

/* One line on the terminal (svc_install_win.c). */
void inst_win_say(void *ctx, const char *line);

#endif
