#include "core/log.h"

#include <stdarg.h> /* va_list: how a C function receives a variable number of arguments */
#include <string.h>

#include "core/platform.h"

static const char *level_name(log_level level)
{
    switch (level) {
    case LOG_ERROR: return "ERROR";
    case LOG_WARN: return "WARN ";
    case LOG_INFO: return "INFO ";
    case LOG_DEBUG: return "DEBUG";
    }
    return "?????";
}

void log_init(wp_log *log, log_level level)
{
    log->level = level;
    log->to_stderr = 1;
    log->file = NULL;
    log->sink = NULL;
    log->sink_ctx = NULL;
    log->pid = platform_pid();
}

wp_status log_open_file(wp_log *log, const char *utf8_path)
{
    FILE *f = platform_open_log(utf8_path, LOG_ROTATE_BYTES);
    if (f == NULL) {
        return WP_ERR_IO;
    }
    if (log->file != NULL) {
        (void)fclose(log->file);
    }
    log->file = f;
    return WP_OK;
}

void log_close(wp_log *log)
{
    if (log->file != NULL) {
        (void)fclose(log->file);
        log->file = NULL;
    }
}

int log_level_parse(const char *text, log_level *out)
{
    if (strcmp(text, "error") == 0) { *out = LOG_ERROR; return 0; }
    if (strcmp(text, "warn") == 0) { *out = LOG_WARN; return 0; }
    if (strcmp(text, "info") == 0) { *out = LOG_INFO; return 0; }
    if (strcmp(text, "debug") == 0) { *out = LOG_DEBUG; return 0; }
    return -1;
}

/* The definition must repeat the header's WP_FORMAT_STRING annotation, or /analyze
 * reports the two as inconsistent (warning C28251). */
void log_msg(wp_log *log, log_level level, WP_FORMAT_STRING const char *fmt, ...)
{
    char line[LOG_LINE_MAX];
    char when[PLATFORM_ISO_TIME_CAP];
    size_t prefix_len;
    size_t len;
    size_t i;
    int n;
    va_list args;

    if (log == NULL || level > log->level) {
        return;
    }

    platform_utc_now_iso(when, sizeof when);
    n = snprintf(line, sizeof line, "%s %u %s ", when, (unsigned)log->pid, level_name(level));
    if (n < 0) {
        return;
    }
    prefix_len = (size_t)n;

    /* vsnprintf never writes more than the size we give it; if the message is longer it
     * is cut off, and the return value tells us how long it would have been. */
    va_start(args, fmt);
    n = vsnprintf(line + prefix_len, sizeof line - prefix_len - 1u, fmt, args);
    va_end(args);
    if (n < 0) {
        return;
    }
    len = prefix_len + (size_t)n;
    if (len > sizeof line - 2u) {
        len = sizeof line - 2u; /* truncated */
    }

    for (i = prefix_len; i < len; i++) {
        unsigned char c = (unsigned char)line[i];
        if (c < 0x20u || c == 0x7Fu) {
            line[i] = '?';
        }
    }
    line[len] = '\n';
    line[len + 1] = '\0';

    if (log->to_stderr) {
        platform_write_stderr(line, len + 1u);
    }
    if (log->file != NULL) {
        (void)fwrite(line, 1, len + 1u, log->file);
        (void)fflush(log->file);
    }
    if (log->sink != NULL) {
        log->sink(log->sink_ctx, line, len + 1u);
    }
}
