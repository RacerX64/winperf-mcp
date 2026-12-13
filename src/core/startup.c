/* startup.c - the pure part of startup.h. */
#include "core/startup.h"

#include <ctype.h>
#include <string.h>

const char *const startup_source_names[SRC_COUNT] = {
    "run_user", "runonce_user", "run_machine", "runonce_machine", "run_machine_32",
    "runonce_machine_32", "folder_user", "folder_common", "packaged", "task",
};

/* True if `s` (length n) ends with `ext`, ignoring case. */
static bool ends_with(const char *s, size_t n, const char *ext)
{
    size_t m = strlen(ext), i;
    if (n < m) {
        return false;
    }
    for (i = 0; i < m; i++) {
        if (tolower((unsigned char)s[n - m + i]) != ext[i]) {
            return false;
        }
    }
    return true;
}

void startup_split_command(const char *cmd, size_t *exe_start, size_t *exe_len, size_t *args_start)
{
    static const char *const exts[] = {".exe", ".com", ".bat", ".cmd", ".lnk"};
    size_t n = strlen(cmd), i = 0, end, k;

    while (i < n && cmd[i] == ' ') i++;
    *exe_start = i;
    if (i < n && cmd[i] == '"') {
        const char *close = strchr(cmd + i + 1, '"');
        *exe_start = i + 1;
        end = close != NULL ? (size_t)(close - cmd) : n;
        *exe_len = end - *exe_start;
        i = close != NULL ? end + 1 : n;
    } else {
        end = n + 1; /* "not found yet" */
        /* the first program extension followed by a space or the end: try every place the
         * program could end, from left to right */
        for (k = i + 1; k <= n && end > n; k++) {
            size_t e;
            if (k < n && cmd[k] != ' ') continue;
            for (e = 0; e < sizeof exts / sizeof exts[0]; e++) {
                if (ends_with(cmd + i, k - i, exts[e])) {
                    end = k;
                    break;
                }
            }
        }
        if (end > n) { /* no extension: up to the first space */
            const char *sp = strchr(cmd + i, ' ');
            end = sp != NULL ? (size_t)(sp - cmd) : n;
        }
        *exe_len = end - i;
        i = end;
    }
    while (i < n && cmd[i] == ' ') i++;
    *args_start = i;
}

startup_command_problem startup_check_command(const char *cmd)
{
    size_t es, el, as, i = 0;
    if (cmd == NULL) {
        return CMD_EMPTY;
    }
    while (cmd[i] == ' ') i++;
    if (cmd[i] == '\0') {
        return CMD_EMPTY;
    }
    if (cmd[i] == '"' && strchr(cmd + i + 1, '"') == NULL) {
        return CMD_UNCLOSED_QUOTE;
    }
    startup_split_command(cmd, &es, &el, &as);
    for (i = 0; i < el && cmd[es + i] == ' '; i++) {
        /* skip spaces inside the quotes: "  " names no program either */
    }
    return i == el ? CMD_NO_PROGRAM : CMD_OK;
}

bool startup_decode_approved(const uint8_t *v, size_t len, startup_state *state, int *first_byte, uint64_t *when)
{
    size_t i;
    if (v == NULL || len != 12u) {
        return false;
    }
    *first_byte = v[0];
    *state = (v[0] & 1u) != 0u ? ST_DISABLED : ST_ENABLED;
    *when = 0;
    for (i = 12; i > 4; i--) {
        *when = (*when << 8) | v[i - 1];
    }
    return true;
}

startup_state startup_packaged_state(int state, int show_notification)
{
    switch (state) {
    case 2: case 4: return show_notification == 1 ? ST_DISABLED : ST_ENABLED;
    case 0: case 1: case 3: return ST_DISABLED;
    default: return ST_UNKNOWN;
    }
}
