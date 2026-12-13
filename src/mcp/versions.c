#include "mcp/versions.h"

#include <string.h>

const char *const mcp_modern_versions[] = {MCP_MODERN_LATEST};
const size_t mcp_modern_version_count = sizeof mcp_modern_versions / sizeof mcp_modern_versions[0];

const char *const mcp_legacy_versions[] = {MCP_LEGACY_LATEST, "2025-06-18", "2025-03-26"};
const size_t mcp_legacy_version_count = sizeof mcp_legacy_versions / sizeof mcp_legacy_versions[0];

static bool in_list(const char *const *list, size_t count, const char *v, size_t len)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (strlen(list[i]) == len && memcmp(list[i], v, len) == 0) {
            return true;
        }
    }
    return false;
}

bool mcp_is_modern_version(const char *v, size_t len)
{
    return in_list(mcp_modern_versions, mcp_modern_version_count, v, len);
}

bool mcp_is_legacy_version(const char *v, size_t len)
{
    return in_list(mcp_legacy_versions, mcp_legacy_version_count, v, len);
}
