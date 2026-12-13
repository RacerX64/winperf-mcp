/*
 * services.h - which Windows services run in which process (COLLECTOR_NOTES section 8).
 *
 *   services_win.c  reads the running services from the service control manager.
 *   services.c      pure: sorting the list and finding the services of one pid; tested.
 *
 * This is how a `svchost.exe` row can say which services it hosts. Reading the list opens
 * no process and needs no elevation; services the caller may not query are silently left
 * out by Windows (documented), so the list can be incomplete unelevated.
 */
#ifndef WP_CORE_SERVICES_H
#define WP_CORE_SERVICES_H

#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define SVC_NAME_MAX_CHARS 256u /* Windows' limit for a service name, in characters */

typedef struct svc_entry {
    uint32_t pid;
    const char *name;  /* UTF-8, cleaned (core/text.h), from the arena */
} svc_entry;

typedef struct svc_list {
    svc_entry *items;  /* sorted by pid, then name, after svc_list_sort */
    size_t count;
} svc_list;

/*
 * Read every running Win32 service that has a process (services_win.c). Memory comes from
 * `a`. On failure *win_error receives the Win32 error (for degraded[]) and the list is
 * empty; the caller carries on without service names.
 */
wp_status services_read(arena *a, svc_list *out, uint32_t *win_error);

/* Sort by pid, then by name (byte order), so svc_find can binary-search. */
void svc_list_sort(svc_list *l);

/* The entries for `pid`: returns how many, and their first index in *first. */
size_t svc_find(const svc_list *l, uint32_t pid, size_t *first);

#endif
