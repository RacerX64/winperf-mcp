# Roadmap

One phase per Claude conversation, one branch and one pull request per phase.
A phase is done when every acceptance item is checked and `docs/STATUS.md` is updated.

Kickoff message for each new conversation:

> Connect the folder `D:\download\mcpperf`. Read `CLAUDE.md`, `docs/STATUS.md`,
> `DESIGN.md` and `docs/ROADMAP.md`, then start Phase N.

---

## Phase 0 — Design and repository (done in the first conversation)

- [x] Design locked (`DESIGN.md`, `docs/TOOLS.md`)
- [x] Governance documented (`CONTRIBUTING.md`)
- [x] Owner: `git init`, first commit, create the GitHub repository (commands in `docs/STATUS.md`)
- [x] Owner: choose a licence (MIT)

## Phase 1 — Toolchain, scaffold, protocol skeleton  → tag `v0.1.0`

Goal: an exe that any MCP client can connect to, exposing one stub tool.

- Install and verify: Visual Studio Build Tools (MSVC), CMake, Ninja, Git, GitHub CLI,
  Node.js (for MCP Inspector), VS Code with C/C++ and CMake Tools extensions.
- Read the MCP spec (2025-11-25 and 2026-07-28: lifecycle, stdio transport, tools)
  and write `docs/PROTOCOL_NOTES.md` with exact message shapes.
- CMake presets, compiler flags, vendored yyjson, arena allocator, logging to stderr/file.
- stdio framing, JSON-RPC dispatch, both protocol generations, `tools/list`, `tools/call`,
  stub tool `server_info`.
- GitHub Actions: build + tests on `windows-latest`.

Acceptance:
- [x] MCP Inspector lists and calls `server_info` over stdio.
- [x] VS Code agent mode calls `server_info` via `.vscode/mcp.json`. (Done via workspace-root `.mcp.json`; see STATUS.md.)
- [x] Old-style (`initialize`) and new-style (stateless) request sequences both pass scripted tests.
- [x] Malformed, oversized and partial frames produce JSON-RPC errors, never a crash (run under ASan).
- [x] A test asserts every stdout line is valid JSON-RPC.
- [x] CI green.

## Phase 2 — Core collectors as a CLI  → `v0.2.0`

Goal: trustworthy numbers before any MCP wiring.

- Process/thread sampler (two-sample deltas), system CPU/memory, PDH wrapper with
  English counter names, event log reader.
- `--dump <collector>` developer mode.
- `tests/oracle/` PowerShell scripts that capture the same metrics for comparison.
- `tests/spinner.c`: a tiny program that saturates exactly one thread.

Acceptance:
- [x] Spinner shows ~100 `cpu_pct_of_one_core` and ~(100 / logical cores) `cpu_pct_total`.
  (Owner's machine, 24 logical, and CI, 2 logical; `docs/ORACLE.md`.)
- [x] Process CPU, memory and handle counts within tolerance of the oracle (tolerances written down).
  (`compare_processes.ps1`, 2026-11-26; `docs/ORACLE.md`.)
- [x] Processes that start or exit mid-window are handled; PID reuse does not produce bogus deltas.
  (Synthetic tests pass. Also: threads with a shared identity — the Idle process —
  are left out instead of mismatched; found on the first real run.)
- [x] Output is the same elevated and unelevated, confirmed by running both.
  (`NtQuerySystemInformation` opens no process, so it has nothing to degrade; the
  `degraded[]` check moved to Phase 3, where `process_detail` opens processes.
  Changed 2026-11-26, owner's decision.)
- [x] Collector cost measured and recorded. (At 15.6 ms resolution; `docs/ORACLE.md`.)

## Phase 3 — First four tools  → `v0.3.0`

`system_snapshot`, `top_processes`, `process_detail`, `recent_events`. Design approved
2026-11-27; folded into DESIGN.md (D9–D12, §6, §7), TOOLS.md, ARCHITECTURE.md
("Server state"), PROTOCOL_NOTES.md §9–§10 and CLIENTS.md when the phase closed.
`system_snapshot` also reports hard page faults per second and free space per volume
(added 2026-11-27).

Acceptance:
- [x] Outputs match `docs/TOOLS.md`; JSON Schema declared for inputs and outputs
  (`docs/schemas/`, embedded at build time). (Every tool's real output is validated
  against its schema in `stdio_e2e` and `spinner_e2e`.)
- [x] Input clamping and error paths tested.
- [x] `process_detail` populates `degraded[]` when unelevated (moved from Phase 2): image
  path, start module or other fields that need `OpenProcess` and are refused.
  (Unelevated, service-hosting `svchost.exe` refuse even the limited right: checked in
  `stdio_e2e`.)
- [x] Untrusted-text handling tested for every tool (long names, control characters, every
  Cf range, a hostile event message, process name, service name and path).
- [x] PDH queries stay open between calls; a failing slot reopened several thousand times
  without exhausting memory (`test_tool_ctx`).
- [x] Hard faults checked against Resource Monitor; free space against `Get-Volume`.
  (Free space matches, COLLECTOR_NOTES §9. Hard faults: Resource Monitor's chart counts a
  different, smaller figure and clips at 100, so the check was `pages_input_per_s` × 4 KiB
  against the reading process's I/O rate: 193 vs 192 MB/s. ORACLE.md.)
- [x] `image_path` coverage, unelevated vs elevated, recorded in `docs/ORACLE.md`.
- [x] Verified end to end in Claude desktop and Antigravity (ChatGPT desktop untested until
  installed); configs, protocol generation, measured timeout and parallel-call behaviour
  in `docs/CLIENTS.md`. (Gemini CLI replaced by Antigravity 2026-11-27: Gemini CLI no
  longer accepts personal Google accounts.)
- [x] Real scenario: the AI finds the spinner from a vague prompt ("my fans are loud").
  (Both Claude desktop and Antigravity, 2026-11-27; CLIENTS.md.)

## Phase 4 — GPU, per-core, disk and network tools  → `v0.4.0`

`gpu_activity`, `cpu_core_activity`, `disk_net_activity`.

Acceptance:
- [x] GPU per-process figures within tolerance of Task Manager's GPU column under a known load
      (4K video: 29.1% vs 30.8%, both Video Decode; nvidia-smi at two WebGL loads; ORACLE.md).
- [x] NVML block present on the NVIDIA machine; `vendor: null` path tested by disabling it
      (`--gpu-vendor off` in Claude desktop).
- [x] Vendor code sits behind one interface (`gpu_vendor.h`) with NVML as the only implementation.
- [x] Disk latency and network throughput checked against the oracle under a file copy and a download
      (a heavy copy passes; the light-load latency gap is recorded unexplained in ORACLE.md).
- [x] Also delivered (Phase 4 design, approved 2026-11-27): GPU, disk and network fields in
      `system_snapshot`, `top_processes` and `process_detail`; cost budgets measured
      (`scripts/cost-run.mjs`; `disk_net_activity` later-call budget raised to 47 ms by the
      owner); verified in Claude desktop and Antigravity, and in one elevated e2e pass.

## Phase 5 — Slow-PC diagnosis  → `v0.5.0`

Added 2026-11-27. Read-only answers to "my PC is slow" and "it got slow after boot".
Design outline (approved 2026-11-27 with the Phase 3 design):

- `startup_items`: Run/RunOnce keys, Startup folders, enabled state from `StartupApproved`;
  scheduled tasks with logon/boot triggers if the Task Scheduler API is cheap enough.
- `services_overview`: auto-start non-Microsoft services, state, pid, joined to CPU/memory.
- `drive_health`: media type, bus, NVMe health log or SATA SMART (elevation may be needed).
- Prompt `diagnose_slow_pc` (MCP prompts, both eras; PROTOCOL_NOTES §10): the diagnostic
  playbook, with an optional `symptom` argument.
  - `prompts/get` returns one `user` message: start with `system_snapshot`; one core
    pegged → `top_processes sort_by=core_peg` → `process_detail`; low available memory or
    high hard faults → `top_processes sort_by=memory`; a volume under 10% free → say so;
    slow since boot → `startup_items`, `services_overview`; stalls or errors →
    `recent_events`, then `drive_health`; report with numbers, never suggest changes the
    tools cannot verify.
  - `symptom` is cleaned like all text, capped at 500 characters and quoted.
  - `capabilities.prompts: {}` in both `initialize` and `server/discover`; unknown name or
    bad argument → `-32602`. Prompts are user-picked, so the server `instructions` keep a
    two-line version of the playbook.
  - On 2026-11-27 no prompts menu was found in Claude desktop or Antigravity. On
    2026-11-28 Claude desktop was found to show it, under + > Plugins > winperf > "Add from
    winperf" (CLIENTS.md); VS Code 1.148 never asks for prompts.
- Startup items: Run/RunOnce keys (HKLM, HKCU, WOW6432Node), the two Startup folders,
  enabled state from `StartupApproved`; each item's command is untrusted text. No changes
  ever: the tool says where to disable an item. `drive_health` uses
  `IOCTL_STORAGE_QUERY_PROPERTY` (no WMI, D6); unelevated runs fill `degraded[]`.
- Added 2026-11-27 (Phase 4 design): attribute `WmiPrvSE.exe` load to the client that
  causes it, from the `Microsoft-Windows-WMI-Activity/Operational` log (client process id
  per operation), grouped by client pid and joined to process names; needs that channel on
  the `recent_events` allow-list (decide in Phase 5; event ids and fields read from
  Microsoft's documentation then).
- Added 2026-11-27 (Phase 4 design): playbook note: `Memory Compression` and `vmmem` /
  `vmmemWSL` at the top of the memory list are not ordinary hogs (the system's compressed
  store; the memory of Hyper-V / WSL 2 / Sandbox virtual machines, whose cause is inside
  the VM). In `diagnose_slow_pc` and the `top_processes` description.
- Decided 2026-11-28 (Phase 5 design, owner-approved; build\p5-design.md, folded into
  DESIGN.md D13 and section 7, TOOLS.md):
  - `cpu_core_activity` compact by default (`detail=summary`), `schema_version` 3;
    `throttled` from `% Performance Limit` (present on the owner's PC, probe 2026-11-28).
  - Commands: executable only by default, `include_arguments` opt-in.
  - `services_overview`: origin by the Windows directory plus the self-reported company.
  - `drive_health`: D13 (devices opened with access 0, `FILE_ANY_ACCESS` IOCTLs only),
    so no SATA SMART attributes.
  - WmiPrvSE attribution is a separate tool, `wmi_activity`, which never enables the Trace
    channel.
  - The instructions playbook and the prompt text, with the owner's four changes.

Acceptance:
- [x] `startup_items` matches Task Manager's Startup apps list (names, enabled state).
  19 / 19 Run and folder entries, 13 / 13 packaged (ORACLE.md).
- [x] `services_overview` matches `Get-Service` + `Get-CimInstance Win32_Service` (oracle only).
  314 / 314 through `--dump services`, unelevated and elevated (ORACLE.md).
- [x] `drive_health` on the owner's NVMe matches the vendor tool or `smartctl`; unelevated run fills `degraded[]`.
  Every field equal to smartctl 7.5; the USB disks fill `degraded[]` (ORACLE.md).
- [x] `diagnose_slow_pc` listed and fetched in both eras; shown as a prompt in at least one client.
  Both eras by the unit and e2e tests; shown and fetched by Claude desktop (+ > Plugins >
  winperf), and by MCP Inspector (CLIENTS.md). VS Code, Antigravity and Claude Code: Issue.
- [x] `wmi_activity` matches `Get-WinEvent` on the WMI-Activity/Operational log (counts per client pid and per host pid and provider).
  10 / 10 hosts and 3 / 3 clients equal (ORACLE.md).
- [x] `cpu_core_activity` default under 1 000 tokens on the owner's 24-thread PC at idle; `detail=full` unchanged.
  About 790 tokens measured; the worst case, with the notable cap lowered to 6, about 936
  (unit test `test_worst_case_size`; TOOLS.md section 4).
- [x] Real scenario: a deliberately filled volume or a heavy startup item found from "my PC is slow".
  A startup item burning one core, diagnosed by Claude desktop and Antigravity (FINDINGS.md).

## Phase 6 — Startup service  → `v0.6.0`

Service mode, named pipe, auto-proxy, ring buffer, `history` tool, install/uninstall commands.

Per-user reads (`startup_items`' `HKCU` keys and Startup folder, from Phase 5) run in the
user-session front-end, not in the service, which would see its own account's hive
(DESIGN.md section 7, recorded 2026-11-28).

Acceptance:
- [x] Survives reboot; delayed auto-start; clean stop. (Part 1; history side 2026-11-30: a Restart gives a new process and one `service_started` gap, first reading 2 min 30 s after boot; Fast Startup keeps the process and its ring.)
- [x] Pipe refuses a different user account; oversized messages rejected. (Part 1, COLLECTOR_NOTES 17.)
- [x] Proxy falls back to in-process collectors when the service is stopped. (Part 1.)
- [x] Sleep/resume and fast user switching do not corrupt deltas. (Proxy side: part 1, D16 with a second signed-in user. History: a sleep, a Fast Startup power-on and a restart each give one gap and no rate across it, 2026-11-30. The ring holds no per-session data, so a user switch changes nothing it reads; not measured separately.)
- [x] Ring buffer meets its CPU and memory budget over a one-hour run. (8 h 50 min, 2026-11-30: the sampler 0.0785 % of one core; the service 8.5-9.4 MiB of private bytes, +58 KiB an hour after warm-up, least squares; limits in DESIGN.md section 4.)
- [x] `history` answers "what was the top CPU user three minutes ago". (Claude desktop and Antigravity, a spinner started at a known time, 2026-11-29: both named it, at about 100 % of one core; docs/CLIENTS.md.)

Later option (owner, 2026-11-29; not in Phase 6): a non-delayed automatic start, so that
`history` covers the first two minutes after boot that the delayed start misses. The cost is
load during boot, to be measured before it is offered.

## Phase 7 — Process events by ETW in the service  → `v0.7.0`

Taken ahead of the gated trace tools (owner, 2026-11-30): snapshots every 10-30 s miss most
short-lived processes (FINDINGS 2b, about 1 in 6 at idle). Exact process starts and exits
from a real-time `Microsoft-Windows-Kernel-Process` session in the service, the one standing
exception to D7 (DESIGN.md D20), in `history` (`metric=processes`, schema 4, with `name` for
one process) and `server_info`; switched with `--process-events on|off`.

Acceptance (the owner's list, 2026-12-02):
- [x] The remaining commits are in: history schema 4 fields, the CI step recording event
      versions, uninstall stopping the session by name, the timer audit. (Also in: P4-2,
      delays across a sleep counted apart, the missing start named, C6, `name`.)
- [x] The PC tests pass: the 200-process burst, the session stopped mid-burst, `taskkill /f`
      with recovery on and off, a second `logman` session, sleep, and Fast Startup
      (COLLECTOR_NOTES 27).
- [x] Claude desktop and Antigravity re-checked on schema 4, after all the commits
      (CLIENTS.md).
- [x] The carry-overs closed or filed: the spinner limit (C6, COLLECTOR_NOTES 28); Issues
      #29-#33.
- [ ] The PR is merged; STATUS.md, CHANGELOG.md, ARCHITECTURE.md, CLIENTS.md and BUILDING.md
      are updated; `v0.7.0` is tagged.

## Phase 8 — Consolidation  → `v0.7.1`

Decided 2026-12-03 (owner): a consolidation release in place of the trace tools, which are
deferred (end of this file). Branch `phase-8-consolidation`. Decisions: STATUS.md decisions log
and `build\p8-batch1.md`.

- Issue #29: the sleep label after a clock change just before a sleep; the cross-check after a
  wake; older rows' UTC after a clock correction (C1); the unexplained missing start (a stop
  delivered before its start).
- `history` schema 5: runs of repeated short-lived processes (A1, `coalesce`); the period of
  `metric=processes` ends at `complete_through_utc` while it is given (B1); every UTC from the
  nearest system reading (C1). Worst case limit 6 100 tokens.

Acceptance:
- [x] Issue #29's four items in, with the unit tests named in the Issue.
- [x] Schema 5 in, with the tests the owner listed (runs of 2 and 3, a member over 10 s, a
      snapshot time, several parents, more than 3 exit codes, more than 8 runs, worst-case size);
      `exits_nonzero` added after the client re-check (engineering).
- [x] On the PC: a build loop with the new service (no miss and no reorder in 44 739 starts: 29.4
      neither confirmed nor ruled out, logged when it happens), sleep and Fast Startup rerun with
      no loss period, `logman query -ets` recorded (COLLECTOR_NOTES 29).
- [x] Claude desktop and Antigravity re-checked on schema 5 (CLIENTS.md).
- [x] STATUS.md, CHANGELOG.md, TOOLS.md and ARCHITECTURE.md updated (this PR); PR merged;
      `v0.7.1` tagged.

## Phase 9 — Command lines, file versions, link facts, the GPU vendor library  → `v0.9.0`

Set 2026-12-03 (owner); item 4 added the same day at the engineering team's request, to be
built second. One pull request per item, in the order 1, 4, 2, 3; `v0.9.0` is tagged after the
last. (There is no v0.8.0: Phase 8 shipped as v0.7.1; the minor version keeps the phase number.)

1. **Opt-in command lines** (Issue #4, option (b)): confirm on the PC first that the documented
   route works with `PROCESS_QUERY_LIMITED_INFORMATION` alone (D11); never `PROCESS_VM_READ`.
4. **File versions** (after item 1): the file version and product version (text and four numeric
   parts) and the product name, from the program's version resource, in `process_detail`,
   `services_overview` and `startup_items`; self-reported, like `company`; null with `degraded[]`
   when the path is unknown or unreadable. Field names and the measured size per row before
   building. Prompted by FINDINGS (the `cuepkg.exe` case: version 5.54.46 against an advisory for
   5.9.105).
2. **Network tier 1, link facts** (passive, no flag): the outline is Phase 11's tier 1 below.
3. **Unloading the GPU vendor library when idle** (Issue #31): changes D9; measure the reload
   cost and whether the memory returns before deciding.

Acceptance, item 1 (contract: owner's batch 1, `build\p9-batch1.md`):
- [x] The route confirmed on the PC with `PROCESS_QUERY_LIMITED_INFORMATION` alone, unelevated and
      elevated, against `Win32_Process` (`compare_cmdline.ps1`) and Task Manager; COLLECTOR_NOTES 7.
- [x] The NUL rule (never more than Task Manager), with unit tests for a NUL at the start, in
      the middle and at the end; an empty visible text null with a reason.
- [x] `include_command_line` on `process_detail` only, off by default, run in the front-end;
      the service refuses it; tests for every refusal, the cut, cleaning and the size.
- [x] On the PC: audiodg (the rule live), a refused service, a cut Code.exe, the same call
      without the input through the service.
- [x] Claude desktop and Antigravity re-checked (CLIENTS.md).
- [x] STATUS.md, CHANGELOG.md, TOOLS.md, ARCHITECTURE.md and CLIENTS.md updated (this PR); PR
      merged (#36).

Acceptance, item 4 (contract: owner's batch 4 and decision A, `build\p9-batch4.md`):
- [x] The reader: the fixed part and three more strings; no code of the file runs (marker DLL,
      `test_file_version_win`); a file with no version information.
- [x] The application manifest with only its two entries (`manifest_check`, `mt.exe`); Windows'
      files read 10.0; every oracle and the full test run unchanged; the service under its
      cut-down token; both clients re-checked (CLIENTS.md).
- [x] The five fields in the three tools (always in `process_detail`; `include_versions` in the
      lists); local fixed drives only, with tests for a UNC and a mapped-drive path; the reasons;
      `test_versions_tools`.
- [x] On the PC against .NET and Properties: a running process, a service, a startup entry, a file
      with no version information, the wrap case; sizes measured (COLLECTOR_NOTES 15).
- [x] Claude desktop and Antigravity on versions (CLIENTS.md); FINDINGS 2j; STATUS.md,
      CHANGELOG.md, TOOLS.md, ARCHITECTURE.md.
- [x] PR merged (#40).

Acceptance, item 2 (contract: owner's L1-L3, R1 and P1-P4, 2026-12-04; STATUS decisions log):
- [x] Microsoft Learn read first: the location gating since 24H2 and which queries it covers;
      `current_connection` never called (refused in code, banned by the lint); COLLECTOR_NOTES 30.
- [x] `--dump link`, each call printed before it is made; the realtime query (pre-release)
      present on build 26300.9974, with `rssi` and `channel_number` as the fallback; types
      declared by hand with size checks, the SDK header never committed.
- [x] On the PC: Wi-Fi off, on but disconnected, connected at 6 GHz; desktop-app location
      allowed and denied; no prompt; against netsh and Get-NetAdapter (`compare_link.ps1`, which
      never prints a hardware address).
- [x] `radio_state` (R1): `radio_off` against `disconnected`, the switches apart, refused =
      `degraded[]`; tests for refused and unknown.
- [x] In `disk_net_activity` (P1-P3): `medium`, `link_rx_bits_per_s`/`link_tx_bits_per_s` null
      unless connected, `utilization_pct` per direction (also `system_snapshot`), the `wifi`
      object; `schema_version` 6; `test_disknet_links`.
- [x] Through the service and in the front-end, connected, disconnected and radio off: the same
      values, no fallback needed (P4; `check_link_tool.ps1`).
- [x] Claude desktop and Antigravity re-checked (CLIENTS.md); STATUS.md, CHANGELOG.md, TOOLS.md,
      ARCHITECTURE.md, COLLECTOR_NOTES 30.
- [x] PR merged (#41).

Acceptance, item 3 (Issue #31; owner's G1-G4, 2026-12-04):
- [x] Measured before deciding (`--dump gpuunload`, unelevated and elevated): reload cost,
      whether the memory returns, leaks over 50 cycles; COLLECTOR_NOTES 31.
- [x] The memory does not return: Issue #31 closed with the table and the conclusion, the
      out-of-process option named and not pursued; D9 reworded (G2); thresholds unchanged.
- [x] `--dump gpuunload` kept, with how to re-run it after a driver update (BUILDING.md, the
      Issue).
- [x] The phase's real scenario (the iCUE case) in Claude desktop, wrong at first (a window
      cannot see a 0.23 s process), right after rule 7 (`top_processes`, `process_detail`, the
      playbook); FINDINGS 2k and CLIENTS.md. Antigravity not run (quota until 2026-12-10), to be
      run after the tag (owner, option a).
- [x] The next-process command-line Issue filed (#43); Issue #31 closed.
- [x] `WP_SERVER_VERSION` 0.9.0; STATUS.md, CHANGELOG.md, TOOLS.md, ARCHITECTURE.md.
- [x] PR merged (#44); `v0.9.0` tagged (ticked in Phase 10's first commit).

## Phase 10 — Client-found usability  → `v0.10.0`

Set 2026-12-04 (owner). Replaces the optional extensions, which move to an unscheduled later
phase (below); network test and measure stays after this phase (Phase 11). Every item was found
by a client on the owner's PC. One small pull request per item, in this order; each contract
change is brought to the owner before it is built, verified on the PC against an oracle and
re-checked in Claude desktop. `v0.10.0` is tagged after the last. Antigravity (out of quota
until 2026-12-10) is re-run when it returns, the owed iCUE re-ask included, and recorded without
holding a release.

1. **Which interface carries the default route** (Issue #42), and, from a live finding on
   2026-12-04 (a 2.5GbE adapter linked at 100 Mbps where it had been 2.5 Gbps a week earlier),
   whether an adapter's maximum supported speed can be reported beside the negotiated one from
   documented APIs with no new access right, or whether a sentence in the description is the
   honest limit.
2. **Finding a process's pid by name**, idle processes included (Issue #37).
3. **A smaller default for `history metric=processes`**, with measured sizes (Issue #38).
4. **Opt-in command line of the next process started with a given name** (Issue #43): in the
   front-end with the limited right, bounded by the window, never in the service; the cost of
   watching and the share of 0.23 s processes it catches measured.
5. **Exit-only rows carrying 14-character names** (Issue #39).
6. **Driver facts and event drill-down**, from a live investigation on 2026-12-04 (the 100 Mbps
   link; the theory that Windows Update replaced the manufacturer's driver), proposed with
   contracts and measured sizes before building:
   a. driver identity (provider, version as text and numbers, date) on network adapter rows in
      `disk_net_activity`, from documented read-only APIs, no new access right, no WMI; whether
      the same source could later serve other device classes;
   b. `recent_events`: the individual messages of one group (log, provider, event id), bounded
      and cleaned;
   c. `recent_events`: a longer lookback for a narrow query (specific providers or event ids),
      with the limit proposed and its cost measured.
   Oracles: Get-NetAdapter's driver fields, Device Manager's Driver tab, Get-WinEvent. The
   investigation recorded in FINDINGS.

Acceptance (refined item by item, as each contract is decided):
- [x] PR merged (#44) and `v0.9.0` tagged ticked above; Issue #43 named in STATUS.md.
- [x] Item 1: contract decided (batch 1: A1 revised (a), A2, A3, B1, the moving-route sentence);
      built; the lookup measured to send no packet (pktmon, COLLECTOR_NOTES 32); verified against
      `Get-NetRoute`, `Find-NetRoute` and the driver key in the front-end and through the service;
      Claude desktop re-checked twice (CLIENTS.md); FINDINGS 2l.
- [x] Item 1: PR merged (#45, 316c855).
- [x] Item 2: contract decided (batch 2: C1 (b), C2, the additions, (a) the 20 000-character
      budget); `find_processes` built; verified against `Get-Process` and `Win32_Process` through the
      service; Claude desktop re-checked on Phase 9's three questions: all answered, 2, 14 and 2 calls
      (CLIENTS.md).
- [x] Item 2: PR merged (#46, b9d0b64; its subject reads "#<PR number>" by a slip in the command given).
- [x] Item 3: live sizes measured at idle and during a build (about 12 100 characters before, 7 900
      after, TOOLS.md); contract decided (batch 3: H1 (a) fixed defaults 10 and 5, H2, H3); built;
      Claude desktop re-checked on Phase 8's Q1-Q3: 2, 3 and 1 calls, the extra one not caused by the
      defaults; owner: keep them (CLIENTS.md).
- [x] Item 3: PR merged (#47, a6985c1).
- [x] Item 4: the cost of watching and the share of 0.23 s processes caught measured (56 of 56
      caught; about 7.6 % of one core at 100 ms); every command-line read refused, since
      `cuepkg.exe` runs under a service account. Owner's (a): Issue #43 closed as not possible
      under the permission rules, no tool built; `--dump nextproc` kept; FINDINGS 2m,
      COLLECTOR_NOTES 33; one sentence in `process_detail`'s description.
- [x] Item 4: PR merged (#48, 3c9a5db).
- [x] Item 5: contract decided (owner's E1-E4, `build\p10-batch4.md`); built (8bd9d70); verified
      on a live exit-only row (a 26-character spinner across a service restart); Claude desktop
      re-checked (CLIENTS.md).
- [x] Item 5: PR merged (#49, d3e55e3).
- [x] Item 6: proposal with measured sizes (`build\p10-batch5.md`); contract decided (A1, A3,
      B1 with the size budget, C1-C3); built (6e02170); verified against Get-NetAdapter,
      Get-PnpDeviceProperty and Get-WinEvent (Device Manager not needed, owner); FINDINGS 2n.
- [x] Item 6: Claude desktop re-checked (CLIENTS.md: right conclusions; it did not use `driver`).
- [x] Item 6: PR merged (#50, 7113b7b).
- [x] Device instance IDs masked in event messages (owner, 2026-12-04): the survey of the owner's
      logs, the rule (any case but ROOT; `\Enum\`; standalone 12-hex runs in the device part),
      a pure function with a fuzz target, tests; TOOLS section 7, DESIGN section 7, CHANGELOG.
- [x] Device instance IDs: PR merged (#51, 4c674bc; CI's service job failed once on a
      `pipe-limits.ps1` race and passed on re-run; the expectation fixed in the wrap-up).
- Candidates, not scheduled: **repeat folding in `recent_events` `messages_of`** (B2; measured
  2026-12-04: 21 of the 30 Windows Update 19 messages listed were the same WindowsAppRuntime
  title); a routing line from driver questions to `disk_net_activity`'s `driver` (CLIENTS.md).
- [ ] Antigravity's checks (each item's re-check and the iCUE re-ask) run after 2026-12-10 and
      recorded in CLIENTS.md; not a release gate.
- [x] STATUS.md (Phase 10 summary, handoff, what not to build next), CHANGELOG.md, TOOLS.md,
      ARCHITECTURE.md, CLIENTS.md; the version 0.10.0; `v0.10.0` tagged from the wrap-up's merge
      (the commands at the end of STATUS.md's Phase 10 summary).

## Later (unscheduled) — Optional extensions

Moved out of Phase 10 on 2026-12-04 (owner). No number until scheduled.

- Streamable HTTP transport for HTTP-only clients.
- AMD and Intel GPU vendor blocks.
- Installer / signed release.

## Phase 11 — Network test and measure  → `v0.11.0`

Added 2026-11-28 at the engineering team's request; numbered Phase 9 on 2026-11-28
(owner's decision, Phase 5 design), renumbered Phase 10 on 2026-12-03, and Phase 11 the same
day when the trace tools were deferred and tier 1 moved forward to Phase 9 (owner); it stays
after Phase 10 when the optional extensions were unscheduled (owner, 2026-12-04). This phase
keeps tiers 2 and 3; tier 1 below is built in Phase 9. **Design outline only: nothing here is built
until the phase starts and the decisions below are made.**

The aim: from "the internet is slow", let the model tell a weak Wi-Fi link from a local
network problem from an upstream (ISP) problem, and measure throughput only when the
user explicitly allows it. `disk_net_activity` already covers traffic per interface and
connections per process.

### Tier 1: link facts (passive; no flag)

These are reads only, like every tool so far. The fields are proposed from Microsoft
Learn (read 2026-11-28) and will be confirmed with a `--dump` measurement first, as
Phase 4 did. **Built in Phase 9 item 2 (2026-12-04), differently from this outline:**
`current_connection` is never called (location-gated, and it carries the network name and
the access point address); the realtime quality, `rssi`, `channel_number` and `radio_state`
queries are used instead. TOOLS.md section 6 and COLLECTOR_NOTES 30 are what was built.

- **Every interface: wired or wireless, and the negotiated link speed.** Already in
  `MIB_IF_ROW2` (`GetIfTable2`, read by `disk_net_activity`): `Type` 6 = Ethernet, 71 =
  IEEE 802.11 (both seen on the owner's PC), and `ReceiveLinkSpeed` /
  `TransmitLinkSpeed` in bits/s. No new API is needed.
- **Wi-Fi:** `WlanOpenHandle`, `WlanEnumInterfaces`, then `WlanQueryInterface`
  (`wlanapi.h`, `Wlanapi.lib`; memory freed with `WlanFreeMemory`):
  - `wlan_intf_opcode_current_connection` gives `WLAN_CONNECTION_ATTRIBUTES`. Its
    `wlanAssociationAttributes` holds:
    - `wlanSignalQuality`: 0–100, where 0 = −100 dBm, 100 = −50 dBm, linear between;
    - `dot11PhyType`: the Wi-Fi generation;
    - `ulRxRate` / `ulTxRate`: Microsoft's page gives no unit, so the measurement
      decides it.
  - `wlan_intf_opcode_rssi`: a LONG in dBm.
  - `wlan_intf_opcode_channel_number`: a ULONG. The band (2.4 / 5 / 6 GHz) follows from
    the channel and the PHY type. `WLAN_BSS_ENTRY.ulChCenterFrequency` (kHz) would give
    it directly, but it comes from `WlanGetNetworkBssList`, a list of nearby networks,
    which Microsoft advises against reading unless strictly necessary. Not used.
- **Location permission (Windows 11 24H2 and later).** Microsoft's "Changes to API
  behavior for Wi-Fi access and location" lists `WlanQueryInterface` with
  `wlan_intf_opcode_current_connection`, `WlanGetNetworkBssList`,
  `WlanGetAvailableNetworkList` and `WlanScan` as returning `ERROR_ACCESS_DENIED` when
  the user has not allowed desktop apps to use location.
  - The server never asks for location and never tells the user to turn it on. A
    refused read is a `degraded[]` entry that names the setting.
  - Whether `rssi` and `channel_number` are also refused is not stated. The measurement
    checks it with location on and off.
- **Privacy.** SSID and BSSID are never reported: a BSSID can be looked up to a physical
  place, which is why Windows gates it behind location. They are in the same class as
  remote addresses (DESIGN.md section 7).
- No elevation requirement is documented for any of these reads. The measurement checks
  it.

### Tier 2: latency and loss (a small active test; flag required)

- A separate tool, absent from `tools/list` unless the server was started with an
  explicit flag (name to be decided, like `--enable-trace`).
- It pings two targets:
  - the **default gateway**, from `GetIpForwardTable2`: routes with prefix length 0, the
    lowest metric on the active interface (`netioapi.h`, `Iphlpapi.lib`);
  - **one public address**.
- Pings are sent with `IcmpSendEcho2` / `Icmp6SendEcho2` (`icmpapi.h`, after
  `iphlpapi.h`). These are synchronous with a per-request timeout in ms; the reply
  carries `Status` and `RoundTripTime`. No privilege requirement is documented, so the
  measurement checks it unelevated.
- Results per target: min, median and max round-trip time, and loss %. A lossy or slow
  gateway points to the local network or Wi-Fi; a clean gateway with a bad public target
  points upstream.
- **Bounded:** a fixed maximum count per target and a fixed maximum duration for the
  whole call. The exact numbers are set at design time; the call fits within D10's
  one-request-at-a-time model.
- The public target is an **IP address literal**, never a name: no DNS lookup.
  - Which address is a decision, made by checking each candidate operator's terms of
    use; a user-configured address is an option.
  - No address is reported: not the gateway, not the public target, not the source (owner,
    Phase 11; this replaces "follows the same opt-in as `include_addresses`").
- **Built in Phase 11 as `network_latency`** (DESIGN D21; TOOLS.md): the flag is
  `--enable-ping`, the public address is the owner's `--ping-public` with no default, each
  request is sent from one interface's own address, and the front-end sends, never the service.

### Tier 3: throughput (a heavy active test; flag required)

A separate tool, absent unless the server was started with an explicit flag (it may be
the same flag as tier 2 or a second one; to be decided). It measures download and upload
speed. **Decisions needed before any code:**
- **The test endpoint:** check each candidate's terms of use for automated use. Consider
  a user-configured URL, possibly with no default at all.
- **Hard caps** on bytes transferred and on seconds, enforced by the server and not by
  the caller.
- **A metered-connection warning** in the tool description. The tool should also check
  whether Windows marks the connection as metered and refuse, or require an extra
  argument, if so.
- **A statement in the description that the endpoint sees the machine's public IP
  address.**
- How upload works without sending anything from the user's files: generated bytes only.

### Rules recorded with this phase

- Tiers 2 and 3 are **active tests**. They are separate tools, absent unless the server
  is started with an explicit flag, like trace capture.
- **D7 (read-only by default) gets a defined exception**, written into DESIGN.md and
  agreed **before any code** for tiers 2 and 3. It covers which traffic may be sent, to
  whom, the caps, and the flag.
- **No hostname resolution and no outbound traffic anywhere else in the server.** That
  rule (DESIGN.md section 7) stays as it is; only the flagged tools may send packets.
- Tier 1 stays inside the read-only rules and can be built without the exception.

Acceptance (outline; refined when the phase starts). **Phase 11 built tier 2 only** (owner,
2026-12-04; `v0.11.0`); the tier 3 items stay open for a later phase.
- [x] `--dump` measurement of tier 1 on a wired and a Wi-Fi machine, with location on and
      off; fields fixed from it; COLLECTOR_NOTES section written. (Phase 9, COLLECTOR_NOTES 30.)
- [x] D7 exception recorded in DESIGN.md before code: **D21** for tier 2 (approved before any
      tool code; `build\p11-batch2.md`). [ ] The tier 3 decisions: not in this phase.
- [x] Tier 2 absent from `tools/list` without its flag, tested (unit, `stdio_e2e`; there was no
      trace flag to copy). [ ] Tier 3: not built.
- [x] Caps enforced and tested with fakes (`test_network_latency`); tier 2 checked against
      `ping -S`: within 1 ms on every minimum and median. [ ] Tier 3 against a browser test: not built.
- [x] No echo request from any other tool, pktmon (ICMP only) during a full tool run against a
      baseline; no DNS, HTTP or socket function importable or called (`imports_check`, lint).
      DNS packets could not be attributed by capture (other programs query constantly):
      COLLECTOR_NOTES 35.

## Phase 12 — Fixes from client testing  (done 2026-12-05)  → `v0.12.0`

Separated from distribution on 2026-12-05 (owner). Small contract changes found by the
owner's test questions in Claude desktop; the evidence for each is under "Candidates from
client testing" below. One small pull request per item, each contract brought to the owner
first, each checked against an oracle and re-asked cold (a new chat) in Claude desktop.

1. **More than 30 messages of one group, and folding repeats** (candidate 5). Hit in every
   "what changed" answer; in the fourth round four groups in one answer were cut at 30
   (387 servicing, 276 Store, 130 service installs, 91 installer events).
2. **Uptime and the kind of boot** (candidate 1).
3. **Account names inside event messages** (candidate 2, privacy): survey first.
4. **Marks shown as "?" in event text** (candidate 3, cosmetic).
5. **A month-long look at errors without knowing the event id** (candidate 4): measure and
   decide only. With the skill, Claude desktop reached the missed errors using `event_ids`
   as the tool is; whether a client without the skill needs the severity-based lookback is
   the question. Build only if the owner approves after the measurement.

Not in this phase: the performance skill (written outside the build conversations and tested
in the clients), distribution (Phase 13), stored history and the daily report (need a design).

**Acceptance, with evidence** (STATUS.md "Phase 12 summary"; `docs/PHASE12_SUMMARY.md`):
- [x] Item 1 (PR #59, `schema_version` 7): pages of up to 50 folded rows and an opaque cursor;
  every page of the four groups matched `Get-WinEvent` (M2); worst answer 11 189 characters;
  Claude desktop followed `next_cursor` and stated every cut.
- [x] Item 2 (PR #60): `running_s`, `last_power_on`, `last_start_from_off`; 23 power-ons checked
  by hand; Claude desktop told a sleep resume from a full start.
- [x] Item 3 (PR #61): account names and addresses masked (A1-A4, B1-B3); the oracle over every
  event of 30 days changed no version; Claude desktop showed `<PC>\*`, `*.*.*.*` and no profile
  name. Accepted limits A5 (to revisit in Phase 13), B4 and "from"/"to" in DESIGN section 7.
- [x] Item 4 (PR #62): the direction marks around dates removed at word edges (4 747 dropped, 0
  kept); Claude desktop quoted clean dates.
- [x] Item 5: measured (M12): 419 events and 29 groups in 30 days at error severity, about 50 ms
  more than 24 hours, no new worst case; the 2026-11-29 Ethernet errors rank 20th of 29 groups.
  Not built; the decision moves to Phase 13 (below).
- [x] CI green before every merge; MSVC 89 / 89 / 88 at the end.

**Carried to Phase 13:** masking this PC's name (A5: it contains the owner's online handle); the
30-day lookback at error or critical severity, and how a client finds a rare device error that
sorts below noisy ones (item 5's numbers).

## Phase 12a — Privacy and small fixes before distribution  (done 2026-12-07)  → `v0.12.1`

Added 2026-12-06 (owner). The items Phase 12 left for a decision, decided: yes to all three
privacy items. Code only; no packaging. One small pull request per item, each contract
brought to the owner first.

1. **Merged: PR #65** (`phase-12a-pc-name`; `build\p12a-batch1.md`, `-batch2.md`): rule A5 in the five
   name positions of event text, the only place a tool reports it (M1); A1's path guard.
   **The PC's name masked** wherever a tool reports it (Phase 12 limit A5: the owner's
   computer name contains the owner's handle, and a client quoted it). Survey first: every
   place the name can appear (event text, paths, the `<PC>\*` form, any field), then the rule.
2. **Merged: PR #67** (`phase-12a-profile-paths`; `build\p12a-batch3.md`, `-batch4.md`): rule P1, the
   event-text masks on every path and command line a tool shows, and the `entry` input.
   **Profile paths in the other tools.** Event text masks `\Users\<name>\` since v0.12.0;
   process image paths, command lines, startup entries and service paths still show it.
   Survey which fields carry it and propose one rule for all, with what a masked path still
   lets a client do (the program is still identifiable).
3. **Merged: PR #68** (`phase-12a-privacy-md`; the engineering team's edits of 2026-12-06): `PRIVACY.md`
   at the repository's root, each "never" backed by a test, a lint rule or the code (listed in
   the pull request). **A privacy statement** (`PRIVACY.md`): what the tools read, what they never report, each
   mask and its known limits, that the server sends nothing except the gated ping, and that
   answers go only to the user's own AI client. Taken from DESIGN section 7, written for a
   stranger.
4. **Merged: PR #69** (`phase-12a-rare-device-error`; `build\p12a-batch5.md` C6 and C7, the owner's and
   the engineering team's conditions, 2026-12-06): 30 days at error or critical without ids; rule 8
   in the description and the prompt; the ordering unchanged. Without the skill, Claude desktop
   found both device groups (CLIENTS.md).
   **Finding a rare device error in a month of events** (Phase 12 item 5): the adapter's
   errors ranked 20th of 29 error groups. Propose, or recommend leaving it to the skill; the
   ordering other answers rely on does not change.
5. **Merged: PR #70** (`phase-12a-logs-and-install`; `build\p12a-batch7.md` L1-L7, approved 2026-12-06):
   the allowed user's SID in `service.log` keeps its RID only; logged inputs and the client's name
   get the event-text masks; the installer's output says who may connect in words, with accounts
   `*\*` and SIDs masked, and notes when the command ran as an administrator other than the
   signed-in user. Survey M15: the only personal item in any log was that SID (39 lines).
   **The service's log and the installer's output** (added 2026-12-06 by the engineering team,
   from item 3; its own pull request). `service.log` records the allowed user's full SID, and
   `--install-service` prints the PC's name, the account name and the full SID (batch 4, D2): a
   tester attaching either would publish them. Survey first what the logs can hold, including
   the option values recorded for each call (a process or task name passed as an input); then
   propose what is masked (the SID with its RID kept) and what is not logged. PRIVACY.md's
   "What it keeps" and "Before you share output" then follow the fixed behaviour.

**Acceptance, with evidence** (STATUS.md "Phase 12a summary"; `docs/PHASE12A_SUMMARY.md`):
- [x] Item 1 (PR #65): A5 in five name positions; 179 masked, 0 left; 0 false positives for seven
  pretend names; Claude desktop showed no form of the name.
- [x] Name cleanup (PR #66): the owner's names out of the files; `privacy-scan.ps1` local, counts only.
- [x] Item 2 (PR #67): P1 on every path and command line; 153 folders and 1 SID; nothing merged or
  longer; Claude desktop read `C:\Users\*\...` as the user's own folder.
- [x] Item 3 (PR #68): PRIVACY.md with the engineering team's edits; each "never" backed.
- [x] Item 4 (PR #69): 30 days at error or critical; rule 8; both device groups found without the skill.
- [x] Item 5 (PR #70): the service log, logged inputs and the installer's output; 0 names (M16).
- [x] `schema_version` 7 throughout; skill lines reported, not edited; CI green before every merge.

**Owner's decisions for distribution, recorded 2026-12-06** (they shape Phases 13 and 14):
the repository goes public; an installer that offers the choice of front-end only or with
the service; a one-click bundle as well if it can share the installed program; signing
through Microsoft's service if sign-up is practical; NVIDIA detail as today and the basic
facts for other GPUs; Claude desktop, Antigravity and ChatGPT at launch; documentation as
its own phase. Signing under the owner's real name is accepted (a signed program shows
its verified publisher). Testers report through GitHub Issues with a template, plus a
diagnostics file the tester can read before attaching it; the server still sends nothing
(the idea of an API in the owner's cloud was dropped, 2026-12-06). Grok is left out of launch.

**Going public: the history (a decision for the going-public phase; recorded 2026-12-06, owner).**
A scan in Phase 12a found the owner's account name, computer name and personal name in tracked
files (two tests, four docs) and in **126 of 143 commits** since Phase 3. The current files were
cleaned (branch `phase-12a-name-cleanup`), but the history keeps them: a public clone gets every
past commit, and old pull request pages show the old diffs. **Recommendation: a fresh public
repository from the cleaned tree; this one stays private as the archive.** Rewriting this one's
history (`git filter-repo` with text replacement) needs a force-push of every branch and tag and
still leaves GitHub's views of the old pull requests. With it:
- **Every commit here carries a personal e-mail address as author** (and committer). Before the
  first public commit, git is set to a GitHub noreply address (`<id>+<handle>@users.noreply.
  github.com`) for that repository.
- **`build\` is not tracked and stays out**: it holds the surveys, oracles and batches of every
  phase, made on the owner's PC.
- **`scripts\privacy-scan.ps1` is run on the cleaned tree before publishing**, and must report
  nothing found (CONTRIBUTING.md, "Before each push, and before going public").

## Phase 13 — Distribution: design, then build  (done 2026-12-11)  → `v0.13.0`

**Done.** Pull requests #73 to #89; summary in `docs/PHASE13_SUMMARY.md`; what each step below
became:

- **Step 1, research:** `docs\DISTRIBUTION_NOTES.md`, second part (#74), with the bundle test
  added later (#86, section H).
- **Step 2, the decisions:** (1) the repository stays private through 0.13.0; going public is
  Phase 14. (2) The installer offers both: for the AI assistant only, or with the service; run
  again it changes one into the other. (3) One route, an Inno Setup installer around the
  program's own commands (DESIGN D25), signed with Microsoft's Artifact Signing by CI (#87). The
  `.mcpb` bundle is a candidate, below. (4) Hardware reach, decided by the owner on 2026-12-06:
  NVIDIA support as provided today, and the basic figures for all other GPUs.
  (5) `--diagnostics` (D23); issue templates come with the public repository. (6) Process events
  are off unless asked for, and the installer asks (#75). (7) The signed-in person is the allowed
  user (#75).
- **Step 3, the build:** the set-up commands (#75 to #84), the installer (#85), CI's `installer`,
  `installer_release` and `release_signed` jobs, and the clean-machine test: three runs on a
  second laptop that never had the build tools (unsigned: blocked by Smart App Control; signed
  rc1: the full plan; signed rc2: what had changed). Documentation for strangers and SECURITY.md
  were not written: they belong to the public release.

The outline as it stood before the phase follows, unchanged.


Added 2026-12-04 at the owner's request, by the engineering team; renumbered Phase 13 on
2026-12-05 when the client-testing fixes became Phase 12 (owner). First research:
`docs\DISTRIBUTION_NOTES.md`. **Design outline only:
nothing here is decided or built.** The aim: people other than the owner can install the
server, connect it to their AI assistant, test it and report back.

### Step 1: research before design (no code)

Local AI agents are new, so the design starts from what others do. Record the findings in a
`docs\DISTRIBUTION_NOTES.md`, each with its source and the date read.

- **How local MCP servers are packaged and installed today:** the MCP Bundle format
  (`.mcpb`, a zip with a manifest that a desktop client installs in one step; it has a
  binary-server form), the official MCP Registry (metadata that points at a package),
  package-manager routes (npx, uvx, Docker; winget for a native Windows program), Claude
  plugins, and a plain GitHub release with instructions.
- **How each client we support connects a local server:** Claude desktop, VS Code,
  Antigravity, and ChatGPT's desktop app (to be checked: what it supports for local servers).
  One tested configuration per client.
- **How comparable projects handle a privileged component:** a bundle installs a per-user
  program; our startup service needs an elevated install. Find how others ship a Windows
  service beside a local MCP server, and whether any does.
- **Code signing:** what an unsigned exe and service meet on a stranger's PC (SmartScreen,
  antivirus), the signing options and their cost, and what `.mcpb` signing covers.

### Step 2: decisions for the owner (in this order)

1. **Who gets access:** invited testers on the private repository, or a public repository.
   Before going public: a read-through of the whole history and of FINDINGS.md, STATUS.md and
   `build\` for anything from the owner's PC that should not be published. Decided for going
   public (Phase 12a, above): a fresh public repository from the cleaned tree, a noreply author
   address, `build\` out, and `scripts\privacy-scan.ps1` clean first.
2. **What a tester installs:** the front-end alone (no elevation, fewer facts) as the default,
   with the service as an optional second step, or both together.
3. **The install route(s)**, from step 1, and whether releases are signed.
4. **Hardware reach:** testers will not all have NVIDIA cards. Whether AMD and Intel GPU
   support (unscheduled optional extensions, above) is needed before testing or after.
5. **How testers report:** issue templates, and a diagnostics export that carries no
   personal data (the privacy rules of DESIGN.md section 7 apply to it).
6. **Process events at install** (recorded 2026-12-06, the engineering team, from Phase 12a
   item 3): today a new install turns them on unless told otherwise (D20 says to reconsider this
   before distribution). The installer asks, with a plain explanation of what is recorded (the
   file names of programs that start and stop, kept in memory), and what is lost without it.
   PRIVACY.md says the installer will ask.
7. **The allowed user when elevation used another account** (recorded 2026-12-06, the owner, from
   Phase 12a item 5). `--install-service` without `--allow-user` allows the account the elevated
   command runs as (its token's user). When a standard user's prompt is answered with an
   administrator's name and password, that is the administrator, so the signed-in user's AI app
   cannot use the service (every call then runs in the front-end, with fewer facts). Since 0.12.1
   the output says so when it can tell (the window session's user differs), with `--allow-user`
   as the way round. The installer should ask which account uses the AI app, or default to the
   signed-in user.

### Step 3: build (outline; refined after step 2)

- A release build produced by CI, with checksums; the chosen package(s).
- Documentation for strangers: what it is, what it reads and never reads, install, verify
  (`server_info`), complete removal, how to report a problem. SECURITY.md.
- A clean-machine test: install, connect, verify and uninstall on a PC that has never had the
  build tools, leaving nothing behind (service, ETW session, registry, files).
- Standing rules unchanged: every system-changing step is the user's, with what it does and
  its undo; no command weakens antivirus; the service account stays cut down.

### Recorded for after signing (the design reviewer, 2026-12-08; `build\p13-batch2b.md`)

Once releases are signed, an upgrade does not elevate the newly unpacked file. The existing
copy in `C:\Program Files\winperf-mcp\`, which a standard user cannot change, is elevated
instead; it checks the new file's signature and that its signer is its own signer, and only
then copies it in. Until then an upgrade is as exposed as a first install: a file from a
folder the user can write to is what an administrator approves.

### Recorded from the installer's CI run (the design reviewer, 2026-12-09; CI run 48382189902)

**A defect to fix before any route where another program judges the install by its exit code**
(winget, a managed deployment): a silent install that ends "NOT FINISHED" can exit with code 0.
Seen in CI for the administrator prompt answered No and for the service step failing, both
injected; a failure before the unpack exited 7. Until then the first line of the `/RESULT` file
is the answer (BUILDING.md). What is known of Inno Setup 6.7.4's limits: Setup chooses its own
exit code; text returned from `PrepareToInstall` stops Setup with a non-zero code, but the
service step runs after the unpack, where the script has no supported way to set the code.
Not tried: ending the process from the script with a Windows call (it would skip Setup's own
clean-up), or moving the result into a small wrapper program.

**Corrected 2026-12-12 (Phase 14): "no supported way to set the code" was wrong.** Inno Setup
has an event function for exactly this, `GetCustomSetupExitCode` (its help, "Event Functions";
in Inno Setup since 4.2): it is called when Setup ran to completion and would have ended with
0, and the script returns the code. Phase 14 uses it: in a silent run, 0 only for a first
line on the list of finished results and 20 for every other (BUILDING.md has every first
line with its code). The text above is left as it was written. **Still to decide, with any
route where a program runs the installer with windows:** the code in a run with windows. It
stays 0 there, because a non-zero code from an installer a person clicked through may make
Windows show its own "might not have installed correctly" prompt; nobody has checked that, so
it is decided with a laptop check for that prompt, not before.

**Before any route where a program runs the uninstaller** (the design reviewer, 2026-12-12;
not built): a supported exit code for the uninstaller, if Inno Setup has one.
`GetCustomSetupExitCode` is listed for Setup only. Today the uninstaller ends with 0 whether
the removal was clean or something was left (BUILDING.md lists each first line with its code).
Seen in Phase 14 (CI run 49115307885): 1 for `NOT FINISHED`, where it stops before removing
anything of its own, and 0 for `NOT ALL REMOVED`, so the sentence above still holds.

**Also before any route where a program runs the uninstaller** (the design reviewer,
2026-12-13, Phase 14; not built): **a silent run keeps no reason for a failed administrator
step.** The step prints its lines to its own console; the uninstaller starts it elevated and
cannot read them; in a silent run the console closes with the step; and without `/LOG=` the
uninstaller writes no log. The result says so, and for a service that is still there names the
command that shows the lines. Options to weigh then: the step writes its lines where the
uninstaller can read them, or the uninstaller logs by default.

**Also before any route where a program runs the installer** (the design reviewer, 2026-12-12,
Phase 14; not built): **a real unpack failure, tested with and without `/SUPPRESSMSGBOXES`.**
Inno Setup's help says a silent run still shows its error messages during the installation
unless that switch is given, so with `/VERYSILENT` alone a real file error (the target file
held open, a full disk) can leave Inno Setup's own error box waiting. That box is not one of
the installer's own three, and nothing in the script guards it. The test would hold the target
file open so that the unpack fails for real, once with the switch and once without, and record
what Setup shows, how it ends and with which exit code. Until then: a script passes
`/VERYSILENT /SUPPRESSMSGBOXES` (BUILDING.md), and Phase 14's switch
`/TESTFAIL=unpack-afterremoval` shows only the installer's own text for that case, because the
failure it injects is silent. No way to make a silent run suppress Inno Setup's boxes from
inside the script was found in its help: the command-line switch is the documented one.

**A possible later refinement, not planned:** when the same installer is run again over a
service install, skip the administrator step if `--verify-install` already passes on the same
build. Today the step is repeated, listed first on the screen of changes, so Windows asks
once more; that repetition is what guarantees one build for the service and the program.

### Recorded with signing (the owner and the design reviewer, 2026-12-10)

- **Signing came back into Phase 13** (pull request 7). 0.13.0 is tagged and used for the owner's
  own testing only; the repository stays private. The first public release is the one testers
  download.
- **Gate for the first public release:** the second-laptop plan passes with the signed installer
  on a PC where Smart App Control is on. A signature is not assumed to be enough: Microsoft's
  own pages say a new signed file can still be warned about until it has reputation.
- **Phase 14, the gate for the first public release, in full** (the design reviewer,
  2026-12-11, after the rc2 re-run): the full second-laptop plan with the signed installer,
  and in it each thing that Phase 13 left untested on a real PC: hand-removal of a kept entry
  by the file steps; the uninstaller's [Copy this text]; Antigravity's Delete on an entry
  whose command was changed; a first install with the service on the final build;
  SmartScreen's words; a PC with Smart App Control off or in evaluation; and the message when
  unpacking fails after the service was removed (it has the same silent-run guard as the
  other two message boxes, and has never been made to appear).
- **Phase 14, proposed, not built:** a test-only switch that makes the unpack fail after the
  service was removed, so that CI can show that message's silent path ending by itself with
  its text in the `/RESULT` file. `/TESTFAIL=afterremoval` already fails a later step; this
  would fail the earlier one.
- **Phase 14: the history tool's message without the service.** Today:
  `history needs the winperf-mcp service, which is not available here (absent);
  docs/BUILDING.md, "The service"`. Seen by a tester in Claude desktop on a front-end-only
  install (rc2 re-run). Direction: say what to do (run the installer again and choose the
  background service) and name no developer document. It changes a tool's output text, so it
  is decided then, not now.
- **Phase 14, once the repository is public:** a GitHub environment with the owner's approval
  required before each signing run. The trust in Azure names this repository; it is set up
  again for the public one. The secrets are entered again there (five since Phase 14, in the environment `signing`).
- **Yearly:** the identity validation behind the certificate is valid until 2027-12-10 and must
  be renewed.
- **Before a second certificate profile is added to the signing account:** the CI identity's
  role is on the account (the portal offers no access control on a single profile), so it
  could sign with any profile there. Revisit the assignment first.
- **Open:** whether signing the `.mcpb` file itself changes Claude desktop's "not verified"
  warning. The program inside a bundle is the same signed program.
- **Maintenance:** GitHub warns that actions used by the workflow target an older Node.js.

## Phase 14 — The first public release  (built in the private repository 2026-12-13; the public repository, `v0.14.0-rc1`, `v0.14.0` and the gate on the second laptop 2026-12-14; published 2026-12-15; summary: `docs/PHASE14_SUMMARY.md`)

Collected from what Phase 13 recorded; nothing here is newly decided. The records above, under
Phase 13, hold the detail.

- **The gate:** the full second-laptop plan with the signed installer, on a PC where Smart App
  Control is on, and in it each thing Phase 13 left untested on a real PC ("Recorded with
  signing", above).
- **Going public:** a fresh public repository from the cleaned tree, a noreply author address,
  `build\` out, `scripts\privacy-scan.ps1` clean first (Phase 12a). The trust in Azure and the
  secrets are set up again for it; a GitHub environment with the owner's approval before each
  signing run.
- **For strangers:** a README for someone installing it, SECURITY.md, issue templates. In the
  install instructions, one sentence on Smart App Control: the signed installer runs where it
  is on, and it is never turned off to install this. A measured table of what an install for
  the AI assistant only can and cannot do, against an install with the service.
- **The secret `AZURE_SUBSCRIPTION_ID` is removed** (the design reviewer, 2026-12-11): the
  signing job checks its shape and never uses it. When the secrets are entered again for the
  public repository it is not entered, and the shape check loses its line. The job is not
  changed before then.
- **To decide:** the bundle for Claude desktop (the candidate below); the exit code of a silent
  install that ends NOT FINISHED, before any route that reads it; the wording of `history`'s
  message without the service; the proposed test switch for the third message box.
- **From CI:** the two tests that fail under load (`logfile_win`, `stdio_e2e`); the actions that
  target an older Node.js.
- **The uninstaller's result when something that should have gone is still there** (added
  2026-12-12 by the design reviewer; its own item, after the batch for the pages for strangers
  and before the gate, so that the laptop sees the final screens once). A tester is a person,
  and a person can read `REMOVED, WITH n THING(S) FOR YOU TO KNOW` and the first block and
  stop, while the block that says something could not be removed comes last (BUILDING.md). It
  starts with a design batch, nothing built, proposing: (1) how the program's own lines tell
  the kinds apart (could not be removed, against left on purpose) in `--uninstall-user`'s
  output and its exit codes (D24), with every line it can write listed; (2) the order on the
  uninstaller's screen: what could not be removed first, then what was left on purpose or
  kept, then the file that goes at the next restart; (3) the heading when something that
  should have gone is still there, so that it no longer reads as a plain REMOVED; (4) a
  switch in the test build that makes each case happen, so that CI shows the screen, its
  layout at the three text sizes and the copied text; (5) what changes in the gate plan's "you
  should see" lines; (6) (added 2026-12-12, from pull request #98) the installer's second
  screen's sentence for each choice, so that it does not say less than the complete list of
  changes two screens later: for the first choice it reads "Adds to this PC: one file in your
  own folder", and the complete list names the folder with the uninstaller, the Installed apps
  entry, an entry and a backup per AI app, the record of them and the log. The wording of the
  heading, of the program's lines and of the second screen's sentences is the design
  reviewer's to approve before anything is built; the laptop then sees every changed screen
  once. Also for that wording (added 2026-12-13, from pull request #99): the second screen says
  of the service that "it can read programs that belong to Windows and to other accounts",
  which says more than was measured: more of them, not all (a protected Windows process was
  refused with the service too). The guide quotes the sentence correctly; the installer's
  sentence is what changes. The install guide tells a person to read
  the uninstaller's result to the end, whatever the heading becomes.

### Recorded from the release candidate's laptop session  (the design reviewer, 2026-12-14; for after 0.14.0, none built)

- **A tool reports the PC's offset from UTC.** On the laptop the assistant gave times in UTC
  and asked the person for the time zone. The skill says "local time", and no tool gives the
  offset that would let the assistant follow it.
- **The uninstaller looks whether an AI app is running, and offers Check again**, as Setup's
  fourth screen does. 0.14.0 says it in words only: the first window says that a running
  app's entry cannot be removed, and the result says "Usually the app was running: close it
  completely first."
- **The signing identifiers that are not secrets move from the environment's secrets to its
  variables**, so that the signing job's log reads plainly: in 0.14.0's log the program's
  name reads `***`, because one secret's value equals it. Decide then which of the five are
  secrets at all. The signing job is not changed between the rc that proved it and 0.14.0.
- **`history`'s message tells "installed, not started yet" from "not installed".** Today the
  program knows only that nothing answers at the service's pipe, and calls that state
  `absent`: one sentence for both, ending "Run the winperf-mcp installer", which is wrong
  advice in the first minutes after Windows starts (the service is a delayed start). To
  tell them apart it would have to ask Windows' service manager whether a service named
  `winperf-mcp` is registered, and its state: a read the set-up commands make
  (`--verify-install`) and a tool call does not make today. Until then the guide and the
  skill say to ask again after a few minutes.

## Candidates — What the service shows of another person's programs  (after 0.14.0; each changes D16 and is decided on its own)

Recorded in Phase 14 (the owner, on the design reviewer's recommendation, 2026-12-13). D16
withholds what needs a program opened in another signed-in person's session. Two things it
does not reach were read from the code and are said plainly in 0.14.0 (the installer's
screens 2 and 3, PRIVACY.md, the guide's table); the behaviour is not changed in 0.14.0.
In this order:

1. **`history` leaves out programs in another person's session.** `history` opens no program,
   so D16's rule never applied to it: with the service it holds, for every program on the PC,
   the name, process number and figures of the last hour, and with process events on the
   exact starts, stops and exit codes. To decide: what is stored, what is returned, and what
   the schema says. First candidate after the release.
2. **The service decides by a program's owner as well as its session.** A service or a
   scheduled task under another person's account runs in session 0, where the service opens
   it like any other program there. Deciding by owner would withhold it as that person's
   session is withheld.

## Done in 0.14.1 — `recent_events` answers `messages_of` when a client sends `logs`' default beside it  (found at the gate, 2026-12-14; merged 2026-12-15, pull request #6)

At the gate, on the test laptop, Claude desktop (19.9903.1, from Claude's own installer)
was refused `messages_of` three times of three. The app's window showed a call with three
inputs, and the program's log line for it had seven: the four added ones in the order of
the input schema and, where their values show, at the schema's defaults. That `logs` held
its default is inferred, since the log line writes a list as `[..]`. (0.14.0's pages said
the request was "read from its log": what was read were the program's own log lines, not
the app's request.) `logs` has a default, System and Application, and 0.14.0 refused
`messages_of` beside any `logs`. In Phase 12 the request was answered in Claude desktop on
the owner's PC. That PC has the Microsoft Store package of the same version, and it sent no
defaults on 2026-12-15 (`docs/CLIENTS.md`); so the two installs differ, and "what the app
sends may have changed since", as 0.14.0's pages put it, is not what was seen. Why they
differ is not established. After a refusal the assistant asks by event id, which gives a
group's count and newest message and not each message. 0.14.0 was published on 2026-12-15
with this as a stated known limit.

- **Decided and built:** `messages_of` accepts `logs` beside it when `logs` includes the
  group's log or is the schema's default; `providers` and `event_ids` beside it stay refused
  (`docs/TOOLS.md` section 7). The schema keeps the default of `logs`.
- **Not yet shown:** `messages_of` answered in the client that sent the defaults. The
  release candidate's session on the laptop is to show it.
- **Candidates, to find why one install adds defaults and the other does not (not
  planned):** the Microsoft Store package on the laptop; Claude's own installer on a PC
  without Smart App Control; something per device that the app's version does not show.
- **To decide:** the bundle for Claude desktop (the candidate below); the exit code of a silent
  install that ends NOT FINISHED, before any route that reads it; the wording of `history`'s
  message without the service; the proposed test switch for the third message box.
- **From CI:** the two tests that fail under load (`logfile_win`, `stdio_e2e`); the actions that
  target an older Node.js.
- **The uninstaller's result when something that should have gone is still there** (added
  2026-12-12 by the design reviewer; its own item, after the batch for the pages for strangers
  and before the gate, so that the laptop sees the final screens once). A tester is a person,
  and a person can read `REMOVED, WITH n THING(S) FOR YOU TO KNOW` and the first block and
  stop, while the block that says something could not be removed comes last (BUILDING.md). It
  starts with a design batch, nothing built, proposing: (1) how the program's own lines tell
  the kinds apart (could not be removed, against left on purpose) in `--uninstall-user`'s
  output and its exit codes (D24), with every line it can write listed; (2) the order on the
  uninstaller's screen: what could not be removed first, then what was left on purpose or
  kept, then the file that goes at the next restart; (3) the heading when something that
  should have gone is still there, so that it no longer reads as a plain REMOVED; (4) a
  switch in the test build that makes each case happen, so that CI shows the screen, its
  layout at the three text sizes and the copied text; (5) what changes in the gate plan's "you
  should see" lines; (6) (added 2026-12-12, from pull request #98) the installer's second
  screen's sentence for each choice, so that it does not say less than the complete list of
  changes two screens later: for the first choice it reads "Adds to this PC: one file in your
  own folder", and the complete list names the folder with the uninstaller, the Installed apps
  entry, an entry and a backup per AI app, the record of them and the log. The wording of the
  heading, of the program's lines and of the second screen's sentences is the design
  reviewer's to approve before anything is built; the laptop then sees every changed screen
  once. Also for that wording (added 2026-12-13, from pull request #99): the second screen says
  of the service that "it can read programs that belong to Windows and to other accounts",
  which says more than was measured: more of them, not all (a protected Windows process was
  refused with the service too). The guide quotes the sentence correctly; the installer's
  sentence is what changes. The install guide tells a person to read
  the uninstaller's result to the end, whatever the heading becomes.

### Recorded from the release candidate's laptop session  (the design reviewer, 2026-12-14; for after 0.14.0, none built)

- **A tool reports the PC's offset from UTC.** On the laptop the assistant gave times in UTC
  and asked the person for the time zone. The skill says "local time", and no tool gives the
  offset that would let the assistant follow it.
- **The uninstaller looks whether an AI app is running, and offers Check again**, as Setup's
  fourth screen does. 0.14.0 says it in words only: the first window says that a running
  app's entry cannot be removed, and the result says "Usually the app was running: close it
  completely first."
- **The signing identifiers that are not secrets move from the environment's secrets to its
  variables**, so that the signing job's log reads plainly: in 0.14.0's log the program's
  name reads `***`, because one secret's value equals it. Decide then which of the five are
  secrets at all. The signing job is not changed between the rc that proved it and 0.14.0.
- **`history`'s message tells "installed, not started yet" from "not installed".** Today the
  program knows only that nothing answers at the service's pipe, and calls that state
  `absent`: one sentence for both, ending "Run the winperf-mcp installer", which is wrong
  advice in the first minutes after Windows starts (the service is a delayed start). To
  tell them apart it would have to ask Windows' service manager whether a service named
  `winperf-mcp` is registered, and its state: a read the set-up commands make
  (`--verify-install`) and a tool call does not make today. Until then the guide and the
  skill say to ask again after a few minutes.

## Candidates — What the service shows of another person's programs  (after 0.14.0; each changes D16 and is decided on its own)

Recorded in Phase 14 (the owner, on the design reviewer's recommendation, 2026-12-13). D16
withholds what needs a program opened in another signed-in person's session. Two things it
does not reach were read from the code and are said plainly in 0.14.0 (the installer's
screens 2 and 3, PRIVACY.md, the guide's table); the behaviour is not changed in 0.14.0.
In this order:

1. **`history` leaves out programs in another person's session.** `history` opens no program,
   so D16's rule never applied to it: with the service it holds, for every program on the PC,
   the name, process number and figures of the last hour, and with process events on the
   exact starts, stops and exit codes. To decide: what is stored, what is returned, and what
   the schema says. First candidate after the release.
2. **The service decides by a program's owner as well as its session.** A service or a
   scheduled task under another person's account runs in session 0, where the service opens
   it like any other program there. Deciding by owner would withhold it as that person's
   session is withheld.

## Planned for 0.14.1, first — `recent_events` answers `messages_of` when a client sends every default  (found at the gate, 2026-12-14)

Claude desktop's chat sends each input's default from the schema with every call (read from
its log on the test laptop: three calls). `logs` has a default, System and Application, and
0.14.0 refuses `messages_of` beside `logs`. At the gate, Claude desktop refused `messages_of`
three times of three. In Phase 12 it was answered in Claude desktop on the owner's PC
(`docs/CLIENTS.md`: the questions of 2026-12-05 and the re-check of Phase 12a list
`messages_of` calls with their answers), so what the app sends may have changed since; not
established. After a refusal the assistant asks by event id, which gives a group's count
and newest message and not each message. 0.14.0 was published on 2026-12-15 with this as a
stated known limit.

- **The test** `all_defaults` sends every input's default, for every tool: 45 inputs with a
  default in 15 tools, and 9 without. No tool refuses.
- **The search of 2026-12-14 found no second case** (the design reviewer read it): of the
  inputs with a default (the search wrote 39; the test counts 45, on schemas unchanged since
  but for one description), the presence of one matters in three places, and only this one
  refuses. The other two change no answer: the front-end's wait for the service is the
  window plus 31 s when `window_seconds` is sent and 41 s when it is not; and
  `include_arguments` and `include_command_line` route a call to the front-end only when
  they are not `false`. Every default in the code is the schema's.
- **Not covered by that search:** what other clients send, since only Claude desktop's chat
  was looked at, and through the program's log lines; and a value that is wrong by itself (a default that suits one use of
  a tool and not another, for example `severity` warning with a `messages_of` that names an
  informational event), which is the same whether the default is sent or left out.
- **After the fix, evaluate further:** what other clients send with a call (only Claude
  desktop's chat has been looked at), and whether any other tool should tolerate
  inputs a client fills in.

## Planned for 0.14.1 — A bundle for Claude desktop, front-end only  (decided in Phase 14, 2026-12-13; the design: `build\p14-batch6.md`)

**Built in 0.14.1 (pull request #8, merged 2026-12-15), with a changed purpose.** Claude's
directory no longer accepts a local server as a bundle (read from its pages on 2026-12-15),
so the bundle is for a one-click private install and for a listing in the official MCP
Registry. What was built differs from the paragraph below in three ways: the bundle passes
one option, `--bundle`, which stands for `--no-service` and `--no-log-file`; a release holds
five files, the bundle and the registry's `server.json` among them, both in
`SHA256SUMS.txt`; and `history` and `server_info` say that a copy runs from a bundle.
Publishing to the registry is a later step, by hand, after 0.14.1 is published. **Not yet
shown:** installing the bundle in an AI app (the release candidate's laptop session). The
text below is the record of the decision as it was made.

Decided by the owner and the design reviewer on 2026-12-13: the bundle ships in 0.14.1, not
0.14.0, and 0.14.0's pages do not mention one. Kind A (it carries the signed program, proven
by SHA-256), Claude desktop only, a fourth file of a release and in `SHA256SUMS.txt`. It
passes `--no-service` (always "for my AI assistant only", whatever else is installed) and
`--no-log-file` (removing the extension leaves nothing; a diagnostics file made from a bundle
has no log part). The manifest's tool list is written from the program's own answer, with a
test. Packed by the project's own script, repeatable like the skill's zip. No change to
`--verify-install`. Its own run on the second laptop, with Claude desktop's warning recorded.

**To research with the bundle** (the design reviewer, 2026-12-14, from the release
candidate's laptop session): Claude's upload dialog accepts a plugin whose manifest declares
its components, so one plugin that carries the skill and the server's set-up together is
worth researching.

**A gap the design must close:** `history`'s message for `--no-service` says "Remove that
option from the AI app's entry for winperf." A bundle's user cannot: the option is inside the
bundle. The design proposes a sentence that is true for them (this copy came in an AI app's
bundle; the installer gives the service), and how the program tells the two cases apart
without reading anything it does not read today.

What was known before the decision, kept as the record:


A `.mcpb` bundle that carries the program, as the front-end-only install for Claude desktop
users at the first public release: no installer, no service, no administrator. The test on
2026-12-09 (docs/DISTRIBUTION_NOTES.md, section H) showed it installs, runs and is removed
cleanly. The work it would need is listed there: the manifest's tool list kept in step with the
program by a test, telling the user about the log folder that outlives removal,
`--verify-install`'s wording from a bundle's copy, install instructions that use dragging
(double-click does not work on the Store install), and preparing the user for Claude desktop's
own warning. A bundle is not a way to install beside the service: the installer is.

## Phase 15 and Phase 16  (after 0.14.0 is published)

- **Phase 15:** the announcement. Not held for the bundle.
- **Phase 16:** other AI assistants. **Owed from Phase 13 and not done:** the issue drafted for
  the OpenAI desktop app (it did not connect in the owner's test of 2026-12-07, "Startup
  failed after 66ms"; the installer does not edit it) has not been filed. File it, or decide
  not to, as Phase 16's first item.
- **A candidate for Phase 16, after 0.14.0** (the owner's observation, 2026-12-14):
  Antigravity can use skill files in markdown. To investigate: whether the
  winperf-diagnostics skill can be offered to Antigravity, in what form, and how a person
  would add it. Not looked into yet.

## Candidate — A performance skill (Agent Skills format)  (not scheduled)

Added 2026-12-04 (owner's idea). A `SKILL.md` folder in the repository that gives an
assistant the investigation paths the tool descriptions cannot hold: which tools to chain for
which symptom, what each result does and does not prove, and when to add a web search (a
product version against known issues). Source material: FINDINGS.md. The format is an open
standard read by Claude, Antigravity, VS Code and others, each from its own folder, so it
needs the same per-client re-check as the tools. No C, no release. Reason to build: Phase 10
and 11 re-checks showed a field going unread and one claim the data did not support.
The `diagnose_slow_pc` prompt stays as the path every MCP client has.

## Candidate — The bundle tool's `validate` in CI  (not adopted, 2026-12-15)

Considered for 0.14.1 as a second opinion on the bundle's manifest: the MCPB project's own
tool (`mcpb validate`, `@anthropic-ai/mcpb` 2.1.2), in its own read-only job, pinned by a
lockfile with integrity hashes, installed with `npm ci --ignore-scripts`. Every condition
set for it was met, and the tool accepted the manifest `scripts\package-bundle.ps1` writes.
Not adopted (the design reviewer): pinned, it is 55 npm packages with six advisories in them
on that day (three high, three low), frozen until someone moves the pin, in a workflow that
installs nothing with a package manager; and the test `bundle_zip` already holds the
manifest to the specification. Instead the manifest of a pull request's bundle and of each
release candidate's is validated with the same tool outside CI, and recorded.

**What would change that:** a release of the tool whose own dependencies carry no advisory;
or the tool offered as one file with no dependencies; or a field of the manifest this
project starts to use that its own check does not know and the tool does.

## Candidate — A scheduled daily health report  (not scheduled; needs design)

Added 2026-12-04 (owner's idea). An agent that runs once a day and writes a short report on
how the PC is doing. Open questions before any design:
- **Who runs it:** a scheduled task in an AI client (the client must be able to reach the
  local server at that time), or something the server does itself. The server writing reports
  on its own would be a new behaviour (it only answers calls today) and a DESIGN change.
- **What it compares against:** `history` is in memory and ends when the service restarts, so
  "worse than last week" needs stored baselines. Storing anything on disk is a new decision
  (what, where, how long, and the privacy rules for it).
- **What a report contains,** its size, and what counts as worth telling the owner.
- **Cost:** it must not become the background load the tool was built to find.

## Candidates from client testing (started 2026-12-05; not scheduled)

Found by the owner's test questions in Claude desktop and checked by the engineering team
against the live server. Each needs a contract proposal before it is built.

1. **Uptime and the kind of boot** (2026-12-05; **done in Phase 12, PR #60**). `system_snapshot`'s `uptime_s` read 5 days
   although the PC had been shut down and started several times: with Fast Startup, "Shut
   down" hibernates the kernel, so uptime keeps counting, and only "Restart" (or a full
   shutdown) resets it. The figure was right (the System log's Kernel-General 12 gives the
   same start time; later boots are Kernel-Boot 27 with boot type 0x1) but the answer could not
   say why. To propose: one description sentence ("uptime counts from the last full boot; a
   shutdown with Fast Startup does not reset it, a Restart does"); whether to add the time
   and kind of the last power-on (full boot, Fast Startup, resume from hibernate or sleep) and
   whether Fast Startup is on, from documented sources with no new access right; where such
   fields belong so that no answer grows much. Oracle: the System log's boot events and
   Task Manager's up time.
2. **Account names inside event messages** (2026-12-05, privacy; **done in Phase 12, PR #61**, with addresses). `recent_events` masks
   account SIDs and device instance IDs, but a message written by Windows can carry the
   account name as text (User32 1074: "on behalf of user <PC>\<account>"). Same class as
   the Phase 10 instance-ID mask: survey the real messages first, then propose a rule
   (for example the account part of `<this PC's name>\<account>`), and what must not match.
3. **Marks shown as "?" in event text** (2026-12-05, cosmetic; **done in Phase 12, PR #62**). Kernel-General 12 and 13
   read "?2026?-?11?-?30T..." in `sample_message`: direction marks around the date parts
   come out as question marks where the cleaning rule (Unicode Cf) should remove them.
   Find where they are converted and fix it there.

4. **A month-long look at errors without knowing the event id** (2026-12-05; **measured in Phase 12, item 5; decision in Phase 13**). Asked "is my
   Ethernet adapter working properly?", Claude desktop read 24 hours of events, found none and
   said Windows had logged no problems; the adapter's two hardware I/O errors of 2026-11-29
   were five days back. The 30-day lookback needs `event_ids` or `messages_of`, which a model
   cannot guess for a driver it has not seen. To propose and measure: the 30-day lookback
   also allowed when `severity` is error or critical (the level is already in Windows' query,
   so Windows filters it), with its cost and worst-case size on the owner's PC; and a
   description or prompt line: for a device or driver question, look back 30 days.
5. **More than 30 messages of one group** (2026-12-05; **done in Phase 12, PR #59**). "What changed in the last month?":
   91 Windows Installer events, the newest 30 read, the rest out of reach. To propose: a way
   to continue (for example `before_utc`), under the same size budget. The Phase 10
   candidate of folding repeated messages belongs with it (277 Store updates).
6. **History reaches 60 minutes** (2026-12-05). "Was my PC slow yesterday at 3 pm?" cannot
   be answered from measurements, only from the event log; the answer said so. Belongs with
   the daily-report candidate above: both need a decision on storing anything.
7. **Recorded, not proposed:** what makes a service host busy cannot be attributed. The
   Windows Firewall host (BFE and mpssvc) ran at 10-20 % of a core in bursts; four suspects
   were tested by stopping them and none explained it. The tools show how busy a process is,
   not who asks it to work; that would need tracing (deferred).

**Evidence for decisions already taken:**
- *Tier 3 (throughput) stays unbuilt.* Asked "how fast is my internet?", Claude desktop ran a
  browser speed test (260 Mbit/s down, 120 up) and used `disk_net_activity` to see the wired
  link carrying 94 Mbit/s of it. A client's own browser plus our passive counters answered
  the question and attributed it to a link, with no active test in the server.
- *The tools as a verification loop.* The same session found the iCUE launch loop, caught the
  owner stopping the wrong service, corrected a web summary that did not match this PC, and
  measured before and after each change.

**For the skill (what the session's mistakes teach):**
- A before/after claim needs one change at a time and several minutes on each side: "the
  firewall mystery looks solved" was said on two minutes and withdrawn four minutes later.
- I/O bytes include pipes, devices and network, not only disk: a busy service host "writing
  2.5 MB/s" is not necessarily writing files.
- Put events from the same hour side by side: the adapter's hardware I/O errors
  (2026-11-29 15:33 UTC) came three minutes before an unexpected shutdown (15:36), and the
  link has been at 100 Mbit/s since. Neither answer connected them.
- Ask before starting a speed test: it moves hundreds of megabytes, which matters on a
  metered connection.

**Test method:** the transcript had no tool calls, so routes and call counts could not be
judged. Next round: ask the client to list the tools it called for each answer, or keep
`claude.log`.

**Second round, cold (one new Claude desktop chat per question, 2026-12-05):**
- *Item 4 confirmed.* "Is my Ethernet adapter working properly?", asked cold: three calls
  (`disk_net_activity`, `network_latency`, `recent_events` with `minutes_back` 1440), the
  link, the setting and `driver.installed_utc` all cited (the Phase 11 routing hint works),
  and again "no adapter errors in the last 24 hours": the 2026-11-29 errors missed a second time.
- *A cold question that got no tool call.* "My internet feels slow sometimes. Is it my
  Wi-Fi, my wired connection, or my provider?" was answered from general knowledge, with an
  offer to measure "next time it feels slow"; in the earlier long session the same question
  ran `network_latency` at once. In Claude desktop the tools are loaded on demand: until the
  model searches for them it sees their names, not their descriptions, so no description
  sentence can route a question it decides not to measure. This is the strongest reason so
  far for the skill, whose description is always listed, and it needs checking in each client.
- *"What changed in the last month?"* 11 calls in two batches, event ids chosen by the model
  for the 30-day lookback, the unexpected shutdown found; stopped by the 30-message cap
  again (item 5); did not read `driver` and said drivers were not checked.
- *Passed:* the launch loop (parent, rhythm, exit code, what it could not see) in 4 calls;
  "slow yesterday at 3 pm" (history's reach stated, events checked).

**Third round, with the skill (`skills\winperf-diagnostics`, 2026-12-05):**
- *"Is my Ethernet adapter working properly?", cold:* the skill loaded first, then the same
  three calls as before, but `recent_events` with `minutes_back` 43200 and `event_ids`
  [2, 10400, 219, 27, 32, 41, 6008, 1001]. Found the two hardware I/O errors of 2026-11-29,
  set them beside the unexpected shutdown three minutes later without claiming cause, cited
  `installed_utc`, stated what four pings cannot show, and asked the owner about that
  morning. **Consequence for Phase 12 item 1:** the skill's list of event ids reached the
  errors with the tool as it is, so the severity-based 30-day lookback is no longer the first
  item; re-decide it after the skill has been tried in a client that does not load skills.

**Fourth round, with the skill (2026-12-05):** "What changed in the last month?", cold: 12
calls; network drivers now read from `disk_net_activity` (unchanged since Aug 22 and Jun 21);
the adapter errors set beside the unexpected shutdown; every cut stated ("I read the newest
30"). The 30-message limit was the only thing that stopped it. **Skill revision pending:** a
verdict that blames a slow link for slow internet holds only if the plan is faster than the
link; say so or offer the speed test (third round).

## Deferred — Gated ETW capture (`trace_capture`, `driver_attribution`)

Deferred 2026-12-03 (owner), after the go/no-go review (`build\p8-batch1.md`, Part 2).
`trace_capture`: no-go. `driver_attribution`: no-go for now.

**Trigger for revisiting `driver_attribution`:** a real symptom (audio crackle, input lag,
stutter) together with sustained DPC or interrupt time on some processor well above what was
measured on the owner's PC on 2026-12-03 (idle, 10 s windows: DPC about 0.1 % and interrupt about
0.25 % of the whole machine; the busiest processor at most 2.7 % DPC and 2.3 % interrupt, one
window at 5.5 % DPC), **and** a decision on an elevated client versus capture in the service
(which would change D7/D20).

**Starting point:** `build\p7-trace-design.md`, still a draft, **not reviewed**: nothing in it is
decided. Acceptance as written then: the session always stopped (`logman query -ets`), coexistence
with another kernel tracer, DPC/ISR attribution cross-checked against WPR/WPA, the tool absent from
`tools/list` without `--enable-trace`.
