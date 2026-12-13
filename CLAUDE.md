# Context for Claude

This repository is `winperf-mcp`: a read-only Windows performance diagnostics MCP
server written in C. It is built in phases, one conversation per phase.

At the start of a conversation, read in this order:

1. `docs/STATUS.md` — where things stand and what is next.
2. `DESIGN.md` — locked decisions and architecture.
3. `docs/ROADMAP.md` — the phase's scope and acceptance checklist.
4. `docs/TOOLS.md` — tool contracts.
5. `CONTRIBUTING.md` — branch, commit and PR rules.

Working rules:

- The owner is new to C. When a C concept appears for the first time (pointers and
  sizes, headers vs. sources, structs, the arena allocator, wide strings), explain it
  in two or three sentences next to the code. Prefer plain, readable C.
- Stay inside the current phase. Put out-of-scope ideas in GitHub Issues.
- Do not write MCP wire formats from memory. Use `docs/PROTOCOL_NOTES.md`; if it does
  not cover something, read the spec at modelcontextprotocol.io and update the notes.
- Do not change a decision in `DESIGN.md` without raising it first.
- The owner builds and runs on Windows 11 with MSVC. Code cannot be compiled or run
  from Claude's Linux sandbox, so give exact build/run commands and ask for the
  output; do not claim something works until the owner has run it.
- Git commits and pushes are made by the owner on Windows, under their identity.
- End each phase by updating `docs/STATUS.md` and `CHANGELOG.md`.
