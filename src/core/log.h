/*
 * log.h - diagnostics to stderr and, optionally, a log file. Never to stdout.
 *
 * Each line looks like:
 *   2026-11-26T12:40:03.512Z INFO  request id=1 method=tools/list era=modern
 * Control characters in the formatted text are replaced with '?', so a hostile process
 * name or client string cannot forge extra log lines.
 */
#ifndef WP_CORE_LOG_H
#define WP_CORE_LOG_H

#include <stdint.h>
#include <stdio.h>

#include "core/status.h"

/* Lets the compiler check printf-style format strings against their arguments. */
#if defined(_MSC_VER)
#include <sal.h>
#define WP_FORMAT_STRING _Printf_format_string_
#define WP_PRINTF_ATTR(fmt_index, first_arg)
#else
#define WP_FORMAT_STRING
#define WP_PRINTF_ATTR(fmt_index, first_arg) __attribute__((format(printf, fmt_index, first_arg)))
#endif

typedef enum log_level {
    LOG_ERROR = 0,
    LOG_WARN = 1,
    LOG_INFO = 2,
    LOG_DEBUG = 3
} log_level;

#define LOG_ROTATE_BYTES (4u * 1024u * 1024u)
#define LOG_LINE_MAX 2048u

typedef struct wp_log {
    log_level level;   /* messages above this level are dropped */
    int to_stderr;     /* non-zero: also write to stderr */
    FILE *file;        /* NULL when no log file is configured */
    uint32_t pid;      /* this process, on every line: a client may start several copies
                        * of the server that share one log file (docs/CLIENTS.md) */
    /* A third place for each line, or NULL: the front-end's own capped log file
     * (core/logfile.h). C note: a function pointer, so this file, which has no Windows code,
     * can hand the finished line to code that does. `line` ends with '\n'; len counts it. */
    void (*sink)(void *ctx, const char *line, size_t len);
    void *sink_ctx;
} wp_log;

void log_init(wp_log *log, log_level level);

/* Start appending to a log file as well (rotated at LOG_ROTATE_BYTES). */
wp_status log_open_file(wp_log *log, const char *utf8_path);

void log_close(wp_log *log);

/* Parse "error" | "warn" | "info" | "debug". Returns 0 on success, -1 if unknown. */
int log_level_parse(const char *text, log_level *out);

void log_msg(wp_log *log, log_level level, WP_FORMAT_STRING const char *fmt, ...)
    WP_PRINTF_ATTR(3, 4);

#endif
