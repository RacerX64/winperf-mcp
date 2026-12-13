/*
 * startup_parts.h - helpers shared by startup_win.c and tasks_win.c (not a public header).
 */
#ifndef WP_CORE_STARTUP_PARTS_H
#define WP_CORE_STARTUP_PARTS_H

#include <windows.h>

#include "core/startup.h"

/* A new, zeroed item of `source`, or NULL when the list is full (l->cut is then set). */
startup_item *startup_new_item(startup_list *l, startup_source source);

/* Wide text -> cleaned UTF-8 in the arena, at most `max_chars` characters. "" on failure,
 * NULL only when the arena is out of memory. */
const char *startup_clean_w(arena *a, const wchar_t *w, size_t max_chars);
/* Phase 12a: the same text raw (UTF-8, not cleaned, not cut), for the tool's masks. NULL when out of
 * memory. */
const char *startup_raw_w(arena *a, const wchar_t *w);

/* Fill executable / arguments / args_chars / command_problem from a wide command line
 * (startup_split_command, startup_check_command).
 * False only when the arena is out of memory. */
bool startup_set_command(arena *a, startup_item *it, const wchar_t *cmd);

/* FileDescription and CompanyName from the version resource of `exe` (cleaned UTF-8; a
 * leading %ProgramFiles% and the like is replaced by its known folder, never read from the
 * environment). Both NULL when the path is relative or the file has none; *error is the
 * Win32 error when the read failed. Shared with services_cfg_win.c. */
void startup_version_info(arena *a, const char *exe, const char **description, const char **company, uint32_t *error);

/* Scheduled tasks with a logon or boot trigger (tasks_win.c). COM must be initialised. */
wp_status startup_read_tasks(arena *a, startup_list *l);

#endif
