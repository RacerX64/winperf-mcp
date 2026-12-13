/*
 * dump_driver.c - `--dump driver` (Phase 10, item 6a, measured before the contract): the driver
 * installed for every present network adapter (core/devdriver.h), against Get-NetAdapter's driver
 * fields and Device Manager's Driver tab. Per adapter: its description, the interface alias when
 * its NetCfgInstanceId matches one, the driver's provider, version (text and numbers), date, when
 * it was last and first installed, the INF's name, each property that was absent or refused, and
 * the time taken. Never printed: the device instance ID, a hardware address or a network name.
 *
 * No arguments.
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump.h"
#include "core/arena.h"
#include "core/devdriver.h"
#include "core/netif.h"
#include "core/platform.h"
#include "core/timefmt.h"

/* The GUID as NetCfgInstanceId writes it; the first three parts are stored little-endian. */
static void guid_text(const uint8_t g[16], char *buf, size_t cap)
{
    unsigned long d1 = (unsigned long)g[0] | (unsigned long)g[1] << 8 | (unsigned long)g[2] << 16 |
                       (unsigned long)g[3] << 24;
    (void)snprintf(buf, cap, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", d1,
                   (unsigned)(g[4] | g[5] << 8), (unsigned)(g[6] | g[7] << 8), g[8], g[9], g[10], g[11], g[12],
                   g[13], g[14], g[15]);
}

static bool same_text_ci(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = (char)(y - 'a' + 'A');
        if (x != y) return false;
        if (x == '\0') return true;
    }
}

static const netif_row *row_of(const netif_list *n, const dd_info *d)
{
    size_t i;
    char g[48];
    if (d->cfg_id[0] == '\0') return NULL;
    for (i = 0; i < n->count; i++) {
        guid_text(n->rows[i].guid, g, sizeof g);
        if (same_text_ci(g, d->cfg_id)) return &n->rows[i];
    }
    return NULL;
}

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[40];
    if (ft == 0u) return yyjson_mut_obj_add_null(doc, o, key);
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

static yyjson_mut_val *device_json(yyjson_mut_doc *doc, const netif_list *n, const dd_info *d)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *parts = yyjson_mut_arr(doc), *odd = yyjson_mut_arr(doc);
    const netif_row *r = row_of(n, d);
    uint32_t p[4];
    size_t k;
    if (o == NULL || parts == NULL || odd == NULL) return NULL;
    if (devdriver_version_parts(d->version, p)) {
        for (k = 0; k < 4u; k++) {
            if (!yyjson_mut_arr_add_uint(doc, parts, p[k])) return NULL;
        }
    }
    for (k = 0; k < DD_PROP_COUNT; k++) {
        yyjson_mut_val *e;
        if (d->outcome[k] == DD_READ) continue;
        e = yyjson_mut_obj(doc);
        if (e == NULL || !yyjson_mut_obj_add_str(doc, e, "property", devdriver_prop_names[k]) ||
            !yyjson_mut_obj_add_str(doc, e, "outcome", d->outcome[k] == DD_ABSENT ? "absent" : "failed") ||
            !yyjson_mut_obj_add_uint(doc, e, "error", d->error[k]) || !yyjson_mut_arr_append(odd, e)) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_strcpy(doc, o, "description", d->description) ||
        !(r != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "alias", r->alias) : yyjson_mut_obj_add_null(doc, o, "alias")) ||
        !(r != NULL ? yyjson_mut_obj_add_bool(doc, o, "connector", r->connector) : yyjson_mut_obj_add_null(doc, o, "connector")) ||
        !yyjson_mut_obj_add_bool(doc, o, "has_interface_id", d->cfg_id[0] != '\0') ||
        !yyjson_mut_obj_add_strcpy(doc, o, "driver_provider", d->provider) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "driver_version", d->version) ||
        !(yyjson_mut_arr_size(parts) == 4u ? yyjson_mut_obj_add_val(doc, o, "driver_version_parts", parts)
                                           : yyjson_mut_obj_add_null(doc, o, "driver_version_parts")) ||
        !add_time(doc, o, "driver_date_utc", d->driver_date) || !add_time(doc, o, "install_date_utc", d->install_date) ||
        !add_time(doc, o, "first_install_date_utc", d->first_install_date) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "driver_inf", d->inf) || !yyjson_mut_obj_add_val(doc, o, "not_read", odd) ||
        !yyjson_mut_obj_add_uint(doc, o, "read_us", d->read_us)) {
        return NULL;
    }
    return o;
}

wp_status dump_driver(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    netif_list n;
    dd_list l;
    uint64_t t0, t1;
    size_t i;
    wp_status st;
    if (arr == NULL) return WP_ERR_NOMEM;
    if ((st = netif_read(ctx->arena, &n)) != WP_OK) return st;
    t0 = platform_steady_us();
    if ((st = devdriver_read_net(ctx->arena, &l)) != WP_OK) return st;
    t1 = platform_steady_us();
    for (i = 0; i < l.count; i++) {
        yyjson_mut_val *o = device_json(doc, &n, &l.items[i]);
        if (o == NULL || !yyjson_mut_arr_append(arr, o)) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "device_count", l.count) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "total_us", t1 - t0) &&
                   (l.failed_call != NULL ? yyjson_mut_obj_add_str(doc, ctx->root, "failed_call", l.failed_call)
                                          : yyjson_mut_obj_add_null(doc, ctx->root, "failed_call")) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "error", l.error) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "devices", arr)
               ? WP_OK
               : WP_ERR_NOMEM;
}
