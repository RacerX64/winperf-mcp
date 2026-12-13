/* gpu_counters.c - the pure part of gpu_counters.h. */
#include "core/gpu_counters.h"

#include <string.h>

const char *const gpu_counter_paths[GC_COUNT] = {
    "\\GPU Engine(*)\\Utilization Percentage",
    "\\GPU Process Memory(*)\\Dedicated Usage",
    "\\GPU Process Memory(*)\\Shared Usage",
    "\\GPU Adapter Memory(*)\\Dedicated Usage",
    "\\GPU Adapter Memory(*)\\Shared Usage",
};

/*
 * The parsing helpers below all take `const char **p`: a pointer to the caller's
 * pointer into the string. C passes arguments by value, so to let a helper move the
 * caller's position forward, the caller passes the address of its pointer (&p), and the
 * helper writes the new position through it (*p = ...). Each helper moves the position only
 * when it succeeds.
 */

/* Expect the literal `s` at *p. */
static bool expect(const char **p, const char *s)
{
    size_t n = strlen(s);
    if (strncmp(*p, s, n) != 0) {
        return false;
    }
    *p += n;
    return true;
}

/* A decimal number that fits 32 bits. */
static bool decimal(const char **p, uint32_t *v)
{
    const char *q = *p;
    uint64_t x = 0;
    if (*q < '0' || *q > '9') {
        return false;
    }
    while (*q >= '0' && *q <= '9') {
        x = x * 10u + (uint64_t)(*q - '0');
        if (x > UINT32_MAX) {
            return false;
        }
        q++;
    }
    *v = (uint32_t)x;
    *p = q;
    return true;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* "0x" and 1 to 8 hex digits. */
static bool hex32(const char **p, uint32_t *v)
{
    const char *q = *p;
    uint32_t x = 0;
    int n = 0, d;
    if (!expect(&q, "0x")) {
        return false;
    }
    while ((d = hex_digit(*q)) >= 0) {
        if (++n > 8) {
            return false;
        }
        x = (x << 4) | (uint32_t)d;
        q++;
    }
    if (n == 0) {
        return false;
    }
    *v = x;
    *p = q;
    return true;
}

bool gpu_parse_instance(const char *name, gpu_instance *out)
{
    const char *p = name;
    bool has_pid;
    size_t n;

    memset(out, 0, sizeof *out);
    if (name == NULL) {
        return false;
    }
    has_pid = expect(&p, "pid_");
    if (has_pid && (!decimal(&p, &out->pid) || !expect(&p, "_"))) {
        goto fail;
    }
    if (!expect(&p, "luid_") || !hex32(&p, &out->luid_high) || !expect(&p, "_") ||
        !hex32(&p, &out->luid_low) || !expect(&p, "_phys_") || !decimal(&p, &out->phys)) {
        goto fail;
    }
    if (*p == '\0') {
        out->kind = has_pid ? GPU_INST_PROCESS : GPU_INST_ADAPTER;
        return true;
    }
    if (!has_pid || !expect(&p, "_eng_") || !decimal(&p, &out->eng) || !expect(&p, "_engtype_")) {
        goto fail;
    }
    out->kind = GPU_INST_ENGINE;
    n = strlen(p);
    if (n > GPU_ENGTYPE_MAX - 1u) {
        n = GPU_ENGTYPE_MAX - 1u;
        out->engtype_cut = true;
    }
    memcpy(out->engtype, p, n);
    out->engtype[n] = '\0';
    return true;

fail:
    /* C note: `goto` jumps to a label in the same function. Used only like this, to reach
     * one shared exit path, it keeps the checks above flat instead of nested. */
    memset(out, 0, sizeof *out);
    return false;
}
