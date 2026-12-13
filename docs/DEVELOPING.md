# winperf-mcp: working on the program

This page is for someone building or changing winperf-mcp. To install and use it, start at the
[README](../README.md). (Until Phase 14 this text was the repository's README.)

winperf-mcp is a local, read-only Windows performance diagnostics server for the Model Context
Protocol, written in C. It lets an AI client ask bounded questions such as "which process is
saturating one core", "what is keeping the GPU busy" or "what errors hit the event log in the
last half hour", and get compact structured answers. Where things stand, phase by phase:
`STATUS.md`. Paths below are from this folder (`docs\`); the build commands are run from the
repository's root.

- `../PRIVACY.md` — what it reads, what it never shows, and where answers go
- `ARCHITECTURE.md` — a guided tour: how it works and why
- `../DESIGN.md` — architecture and decisions
- `TOOLS.md` — tool inputs and outputs
- `ROADMAP.md` — phased build plan
- `../CONTRIBUTING.md` — how changes are made
- `BUILDING.md` — toolchain, build, tests, MCP Inspector, VS Code
- `PROTOCOL_NOTES.md` — exact MCP wire shapes this server implements
- `CLIENTS.md` — connecting Claude desktop, Antigravity and others; what each was measured to do

Quick start (in an "x64 Native Tools Command Prompt for VS"):

```
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

To use it from an AI client, build `release`, install a copy outside the build tree and
point the client at it (details per client in `CLIENTS.md`):

```
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix "$env:LOCALAPPDATA\winperf-mcp"
```

## Licence

MIT: see `../LICENSE`. Vendored yyjson is also MIT (`../third_party/yyjson/LICENSE`).
