/*
 * self_usage.h - this process's own resource figures (Phase 9 item 3, Issue #31): what
 * `--dump gpuunload` reads around each load and unload of the GPU vendor library, to see
 * whether the memory goes back to Windows and whether anything is left behind.
 */
#ifndef WP_CORE_SELF_USAGE_H
#define WP_CORE_SELF_USAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SELF_MODULE_NAME_MAX 64u
#define SELF_MODULES_MAX 256u

typedef struct self_usage {
    uint64_t private_bytes;   /* PrivateUsage: the figure the memory alarm reads (D9) */
    uint64_t working_set;     /* WorkingSetSize */
    uint32_t handles;         /* GetProcessHandleCount */
    uint32_t threads;         /* threads of this process (Toolhelp) */
    uint32_t modules;         /* DLLs and the exe mapped in this process (Toolhelp) */
} self_usage;

/* False when Windows refused a figure (then it is 0). */
bool self_usage_read(self_usage *out);

/* The base names of the modules loaded now (UTF-8, cut at SELF_MODULE_NAME_MAX - 1), at most
 * `max`; returns how many were written. */
size_t self_modules(char (*names)[SELF_MODULE_NAME_MAX], size_t max);

/* Sleep about `ms` milliseconds (lets a library's own threads finish exiting). */
void self_sleep_ms(uint32_t ms);

#endif
