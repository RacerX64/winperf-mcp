/*
 * svc_main.h - `winperf-mcp --service` (Phase 6). Windows-only: svc_main_win.c.
 */
#ifndef WP_SVC_MAIN_H
#define WP_SVC_MAIN_H

#include <stdbool.h>

#include "core/log.h"

/*
 * Hand the process to the Service Control Manager and run the service until it stops.
 * Returns the process exit code: 0 after a clean stop, 2 when not started by the SCM (run
 * from a console: a message on stderr says so), 1 on any other failure.
 */
int svc_main(log_level level, bool gpu_vendor_off);

/*
 * `--install-service [--allow-user DOMAIN\name] [--process-events on|off]` and
 * `--uninstall-service`, from an elevated terminal (svc_install.h; svc_install_win.c).
 * `allow_user` NULL: the terminal's own account. `process_events` 1 on, 0 off, -1 not given
 * (keep an existing value; none: on). Returns the exit code (0 done, 1 failed and undone, 2
 * refused before any change).
 */
/* For the installer (Phase 13, build\p13-screens.md, decisions A and B). START: a new install
 * also starts the service, so history works when the installer closes. WAIT_ON_ERROR: when the
 * command fails, its console window stays until Enter is pressed, so the administrator who
 * approved it can read why; the installer itself only learns the exit code. */
#define SVC_INSTALL_START 1u
#define SVC_INSTALL_WAIT_ON_ERROR 2u
int svc_install_main(bool uninstall, const char *allow_user, int process_events, unsigned flags);

/*
 * `--process-events on|off` (Phase 7, D20; owner 2026-12-02, P2), elevated terminal only, never
 * an MCP tool: the switch, the session permission and a reload of the running service, each
 * change printed with its undo, then the resulting state in three lines. Returns the exit code
 * (svc_pevcmd.h: 0 done or nothing to change, 1 a Windows step failed, 3 not elevated, 4 the
 * session failed to start, 5 no answer within 30 s, 6 stop not confirmed, 7 service not
 * running, 8 service not installed).
 */
int svc_pevcmd_main(bool on);

/*
 * `--etw-access show | grant RIGHT [RIGHT...] | remove` (Phase 7, D20), elevated terminal only,
 * never an MCP tool: the service SID's permission on our own trace session's GUID, printed before
 * and after every change (svc_etw_access_win.c). `argv[0]` is the action. Returns the exit code
 * (0 done, 1 Windows refused, 2 bad arguments or not elevated).
 */
int svc_etw_access_main(int argc, char **argv);

#endif
