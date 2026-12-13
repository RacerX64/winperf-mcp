/*
 * power_plan_win.c - power_plan_read (power_plan.h). Sources (Microsoft Learn, read
 * 2026-11-27): PowerGetActiveScheme ("must be released with LocalFree"),
 * PowerReadFriendlyName. Library PowrProf.lib.
 */
#include <string.h>
#include <windows.h>
#include <powrprof.h>

#include "core/power_plan.h"
#include "core/text.h"

wp_status power_plan_read(arena *a, char **name, uint32_t *win_error)
{
    GUID *scheme = NULL;
    /* The page does not say whether BufferSize counts bytes or characters; Buffer is a
     * PUCHAR, so we pass bytes, keep one wide character spare and terminate it
     * ourselves. Plan names are short; a longer one comes back as ERROR_MORE_DATA. */
    wchar_t wide[POWER_PLAN_MAX_CHARS * 2u + 1u];
    char raw[sizeof wide * 2u];
    DWORD size = (DWORD)(sizeof wide - sizeof wide[0]);
    DWORD rc;
    size_t cap = POWER_PLAN_MAX_CHARS * 4u + 1u;

    *name = NULL;
    *win_error = 0;
    rc = PowerGetActiveScheme(NULL, &scheme);
    if (rc != ERROR_SUCCESS) {
        *win_error = rc;
        return WP_OK;
    }
    memset(wide, 0, sizeof wide);
    /* Scheme given, subgroup and setting NULL: "the friendly name of the power scheme". */
    rc = PowerReadFriendlyName(NULL, scheme, NULL, NULL, (UCHAR *)wide, &size);
    LocalFree(scheme);
    if (rc != ERROR_SUCCESS) {
        *win_error = rc;
        return WP_OK;
    }
    wide[sizeof wide / sizeof wide[0] - 1u] = L'\0';
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, raw, (int)sizeof raw, NULL, NULL) <= 0) {
        raw[0] = '\0';
    }
    *name = arena_alloc(a, cap);
    if (*name == NULL) {
        return WP_ERR_NOMEM;
    }
    (void)text_clean(*name, cap, raw, strlen(raw), POWER_PLAN_MAX_CHARS, TEXT_KEEP_SPACES);
    return WP_OK;
}
