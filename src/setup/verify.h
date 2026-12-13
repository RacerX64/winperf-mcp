/*
 * verify.h - what `--verify-install` reports (Phase 13, batch 2, decision 5; DESIGN.md D24).
 * Pure: tests/test_verify.c. The Windows code (setup_cmds_win.c) gathers the facts, reading
 * only; this turns them into one line per check and the exit code.
 *
 * The command changes nothing, and says so. Whether the service is "wanted" is read from the
 * system (is it installed?), never from an option, so the command cannot be told to skip a
 * check.
 */
#ifndef WP_SETUP_VERIFY_H
#define WP_SETUP_VERIFY_H

#include <stdbool.h>

#include "setup/reg.h"

typedef enum verify_place {
    VERIFY_AT_USER,     /* this exe is %LOCALAPPDATA%\Programs\winperf-mcp\winperf-mcp.exe */
    VERIFY_AT_SERVICE,  /* this exe is the Program Files copy */
    VERIFY_ELSEWHERE    /* anywhere else: a build folder, a download */
} verify_place;

typedef enum verify_service {
    VERIFY_SVC_NONE,      /* no service named winperf-mcp */
    VERIFY_SVC_HERE,      /* registered as the Program Files copy */
    VERIFY_SVC_ELSEWHERE  /* registered as something else, unreadable, or its file is missing */
} verify_service;

typedef struct verify_client {
    bool recorded;       /* this program's record says it registered itself there */
    reg_state state;
    bool more;           /* the entry holds options added since this program wrote it (D22): said, never printed */
} verify_client;

typedef struct verify_facts {
    verify_place place;
    verify_service service;
    const char *service_registered; /* VERIFY_SVC_ELSEWHERE: what it is registered as, or why unknown */
    /* with the service (VERIFY_SVC_HERE) */
    bool folder_admin_only;         /* the Program Files folder can be changed by administrators only */
    const char *folder_why;         /* ... why not */
    bool service_running;
    bool service_same_build;        /* the running service reports this program's build */
    const char *service_state;      /* as server_info names it: "running", "absent", "version_mismatch"... */
    int service_token_restricted;   /* D14, from the service itself: 0 not reported, 1 write-restricted, 2 not */
    /* registrations */
    bool record_readable;
    verify_client client[REG_CLIENT_COUNT];
    /* the program answers: server_info ran in this process */
    bool answers;
} verify_facts;

/* Prints one line per check through `say` and returns the exit code: 0 every check passed,
 * 1 at least one failed. */
int verify_report(const verify_facts *f, void (*say)(void *ctx, const char *line), void *ctx);

#endif
