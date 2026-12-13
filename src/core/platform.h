/*
 * platform.h - the small set of operating-system services the protocol layer needs.
 *
 * The real implementation is platform_win.c. Unit tests link tests/support/platform_fake.c
 * instead, which returns fixed values (a fixed PID, a fixed clock) so test output is
 * reproducible. Collectors added in later phases call Win32 directly; this header is only
 * for the few things the protocol and logging code need.
 */
#ifndef WP_CORE_PLATFORM_H
#define WP_CORE_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h> /* fixed-width integers: uint32_t is exactly 32 bits, uint64_t 64 */
#include <stdio.h>

#include "core/arena.h"
#include "core/status.h"

/* "2026-11-26T12:40:03.512Z" is 24 characters + the terminating zero. */
#define PLATFORM_ISO_TIME_CAP 25u

/* Put stdin/stdout into binary mode so the C runtime never turns "\n" into "\r\n". */
void platform_init_stdio(void);

/* Load DLLs from System32 only, for the rest of the process (DESIGN.md D19): the first
 * call in wmain, in every mode. The link flag /DEPENDENTLOADFLAG:0x800 does the same for the
 * exe's own imports. */
void platform_harden_dll_search(void);

/*
 * Read whatever is available on stdin, up to `cap` bytes, blocking until at least one
 * byte arrives. Stores the count in *got. *got == 0 with WP_OK means end of input.
 */
wp_status platform_read_stdin(char *buf, size_t cap, size_t *got);

/* Bytes already waiting on stdin (a pipe), without reading them or blocking; 0 if stdin
 * is not a pipe or the count cannot be read. For the "client did not wait" log line. */
size_t platform_stdin_pending(void);

/* Write all `len` bytes to stdout and flush. The only way anything reaches stdout. */
wp_status platform_write_stdout(const char *data, size_t len);

/* Write all `len` bytes to stderr (best effort; errors are ignored). */
void platform_write_stderr(const char *data, size_t len);

uint32_t platform_pid(void);
bool platform_is_elevated(void);

/* Current UTC time as ISO-8601 with milliseconds, e.g. "2026-11-26T12:40:03.512Z". */
void platform_utc_now_iso(char *buf, size_t cap);

/* CPU time (user + kernel) used by this process so far, in microseconds. Windows updates
 * it at the clock tick (about 15.6 ms), so short steps often read as 0. */
uint64_t platform_process_cpu_us(void);

/* This process's private bytes: PROCESS_MEMORY_COUNTERS_EX.PrivateUsage, which Learn defines
 * as the Commit Charge, "the total amount of private memory that the memory manager has
 * committed" for the process (the same figure as process_detail's commit_bytes). 0 if it
 * cannot be read. */
uint64_t platform_process_private_bytes(void);

/* A steady clock in microseconds (QueryPerformanceCounter), for timing steps that are too
 * short for platform_process_cpu_us. Wall time, so it includes any waiting. */
uint64_t platform_steady_us(void);

/*
 * Open `utf8_path` for appending (creating it if needed). If the existing file is larger
 * than `rotate_bytes`, it is first renamed to "<path>.1" (replacing any older .1).
 * Returns NULL on failure.
 */
FILE *platform_open_log(const char *utf8_path, uint64_t rotate_bytes);

/*
 * Convert the wide (UTF-16) command line that wmain() receives into UTF-8 strings, so the
 * rest of the program sees text the same way JSON and MCP do. The strings and the array of
 * pointers to them come from `a`. A `char **` is "a pointer to the first of several
 * pointers to strings": the same shape as main()'s argv.
 *
 * Returns WP_ERR_INVALID if an argument is not valid UTF-16 (an unpaired surrogate), so
 * a path is never silently changed into a different path.
 */
wp_status platform_utf8_argv(int argc, wchar_t **wargv, arena *a, char ***out);

#endif
