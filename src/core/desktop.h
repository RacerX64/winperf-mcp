/*
 * desktop.h - facts about the user's desktop that a process list cannot show
 * (desktop_win.c; COLLECTOR_NOTES section 8).
 *
 * In a later phase the service runs in session 0 and cannot see the user's desktop; there
 * the stdio proxy, which runs in the user's session, supplies this (DESIGN.md section 5).
 */
#ifndef WP_CORE_DESKTOP_H
#define WP_CORE_DESKTOP_H

#include <stdint.h>

/* The pid that owns the foreground window, or 0 when there is none or it cannot be read
 * (a locked workstation, a secure desktop, a session without a desktop). */
uint32_t desktop_foreground_pid(void);

#endif
