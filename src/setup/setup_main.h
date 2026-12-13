/*
 * setup_main.h - the command-line actions that register this program with an AI client
 * (Phase 13, decision 5; DESIGN.md D22). Never MCP tools: an assistant cannot reach them
 * through this program. Whoever can run commands on the PC can run them: a person at a
 * terminal, the installer, or an agent that has a terminal.
 *
 *   --list-clients                 what is found for each client, and whose entry it is
 *   --register-client <name>       add this program to that client's configuration
 *   --unregister-client <name>     remove the entry this program added, if still as written
 * <name>: claude-desktop or antigravity.
 *
 *   --diagnostics <file>           write one text file for a bug report (diag.h): masked, never
 *                                  sent, never over an existing file
 *   --verify-install               check the installed program; changes nothing (verify.h)
 *   --uninstall-user               remove what this program wrote in the user's account
 */
#ifndef WP_SETUP_MAIN_H
#define WP_SETUP_MAIN_H

#include <stdbool.h>
#include <stddef.h>

/* argv[0] is the action. Exit codes: 0 done or nothing to do, 1 a step failed, 2 a bad
 * command line, 3 refused with the reason and the manual steps printed. */
int setup_main(int argc, char **argv);

/* `--diagnostics FILE` (diag_win.c); setup_main passes it on. argv[0] is the action. Exit
 * codes: 0 written, 1 a step failed, 2 a bad command line, 3 refused (the file exists). */
int diag_main(int argc, char **argv);

/* `--verify-install` and `--uninstall-user` (setup_cmds_win.c; DESIGN.md D24). argv[0] is the
 * action; neither takes anything else. --verify-install: 0 every check passed, 1 a check
 * failed, 2 a bad command line; it changes nothing. --uninstall-user: 0 nothing of this
 * program is left in the user's account, 1 something is left (listed), 2 a bad command line. */
int verify_main(int argc, char **argv);
int uninstall_user_main(int argc, char **argv);

/* Is this argument one of the setup actions? (main.c hands those to setup_main.) */
bool setup_is_action(const char *arg);

/* The service as this process sees it, from server_info run in this process (diag_win.c).
 * Returns whether server_info answered. `state`: as server_info names it. */
bool setup_server_info(bool *service_running, bool *same_build, char *state, size_t state_cap, int *token_restricted);

#endif
