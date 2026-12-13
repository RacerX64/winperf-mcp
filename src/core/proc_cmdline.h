/*
 * proc_cmdline.h - another process's command line, read with PROCESS_QUERY_LIMITED_INFORMATION
 * only (Issue #4, option (b); DESIGN.md D11). proc_cmdline_win.c; COLLECTOR_NOTES section 7.
 *
 * The route: NtQueryInformationProcess with class ProcessCommandLineInformation. Microsoft
 * Learn's page for that function does not list this class (it lists 0, 7, 26, 27, 29, 64,
 * 75), so it is semi-documented, like ThreadQuerySetWin32StartAddress: looked up at run time,
 * and when it is missing or refused the caller reports null plus a degraded[] reason. Never
 * PROCESS_VM_READ, never a second attempt with other rights.
 *
 * Command lines can hold passwords and tokens. This module never logs them; the caller
 * decides whether the text leaves the process at all (PC_WANT_TEXT).
 *
 * The visible text ends at the first NUL (U+0000) inside the string Windows returns (owner's
 * rule, 2026-12-03): a program that blanks a password in its own command line after reading it
 * often writes a NUL there, and Task Manager and Win32_Process stop at it. The units after it
 * are never cleaned, hashed, counted or returned as text; `chars` and `fnv32` describe the
 * visible part only.
 */
#ifndef WP_CORE_PROC_CMDLINE_H
#define WP_CORE_PROC_CMDLINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

/* Where reading stopped. */
typedef enum pc_stage {
    PC_STAGE_DONE,          /* read */
    PC_STAGE_UNAVAILABLE,   /* NtQueryInformationProcess not found in ntdll */
    PC_STAGE_OPEN,          /* OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) refused: error is Win32 */
    PC_STAGE_NOT_SAME,      /* the pid now belongs to another process (creation time differs) */
    PC_STAGE_QUERY,         /* the class was refused: error is the NTSTATUS */
    PC_STAGE_MALFORMED      /* the answer did not fit the buffer it came in (never read further) */
} pc_stage;

/* Flags for proc_cmdline_read. */
#define PC_WANT_TEXT 0x1u   /* the visible text, cleaned and cut (`text`, `cut`) */
#define PC_WANT_RAW 0x2u    /* every unit Windows returned, NULs included (`raw`): only for the
                               --dump access units probe of one named pid, never for a tool */

#define PC_NO_NUL 0xFFFFFFFFu

typedef struct proc_cmdline {
    pc_stage stage;
    uint32_t error;         /* Win32 error (PC_STAGE_OPEN) or NTSTATUS (PC_STAGE_QUERY); else 0 */
    uint32_t chars;         /* visible length in UTF-16 units: up to the first NUL (DONE only) */
    uint32_t fnv32;         /* FNV-1a 32 of the visible units as UTF-16LE bytes: lets an oracle
                               compare without the text being written anywhere (DONE only) */
    bool nul_cut;           /* a NUL ended the visible text before Windows' Length (DONE only) */
    char *text;             /* cleaned UTF-8 of the visible part, at most max_chars characters;
                               NULL unless DONE and PC_WANT_TEXT */
    bool cut;               /* text was cut at max_chars */
    /* Phase 12a item 2 (rule P1): the converted text before cleaning and the cut, for the tool to
     * mask, clean and cut (core/privacy_text.h); text_raw_short when Windows' text went on past
     * what was converted (twice max_chars units). NULL unless DONE and PC_WANT_TEXT. */
    const char *text_raw;
    size_t text_raw_len;
    bool text_raw_short;
    /* PC_WANT_RAW only (the units probe): */
    uint32_t length_units;      /* the UNICODE_STRING's Length / 2 */
    uint32_t max_length_bytes;  /* its MaximumLength */
    uint32_t first_nul;         /* index of the first NUL, or PC_NO_NUL */
    const uint16_t *raw;        /* length_units units, copied into the arena */
} proc_cmdline;

/*
 * Open `pid` with PROCESS_QUERY_LIMITED_INFORMATION and read its command line. If
 * `expected_create_100ns` is not 0 the process's creation time must equal it (else
 * PC_STAGE_NOT_SAME). With PC_WANT_TEXT the visible text is cleaned (TEXT_KEEP_SPACES) and cut
 * to `max_chars` characters. Returns WP_ERR_NOMEM only; refusals are recorded in `out`.
 */
wp_status proc_cmdline_read(arena *a, uint32_t pid, uint64_t expected_create_100ns, unsigned flags,
                            size_t max_chars, proc_cmdline *out);

/*
 * The pure end of a read (proc_cmdline.c; also used by the tests' fake): from the `count`
 * UTF-16 units Windows returned, set stage DONE, chars, nul_cut and fnv32 for the visible
 * part (up to the first NUL) and, with PC_WANT_TEXT, its cleaned text cut to max_chars.
 * Does not touch the PC_WANT_RAW fields.
 */
wp_status pc_finish(arena *a, const uint16_t *units, size_t count, unsigned flags, size_t max_chars,
                    proc_cmdline *out);

const char *pc_stage_name(pc_stage s);

#endif
