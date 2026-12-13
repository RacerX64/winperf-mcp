/*
 * versions.h - protocol revisions this server speaks. See docs/PROTOCOL_NOTES.md section 1.
 */
#ifndef WP_MCP_VERSIONS_H
#define WP_MCP_VERSIONS_H

#include <stdbool.h>
#include <stddef.h>

/* Modern = version travels in every request's _meta (2026-07-28 and later). */
#define MCP_MODERN_LATEST "2026-07-28"

/* Legacy = opened with an initialize handshake. Newest first. */
#define MCP_LEGACY_LATEST "2025-11-25"

/*
 * `extern const char *const X[]` declares an array that is defined (given its contents)
 * in exactly one .c file, versions.c. Headers only declare; definitions live in sources,
 * otherwise every file including the header would get its own copy.
 */
extern const char *const mcp_modern_versions[];
extern const size_t mcp_modern_version_count;
extern const char *const mcp_legacy_versions[];
extern const size_t mcp_legacy_version_count;

bool mcp_is_modern_version(const char *v, size_t len);
bool mcp_is_legacy_version(const char *v, size_t len);

#endif
