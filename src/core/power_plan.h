/*
 * power_plan.h - the active power plan's name (power_plan_win.c; COLLECTOR_NOTES section 9).
 */
#ifndef WP_CORE_POWER_PLAN_H
#define WP_CORE_POWER_PLAN_H

#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define POWER_PLAN_MAX_CHARS 64u

/*
 * The active scheme's friendly name, cleaned UTF-8 from `a`, in *name; NULL with the
 * Win32 error in *win_error when Windows refuses. Returns WP_ERR_NOMEM only.
 */
wp_status power_plan_read(arena *a, char **name, uint32_t *win_error);

#endif
