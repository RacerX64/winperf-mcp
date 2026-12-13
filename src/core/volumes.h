/*
 * volumes.h - fixed drives and their free space (volumes_win.c; COLLECTOR_NOTES section 9).
 *
 * Fixed drives only: a query to a disconnected network share, or to a removable drive
 * with no media, can block for seconds or raise an error dialog.
 */
#ifndef WP_CORE_VOLUMES_H
#define WP_CORE_VOLUMES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define VOL_MAX 26u                /* drive letters */
#define VOL_LABEL_MAX_CHARS 64u
#define VOL_FS_MAX_CHARS 16u

typedef struct volume_info {
    char root[4];                  /* "C:\" */
    bool info_ok;                  /* GetVolumeInformationW */
    uint32_t info_error;
    char *label;                   /* cleaned UTF-8; "" = no label; NULL unless info_ok */
    char *file_system;
    bool space_ok;                 /* GetDiskFreeSpaceExW */
    uint32_t space_error;
    uint64_t total_bytes;          /* for the calling user (quotas) */
    uint64_t free_bytes;           /* available to the calling user (quotas) */
} volume_info;

typedef struct volume_list {
    volume_info items[VOL_MAX];
    size_t count;
    uint32_t list_error;           /* GetLogicalDriveStringsW failed: its Win32 error */
} volume_list;

/* Read every fixed drive. Returns WP_ERR_NOMEM only; Windows' refusals are recorded. */
wp_status volumes_read(arena *a, volume_list *out);

#endif
