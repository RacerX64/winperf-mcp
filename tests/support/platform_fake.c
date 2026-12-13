/*
 * platform_fake.c - platform.h for unit tests: fixed PID, fixed clock, not elevated.
 * Output written to "stdout" is discarded; tests capture output through rpc_out instead.
 */
#include "core/platform.h"

#include <string.h>

void platform_init_stdio(void) {}
void platform_harden_dll_search(void) {}

wp_status platform_read_stdin(char *buf, size_t cap, size_t *got)
{
    (void)buf;
    (void)cap;
    *got = 0;
    return WP_OK;
}

wp_status platform_write_stdout(const char *data, size_t len)
{
    (void)data;
    (void)len;
    return WP_OK;
}

void platform_write_stderr(const char *data, size_t len)
{
    (void)fwrite(data, 1, len, stderr);
}

uint32_t platform_pid(void) { return 4242u; }

bool platform_is_elevated(void) { return false; }

void platform_utc_now_iso(char *buf, size_t cap)
{
    (void)snprintf(buf, cap, "2026-01-01T00:00:00.000Z");
}

uint64_t platform_process_cpu_us(void) { return 0; }
uint64_t platform_process_private_bytes(void) { return 0; }
uint64_t platform_steady_us(void) { return 0; }

FILE *platform_open_log(const char *utf8_path, uint64_t rotate_bytes)
{
    (void)utf8_path;
    (void)rotate_bytes;
    return NULL;
}
