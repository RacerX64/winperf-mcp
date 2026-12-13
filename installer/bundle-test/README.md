# bundle-test

A test record, not release files. Nothing here is built by CI, shipped, or installed by the
installer. The decisions are in `docs\DISTRIBUTION_NOTES.md`, section H.

These are the three `manifest.json` files used on 2026-12-09 to find out what Claude desktop
does with an MCP Bundle (`.mcpb`, a zip holding a manifest and, usually, the server) of
winperf-mcp 0.12.1. The `.mcpb` files themselves are not in the repository.

| File | What the bundle held | What Claude desktop did |
|---|---|---|
| `manifest-a.json` | the manifest and `server\winperf-mcp.exe` | installed; the bundle's own copy ran |
| `manifest-b1.json` | the manifest only; the command names the copy in Program Files; no `entry_point` | refused at the preview: "Invalid manifest: server: Required" |
| `manifest-b2.json` | as b1, with `entry_point` naming a one-line text file | installed; the Program Files copy ran |

**`manifest-b2.json` must not be shipped or copied.** Its entry point is a placeholder that
nobody runs; it exists only to learn whether Claude desktop allows a command outside the
bundle. A bundle built that way describes itself falsely.

Known wrong in all three: the `tools` list names fifteen tools, and a server started with
`--stdio` alone offers fourteen (`network_latency` needs `--enable-ping`). Claude desktop's
install page shows the manifest's list.
