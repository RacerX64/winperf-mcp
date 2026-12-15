# winperf-mcp — Design

Status: **locked for Phase 1** (2026-11-26). Changes go through a PR that edits this file.

## 1. Purpose

A local, read-only Windows performance diagnostics server speaking the Model Context
Protocol (MCP). It gives an AI client structured, bounded telemetry snapshots so it can
diagnose real-time performance problems, thermal/fan spikes and background resource
contention. It complements a visual tool such as TMOG (Task Manager OG): TMOG is for
looking and scrubbing; winperf-mcp is for asking.

Target scenarios:

- A process at 3–6% total CPU that is actually saturating one core or thread.
- Background polling loops; audio, RGB and overlay daemons.
- High DPC/ISR time, disk latency stalls.
- A process keeping the GPU awake.
- Recent System/Application event log errors that explain a symptom.

Non-goals: changing system state, killing processes, parsing TMOG's private data or
`.tmogtrace` files, shipping a kernel driver, remote (off-machine) access.

## 2. Decisions

| # | Decision | Reason |
|---|---|---|
| D1 | **Language: C (C17), MSVC, x64** | Every API we need is a C API. Small static exe, millisecond startup, lowest observer effect, trivial service registration. |
| D2 | **No MCP SDK; hand-written protocol layer** isolated in `src/mcp/` | No official C SDK exists. A tools-only server needs a small protocol surface. Isolation lets us swap in the C# SDK later without touching collectors. |
| D3 | **Primary transport: stdio** | Works with every major local client (see §6). |
| D4 | **Service transport: named pipe + stdio proxy** (not HTTP) | See §5. |
| D5 | **GPU: vendor-neutral counters first, NVIDIA (NVML) as optional vendor block** | Windows GPU counters work for any vendor. Temperature/fan/power need a vendor library; that sits behind one small interface so AMD and Intel can be added. |
| D6 | **No PowerShell, no WMI at runtime** | Both are slow and create the load we are trying to measure. PowerShell is used only as a test oracle. |
| D7 | **Read-only by default.** Anything that starts a trace session is behind an explicit `--enable-trace` flag and a separate tool. Two standing exceptions: D20 (process events) and D21 (ICMP echo). | Safety and observer effect. |
| D8 | **JSON: yyjson**, vendored in `third_party/` | Small, fast, MIT-licensed, single .c/.h pair. |
| D9 | **Long-lived server state** (Phase 3): PDH queries opened on first use and kept for the life of the server, each in a slot with its own arena; a failed slot is closed and retried after 60 s. GPU vendor libraries (Phase 4) are kept the same way; one keeps about 21 MiB of private bytes for the server's life (measured Phase 7, COLLECTOR_NOTES 22), which is why the memory alarm is 48 MiB once one is loaded (section 4). Unloading it does not return the memory: NVML's library and the ten modules it loads stay mapped after `nvmlShutdown` and `FreeLibrary` (measured Phase 9, COLLECTOR_NOTES 31; Issue #31 closed). | Opening a query costs 100+ ms; per call, it would load the machine being measured. Measured: first `system_snapshot` about 230 ms, later ones about 45 ms. |
| D10 | **One request at a time; no progress notifications; `notifications/cancelled` read but not acted on** (Phase 3) | Every tool finishes in seconds (longest window 10 s); measured client timeouts are about 140 s (Claude desktop) and 180 s (Antigravity), and both send calls one at a time. Revisit for long operations (Phase 7) and Issue #5. |
| D11 | **Fixed minimal rights per feature, never escalated** (Phase 3): `PROCESS_QUERY_LIMITED_INFORMATION` by default, no `PROCESS_VM_READ` anywhere, the thread-module lookup opt-in | Reading other processes must not look like an attack to security or anti-cheat software; what is refused goes into `degraded[]`. Details: §7. |
| D12 | **Out-of-range numbers are clamped and reported; identifiers are never clamped** (Phase 3) | A window of 30 s can safely become 10 s; pid -1 must not silently become pid 0 (owner's decision, 2026-11-27). |
| D13 | **Devices are opened with no access at all** (Phase 5, extends D11): `CreateFileW(..., dwDesiredAccess 0, FILE_SHARE_READ \| FILE_SHARE_WRITE, OPEN_EXISTING)`, and only IOCTLs whose control code carries `FILE_ANY_ACCESS` are sent, checked at compile time | Microsoft: access 0 lets an application "query device attributes without accessing a device". Never read or write access, no second attempt after a refusal. So SATA SMART attributes (`SMART_RCV_DRIVE_DATA`, which needs a read/write handle) are not read (owner's decision, 2026-11-28). |
| D14 | **Service account: LocalSystem, cut down** (Phase 6): required privileges = `SeChangeNotifyPrivilege` only (SeDebugPrivilege and every other privilege absent from the token), service SID type restricted (write-restricted token). **The write-restricted token is checked on each PC, not assumed** (Phase 13, design reviewer, 2026-12-09). Microsoft's page for the setting (Microsoft Learn, "SERVICE_SID_INFO structure (winsvc.h)", read 2026-12-09) says: "The change takes effect the next time the system is started." On the two machines measured, the token was write-restricted from the service's first start after the install, with no restart between: the owner's PC in Phase 6 (docs/COLLECTOR_NOTES.md section 17, item 2) and GitHub's Windows runner in CI run 48337761722 (job `service`, four starts). Two machines are evidence, not proof that every Windows behaves so, and they do not show the page to be wrong; that is why there is a check. At each start the service looks at its own token (`IsTokenRestricted`), logs what it finds and says it in its greeting; `server_info` shows it as `service.token_write_restricted`, `--verify-install` has a line for it, the diagnostics file includes it, and CI asserts it on the first start. When the token is not write-restricted **the service keeps running: the condition is reported, not refused**; `--verify-install` fails that check and asks for one restart of Windows. A restart is asked for only then | What elevation adds comes from the SYSTEM SID in other processes' access lists, not from privileges (measured, Phases 3-5). Unrestricted SID only if a measurement shows something fails, and only after telling the owner (owner's decision, 2026-11-29). D11 and D13 apply unchanged inside the service. |
| D15 | **Pipe trust both ways** (Phase 6): protected DACL (SYSTEM; the service's own SID, which its write-restricted token needs to add instances; the allowed user with individual rights, never `FILE_CREATE_PIPE_INSTANCE`. **The allowed user** (Phase 13, owner 2026-12-07) is one account: the one named with `--allow-user`; otherwise the person signed in to the Windows session `--install-service` runs in (`WTSQuerySessionInformationW` for the command's own session: no privilege, and nothing taken from the command line or the environment), so an administrator's password typed at a standard user's prompt allows the signed-in person, not the administrator; with nobody signed in to that session, the command's own account, which was the rule for every case before 0.13.0; NETWORK denied), explicit Medium no-write-up label, first-instance flag, remote clients rejected, caller's token checked before parsing; the proxy connects at Identification level and requires server session 0 and owner SYSTEM | Another account, a lower-integrity process or a process that took the name first must not reach or impersonate the service (COLLECTOR_NOTES 17). |
| D16 | **What the service reveals** (Phase 6): handle-based facts on another user's session are withheld (by kernel-reported session id); command arguments, command lines (Phase 9) and scheduled tasks are always read in the front-end with the user's own rights; history keeps no paths, arguments, titles or user data | Elevation must not widen what one account sees of another's (owner's decision A4/A5, 2026-11-29; token-based check: Issue). |
| D17 | **Front-end and service must match exactly** (Phase 6; identity widened in Phase 7): the same version and the same build identity, or every call runs in-process; `server_info` shows both pairs on a mismatch. The identity is a hash of every file that shapes the exe: each `.c`, `.h` and `.manifest` (since Phase 9) under `src/` and `third_party/yyjson/`, each schema in `docs/schemas/`, each script in `cmake/`, and `CMakeLists.txt`, with `\r` removed (`cmake/build_id.cmake`). No time, machine, flags or build type: debug, release and asan builds of the same sources match. **When the service does not answer** (0.14.1; the design reviewer, 2026-12-15; not a new decision): the front-end asks Windows' service manager one thing about its own service, by its name, whether it is registered and its state, so that `server_info` (`service.registered`, `service.windows_state`) and `history`'s message can tell "installed, not started yet" from "not installed". It asks about no other service for this, reads only that status, and changes nothing; the service never asks, nor does a front-end started with `--no-service` | The front-end serves the output schemas; two development builds of one version must not match by accident (owner's addition, 2026-11-29). Phase 7 found that a schema-only hash let them match: local ctest end-to-end runs used an installed service of other code (FINDINGS 2e; owner, 2026-12-01). |
| D18 | **One thread does the service's work** (Phase 6): an event loop with a 1 Hz sampler; tool windows run the loop without dispatching; the SCM handler (on the process's main thread) shares only an auto-reset event, a LONG of flags (`InterlockedOr` / `InterlockedExchange`) and a LONG with the last session change for one debug log line (`InterlockedExchange`). **Phase 7 (owner, 2026-11-30):** a second thread, the D20 consumer, shares only one fixed-size single-producer, single-consumer queue (`Interlocked` indexes) with the service thread; the queue never blocks and an overflow is counted. The service thread is the queue's only consumer: it drains it at its 1 Hz tick, at a stop, and at the start of each `history` call (so an answer includes every event already delivered; owner, 2026-12-02), all on the loop thread, at most one queue's worth each time. Stop order: `ControlTrace` STOP, `CloseTrace`, wait for the thread, then STOPPED, with a wait hint meanwhile | Keeps D10 (one call at a time) and the no-lock code; the sampler never misses a tick for a call (design 7). |
| D19 | **DLLs load from System32 only** (Phase 6): `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)` first in `wmain`, `/DEPENDENTLOADFLAG:0x800` at link (not in the `asan` preset, whose runtime DLL lives in Visual Studio's folder) | A process running as SYSTEM must not load a DLL planted beside it or in the current directory (owner's addition, 2026-11-29; COLLECTOR_NOTES 17). |
| D20 | **Process start and stop events by ETW in the service: the one standing exception to D7** (Phase 7, owner's decision 2026-11-30, build\p7-design.md). **Provider** `Microsoft-Windows-Kernel-Process`, **keyword** 0x10 (process), **level** 4 (information); nothing else is enabled. **Session** real-time, no file, `EVENT_TRACE_INDEPENDENT_SESSION_MODE` (another session's failure to take an event must not drop it from ours: without the flag 91-95 % were lost under a build, with it 0, alternated like for like, COLLECTOR_NOTES 20), named `winperf-mcp-procevents` (the Step 0 dump and probe use their own names; each mode stops only its own exact name). **Buffers** 8 KiB each, 48 to 64 (Windows' floor is 2 per logical processor), `FlushTimer` 1 s: 384-512 KiB of kernel memory, which a session orphaned by a crash keeps until it is stopped or Windows restarts (COLLECTOR_NOTES 20). **Completeness:** ETW's own delivery delay (from the event's time to its arrival in our queue) was at most 3.04 s in the service, at idle with a service start and during a heavy build (2026-12-02, COLLECTOR_NOTES 24); the Step 0 dump's 3.0 s was the same delay timed at its callback (COLLECTOR_NOTES 20). So `history` treats everything up to now minus 5 s as complete, 1.96 s above the largest delay measured, and counts an event as late when ETW's delay is over 5 s, with a warning in the log over 4 s (owner, 2026-12-02). The time an event then waits in our queue does not count: each `history` call drains the queue first (D18). An event whose delay spans a sleep or hibernate (QPC counts through both) is counted apart and is not late; it says nothing about the margin (owner, 2026-12-03; COLLECTOR_NOTES 27). **`complete_through_utc` is given only while the session is live** (owner, 2026-12-02, P1-1 and P1-1a; `core/procev_live.c`), otherwise it is null and `source` gives the reason. Live means all three: the session query (`ControlTrace` QUERY, every 10 s) succeeded within the last 15 s; the consumer thread was seen inside `ProcessTrace` within the last 15 s; and the most recent snapshot cross-check passed and ran no more than one process interval plus 5 s ago. A failed cross-check opens a LOSS period back-dated to the last passing check, so the whole unverified stretch is marked; `history` gives `last_cross_check_utc` beside `complete_through_utc`. Between cross-checks, completeness rests on the session and consumer-thread checks alone: **at a 30 s process interval, a silent stall can go undetected for up to 35 s.** **Reach:** one ring row per process, 16 384 rows (decision C3, taken on an estimate of 23.4 events a second); measured, that is about 2 hours at idle (2.3 starts a second) and about 3.2 minutes during a heavy build (85 starts a second, 2026-12-02), so under heavy process churn the events may reach back only minutes, and `history` always states their reach (`oldest_utc`, schema 4; COLLECTOR_NOTES 23; ways to extend it are Issue #30, not decided in Phase 7). **Stop guarantees:** stopped on service stop, shutdown and `--uninstall-service` (`ControlTrace` STOP, `CloseTrace`, the consumer thread joined, then STOPPED); a session of the same exact name left by a crash is stopped at start; the SCM restart (twice, 60 s) does that after a crash; checked with `logman query -ets`. **Permission:** `NT SERVICE\winperf-mcp` is allowed `TRACELOG_CREATE_REALTIME` (0x20) on this program's own session GUID `{F7188795-0DF9-4EE9-912E-66A0C80FC2AD}` only, the measured minimum (COLLECTOR_NOTES 19); granted by `--install-service` when the switch is on, removed by `--uninstall-service`; nothing else in D14 changes and no provider's permissions are touched. **Off switch:** REG_DWORD `ProcessEvents` under `HKLM\SYSTEM\CurrentControlSet\Services\winperf-mcp\Parameters`; absent, 0 or unreadable = off, and then no build starts a session; set at install and changed later without uninstalling with `--process-events on|off`, which asks the running service to read it again (control code 200) and reports the outcome (commands, their undo and exit codes in BUILDING.md; owner, 2026-12-02, P2). **Default off** for a new install, or a service from before the switch (Phase 13, owner 2026-12-07: reconsidered before distribution, as this decision asked; it was on from Phase 7 to 0.12.1). An explicit `--process-events` at install wins, and an existing value is kept (P1-4, P2-4), so a PC where it was on stays on. The installer asks, by a box that is not ticked. **Visible:** `server_info` gives the session state (running, disabled, failed with the Windows error). Events are parsed by a pure, bounds-checked function with one offset table per event version; an unknown version is never read and counts as lost, and it is named in the same words everywhere ("start (id 1) version 5: not read"): in the log once per (id, version) while the service runs, and in the history ring's LOSS period for the time it covers (`hist_pev_period.unread`), from which `server_info` and `history` report it. Image names are cut to the file name when read (D16) | Snapshots every 10-30 s miss most short-lived processes (FINDINGS 2b: about 1 in 6 at idle). The cost gate (at most 9 us per event during a full build, inside the 0.1 % budget with the sampler) was measured before it shipped: about 1.0 us per event during a heavy build (2026-12-02, COLLECTOR_NOTES 23) |
| D21 | **ICMP echo to the gateway and one configured address: the one exception to D7 that sends traffic** (Phase 11, owner's decision 2026-12-04; build\p11-batch2.md; measured in COLLECTOR_NOTES 35). **What is sent:** ICMP echo requests, IPv4 only, 32 bytes of fixed data (as `ping.exe` sends), nothing else: no other protocol, no DNS query, no name lookup of any kind. **To whom:** each interface's default gateway (the next hop of its IPv4 default route) and at most one public address, an IPv4 literal the owner configures with `--ping-public`. There is no default public address. A literal is checked to be digits and dots only, then parsed strictly (`RtlIpv4StringToAddressExA`); a name is refused at start and never looked up. `--ping-public` also refuses, at start, an address that is not a single host: 0.0.0.0/8, 127.0.0.0/8, and 224.0.0.0/4 and above (multicast, reserved, 255.255.255.255); private ranges are allowed, so an owner may point it at a host on their own network (`ping_public_host_ok`, each range tested). **By whom:** the front-end, with the user's own rights, never the service. The tool's route is front-end only (`svc_policy.c`), and the service refuses the tool if it is ever sent there (`svc_service_may_run`, and its own state never has the gate). The service is never given the flag: `--install-service` and `--service` refuse it. **Off unless enabled:** the tool (`network_latency`) is absent from `tools/list`, and refused like any unknown tool, unless the front-end was started with `--enable-ping` (the client's server configuration); `server_info` reports `active_tests` either way. **Caps, enforced by the server:** 1-5 requests per interface and target (default 4), at most 4 interfaces, a 1 000 ms timeout per request, 200 ms between rounds, and a 10 s deadline for the whole call: no request starts that could end after it. So at most 40 requests per call, and one call at a time (D10). Each request is sent from the interface's own address (measured to leave through that interface); requests that let Windows choose the interface are not sent. **Reported:** interface alias, target role ("gateway", "public"), counts, loss and round-trip times; never an address: not the gateway, not the public target, not the source. **One known and accepted case** (owner, 2026-12-04): the server never logs its own arguments, so the configured address is visible in one place only, the server's own command line, which `process_detail` shows with `include_command_line` (opt-in, the owner's own choice). **The developer mode `--dump ping`** sends the same requests when run by hand, with its own caps (`cli/dump_ping.h`). **Nothing else sends:** the ICMP calls appear only in `core/ping_win.c` (lint), the program imports no DNS, HTTP or socket function (`imports_check`), and a packet capture during a full run of every other tool is recorded in COLLECTOR_NOTES 35. | Latency and loss per link tell a weak local link from a provider problem, which no passive reading can (ROADMAP Phase 11, tier 2). Sending from the front-end keeps D16's line: the user's own rights, and a firewall prompt would name a program the user started (none was seen). No operator offers ICMP echo as a service, so this project does not choose one for its users (TOOLS.md, network_latency) |
| D22 | **Setup commands change another program's file only when asked, one entry only, with an exact undo** (Phase 13, owner's decisions 2026-12-07; build\p13-batch1.md, decision 5 and its conditions). `--register-client <name>` adds one entry, `winperf`, to an AI client's own configuration file (Claude desktop, Antigravity; ChatGPT desktop is shown steps until it is confirmed), `--unregister-client <name>` removes it, `--list-clients` reports. **Command line only, never an MCP tool.** The code is in `src/setup`, which no tool, protocol, service or core code may include (lint rule 13), so no tool an assistant calls through this program can reach it; an assistant that can run commands on the PC could run these as it could run any program. **The file is never rewritten from a parsed copy:** the entry is spliced into the original text and every other byte stays. A strict reader refuses invalid JSON or UTF-8, a comment, a trailing comma, a duplicate key in any object, a top level or an `mcpServers` that is not an object, and a file over 1 MiB (the ceiling; Claude desktop's was 33 KiB on the owner's PC); each result is read a second time by yyjson, a different reader, before it is accepted. A refusal writes nothing and prints the steps to do it by hand. **The steps**, in this order and tested with a failure injected at each: the client must not be running; the file is read, never through a link (neither it nor its folder may be a reparse point) and only if it is ordinary (on a disk, not a folder, not read-only, one name); the intent goes into the record; a backup beside the file (`<file>.winperf-backup-<UTC time to the second>`; a second one within the same second takes `-2`, up to `-9`, and after `-9` the command refuses with the file untouched: a backup never replaces an existing file), with the same owner and access rules, is compared byte for byte; the new text goes to a temporary file beside the original, which is given the original's owner, access rules and attributes, compared with them and read back; the client is checked again; the temporary file is renamed over the original in one step; the file is read back. Before the rename, a failure leaves the original untouched and removes the temporary file and the backup. **What is written:** the path of the installed copy of the program, and `--stdio`. Which copy that is does not depend on where the command runs from (batch 2, decision 2, 2026-12-08): the service's file, `winperf-mcp\winperf-mcp.exe` in the Program Files folder Windows reports, when the service is installed and registered as exactly that file; otherwise the copy at `%LOCALAPPDATA%\Programs\winperf-mcp\`; with neither, nothing is registered. A service named `winperf-mcp` that is registered as anything else (or whose registration cannot be read, or whose file is missing) is not this program's install: registration refuses, names what the service is registered as (masked) and says this program did not install it there; `--verify-install` reports the same condition as a failed check. The copy chosen must be byte for byte the copy running the command, or nothing is registered (an upgrade that did not finish; a developer's build beside an older install), so a build folder's exe is never written. The path is printed, masked, before the change. **Whose entry it is** (changed 2026-12-09, design reviewer; before that an entry had to be exactly as written, so turning on the ping test by hand left a dead entry after uninstall). An entry named `winperf` is this program's own when this program's record (`%LOCALAPPDATA%\winperf-mcp\registrations.json`) names that file and the entry's `command` still names the file the record holds. What follows the command may have changed: the person may have added arguments (`--no-log-file`, `--enable-ping`, `--ping-public`, `--log-file`) and a client may have added keys of its own. `--unregister-client` and uninstall remove such an entry whole, and say "with the options added to it" when it held more than this program wrote (other arguments than `--stdio`, or a key other than `command`, `args` and the `disabled` a client adds), without printing them. **KEPT** is only for an entry the record names whose `command` no longer names this program's installed copy; it is left, and the person is told how to remove it. An entry the record does not name was not written by this program and is never touched. **How two spellings of the path are compared** (`src/setup/cfg_path.c`), after JSON decoding, so that a client which rewrites its own file does not turn a dead entry into a KEPT one: `/` and `\` are the same separator; a run of separators is one (two at the very start stay two: a network path); the letters A to Z compare without regard to case; spaces and dots at the very end are dropped, as Windows drops them; every other character must be identical. Two limits, both erring toward KEPT: a letter outside A to Z compares exactly, so a path that differs only in the case of such a letter (`ü`, `Ü`) is not the same (Windows' own case table would need Windows, and this code is the pure part tested and fuzzed off it); and a short (8.3) name is not resolved, because only the disk can say what it names and the old file may be gone. A wrapper, another program in front, quotes, an environment variable, a `\\?\` prefix or anything appended is not the same either. **Moving an entry:** when the installed copy changes place (the service is added or removed), registering again replaces the text of the `command` of this program's own entry and nothing else (`src/setup/cfg_setcmd.c`), by the same steps and with a new backup: arguments and keys added to the entry stay. That edit has the guarantees of add and remove: one run of bytes changed, a re-read by the strict reader, the second reader finding every member of every object on the way down equal except that one command, a failure tested at each step, and fuzzing. `--verify-install` and `--list-clients` say that an entry has options added since it was written, without printing them. Any other entry named `winperf` is left alone and reported. The record holds only what this program wrote (the file edited, the command, whether it added `mcpServers`, the backup's name). **Nothing read from a client's file is printed, logged or recorded.** A release build edits only the known locations; Claude desktop is written to only when exactly one of its three holds a file. **Known limit:** a client started between the last check and the rename, or a helper of it running under another name, may rewrite its file and drop the entry. That loses the registration and damages nothing; the output says so and points to `--list-clients`. **An empty settings file** (owner and design reviewer, 2026-12-10): a file that is zero bytes long, or holds only white space, is an empty configuration, and an entry can be registered into it with the usual backup. Seen on the second laptop: a freshly installed Antigravity has a 0-byte `mcp_config.json`, and was refused as "not valid JSON". Any other content that is not valid JSON is refused as before. After the entry is removed again such a file holds an empty object, `{}`, not zero bytes: the one exception to "byte for byte what it was". | The file belongs to another program and can hold other servers' keys and tokens, and one wrong byte stops the user's AI app from starting its servers. Editing it by hand is the most error-prone step of an install (DISTRIBUTION_NOTES), so the program does it, and refuses on any doubt |
| D23 | **The diagnostics file is the one output made to be posted, so it is built by allow-list** (Phase 13, owner's decision 9, build\p13-batch1.md, and the design reviewer's conditions of 2026-12-08). `--diagnostics <file>` writes one text file for a bug report. **Command line only, never an MCP tool:** the code is in `src/setup` (lint rule 13, as D22), so no tool an assistant calls through this program can reach it; an assistant that can run commands on the PC could run it as it could run any program. **It sends nothing and never writes over a file:** the file is created first, and an existing one stops the command (exit code 3). **Nothing is in the file unless the writer puts it there:** this program's version and build; the service's state, version, build and process-event state; the Windows build, version and edition; the CPU's model name, the processor count, the memory size and each GPU's name; for each tool, called once with its defaults, whether it ran, how long it took, which side answered and each `degraded[]` reason with a count of its fields, never any of its data; the names of the clients this program registered itself with, from its own record, never the record's paths and never a client's file; the last 120 kept lines of the service's log and of the front-end's own log (D24). **Every line passes the masks on its way in:** the tools' masks (section 7), then this PC's account name, profile folder name and computer names wherever one stands as a whole word, then every IPv4 address in any context (kept only on a line that holds a version this program read itself). **The log section is built by allow-list too:** `src/setup/diag_logkinds.h` lists every message this program logs, as its `log_msg` format, with a kind, and a log line is shown only when it matches a listed format whose kind shows it. Text a caller supplied inside a line (a tool's arguments, a method name, the name an error echoes) is replaced by a note and the program's own words after it are kept; the three messages that name a program are left out; of the service's ten-minute `history budget` line only the last two are shown; a line of no listed kind, or as long as the logger allows (it may have been cut), is left out; the section's last line counts each. The client's name and version in an `initialize` line are kept, masked like any text. `tests/log_kinds.mjs` (ctest `log_kinds`) fails the build when a `log_msg` format in `src/` is not in the list word for word, so a log message cannot be added or reworded without deciding its kind. Anything shaped like a pointer (`0x` and nine or more hex digits) is masked in a log line (nine, so that an eight-digit Windows error code or access mask, which a bug report needs, stays), and no log message prints an address of this program's memory (the one that did, a heap's address in the budget line, no longer does). A full SID in a line from before 0.12.1 is masked by the tools' masks. **`degraded[]` reasons** were read one by one (94 places): none carries a name the user chose (a drive label, a connection's alias, a task's or service's name, an interface description); the nearest are a drive letter, a disk number and a counter path from a fixed table. A new reason must keep to that (`src/tools/envelope.h`); `tests/test_diag_tools.c` holds it for a drive label, a connection's alias and a scheduled task's name, placed where the real tools read them. **The cap** is 256 KiB: a line that does not fit whole is left out with every line after it, and a last line says so, so the file ends on a whole line. **Not included:** a log a front-end was told to write elsewhere with `--log-file` (finding it would mean reading a client's configuration) and GPU driver versions (no new GPU work in this phase). The first line says what the file holds and to read it before attaching it. |
| D24 | **The front-end keeps a small log file of its own, for the user only** (Phase 13, batch 2, decision 3, the owner and the design reviewer, 2026-12-08; this row grows with the install layout in the next pull request). A front-end started without `--log-file` also writes its log lines to `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log`, so that a bug report can include them. **What it holds** is what the AI app's own log already gets and nothing more: starts and stops, settings, each tool called with its arguments masked (D-section 7, L2), timings and error replies; never an answer. At `--log-level debug`, which is off unless the user adds it, the items of a list or an object among a call's arguments are written too, masked the same way (0.14.1; `tools/args_full.c`; otherwise a list shows as `[..]`). **Size:** the file never passes 256 KiB; a line that would pass it first renames the file to `frontend.log.1`, replacing the one before, so at most 512 KiB exists. If the rename is refused the file is emptied instead; if that is refused too, the line is not written. **Several front-ends** write to it at once: each line is one append made under a named lock they share, and the file is opened and closed for each line, so lines are never mixed or lost and no handle is held that would block the rename. **Access:** the folder and the files are created with a protected access list holding one entry, the user's account. **Never through a link:** a file or folder that is a reparse point, or not an ordinary file, is refused, and the front-end then logs to the app only and says so. `--no-log-file` turns it off; `--log-file <path>` writes to the named file instead, as before. `--diagnostics` reads its end only through D23's allow-list. Tests and developer tools start the server with `--no-log-file`, so a test run adds nothing to the user's log. **Where the program is installed** (batch 2, decisions 1 and 6, and the threat analysis `build\p13-batch2b.md`): front-end only, one copy at `%LOCALAPPDATA%\Programs\winperf-mcp\`, never elevated; with the service, one copy in the Program Files folder (administrators only), which the service and the AI apps both run and which runs every setup command, so no copy that a standard user can change is ever what an administrator is asked to approve after the first install. **`--verify-install`** only reads, and says that it changed nothing: this exe is the installed copy for the install that is there (the service's presence is read from the system, never from an option); with the service, its folder is administrators-only, it runs and reports this program's build; each registration in the record is as written and names the installed copy; the program answers. One line per check; exit code 1 when any fails. **`--uninstall-user`** removes what this program wrote in the user's account and nothing else: each entry its record names if still as written, by D22's steps, with its backups; its record; its log files; its log and data folders when nothing else is in them. An entry changed since it was written is the person's and is kept (KEPT); a file or entry it could not remove, and a folder holding something it did not create, is listed (LEFT) and makes the exit code 1. It never removes the service, which needs an administrator (`--uninstall-service`). **`--uninstall-service` from the installed copy** (the only copy there is, with the service): a running program cannot delete its own file, but Windows lets it be renamed. Everything else is removed at once; the program renames its own file to `winperf-mcp.exe.removed-` plus a random part, in the same administrators-only folder, and asks Windows to delete that renamed file, and then the folder, at its next restart (`MoveFileExW` with `MOVEFILE_DELAY_UNTIL_REBOOT`, the documented way to add such a request). The command says that one file remains, where it is, that nothing starts it and that only administrators can change it, and that Windows may report a restart as pending to other installers. Exit 0; exit 1, with a `LEFT:` line as `--uninstall-user` gives, only when the rename or a request is refused and a file stays for good. **This program never reads or edits `PendingFileRenameOperations`**, the list every installer and Windows Update share: a mistake there would harm other software. Installing again before a restart is an ordinary install that writes a new `winperf-mcp.exe`; at the restart the old renamed file is deleted and the folder's request does nothing, because Windows removes a folder then only if it is empty. A later uninstall deletes a leftover renamed file itself (its program has ended). Nothing else looks at such a file: a registration and `--verify-install` use the exact name `winperf-mcp.exe`. **For the record** (design reviewer, 2026-12-09): Windows writes each `PendingFileRenameOperations` entry with a prefix (seen as `*1` before `\??\`) for which we found no documentation; that is why this program never reads or edits the list, and it is the reason the withdrawn design, which matched `\??\` and the path exactly, would have taken back nothing and let a restart delete a reinstalled program. After a second uninstall before a restart, the first leftover's request stays in the list and names a file that no longer exists: expected and harmless. That a running exe can be renamed under the Program Files folder's permissions rests on CI run 48337761722 (job `service`), not on API documentation. Not yet tested: the restart itself (the second-laptop plan). The elevated half therefore never runs from a file a standard user could have changed, after the first install. All are command-line actions in `src/setup` (lint rule 13), never MCP tools; an assistant that can run commands on the PC could run them as it could run any program. |
| D25 | **The installer is a shell around the program's own commands** (Phase 13, owner and design reviewer, 2026-12-09; the screens' text: build\p13-screens.md). Inno Setup 6.7.4, pinned and verified before use (docs/DISTRIBUTION_NOTES.md, section G). It shows the screens, unpacks one file and runs `winperf-mcp.exe`'s commands; every other change to a PC is made by those commands, which are tested on their own. It never runs with administrator rights and refuses if started with them. A refused run writes nothing but its refusal, to the log and to the `/RESULT` file when one was named, by the same rules as any other result; in a silent run it shows no window and ends with a non-zero exit code (the design reviewer, 2026-12-11). The one elevated step is the program's own `--install-service --start` or `--uninstall-service`, started through Windows' prompt; the shell learns only how it ended (ran and succeeded, ran and failed, never ran). **A limit no layout removes** (build\p13-batch2b.md): on a first install and on an upgrade, the file Windows is asked to elevate is the copy the shell has just unpacked into the user's folder. What protects that step is the release's signature, shown on Windows' prompt, once releases are signed; until then the screens say the publisher is unknown and tell the person what the prompt should name. A later check, the installed copy verifying a new file's signer before copying it, is recorded in docs/ROADMAP.md for after signing. With the service there is one copy of the program, in Program Files: the unpacked copy is deleted once that copy passes `--verify-install`. **An app's entry when the install changes place** (the service added or removed): an entry this program already registered is shown ticked on the screen that lists the apps, with a line saying that ticked it is moved and unticked it is left and will stop working; the move is in the list of changes; an entry left behind is named on the result screen with the command to move it later. **Which apps are ticked** (changed on 2026-12-10 after the second-laptop test: left unticked, an app was silently not set up, and the person could not tell). On the screen that lists the AI apps, an app that can be set up right now is shown ticked, and the person can untick it. "Can be set up" means: its settings file was found, the app is closed, and the file holds no entry named winperf that the installer did not write. Every other app keeps its line saying why, and has no box to tick. The screen says that ticked apps get one entry added; the list of changes names each edit and its backup; nothing is edited before Install is pressed. Pressing Next with nothing ticked and no app already set up asks, with No as the default; a result with no app set up says so in its title and in a block of its own, with the command to do it later. A silent install edits only the apps named with /CLIENTS; nothing is ticked for it. **A prompt answered No on a first install** leaves a choice on the result screen: keep the install for the AI assistant only, or remove what was just installed. Neither is the default, Finish is not available until one is chosen, and no AI app is touched before the choice. Where an install was already there, nothing is offered and it stays as it was. A silent install cannot ask: it keeps, and the first line of its result says so. **Real paths on screen, masked when copied:** the installer's screens show real paths, since it is the person's own PC; the text its Copy buttons put on the clipboard has the account's and the PC's names masked, since that text is meant for bug reports. Text a person selects and copies by hand is what the screen shows, names included; a sentence beside each Copy button says so (added 2026-12-11, after exactly that happened in the laptop re-run), and the uninstaller's windows no longer open with their text selected. **A silent run shows no window that the installer's own script makes** (2026-12-11): not the question with nothing ticked, not the choice after a No, and none of its three message boxes, whether or not `/SUPPRESSMSGBOXES` is given; the text goes to the `/RESULT` file and the log. (Wording corrected 2026-12-12, Phase 14; the decision is unchanged. It said "no window of the installer's own", which reads as more than is true: Inno Setup's own error box, on a real file error during the unpack, appears in a silent run unless `/SUPPRESSMSGBOXES` was given, so a script passes both switches.) **A kept entry** is removed with the app's own control first where it has one (Claude desktop's "Remove server", Antigravity's Delete in its list of MCP servers), then by the file steps. **Layout:** each page takes the real height of its texts (fixed heights cut text off on a 150% display), the uninstaller's windows are sized once (they were scaled twice and came out larger than the screen), and CI checks the pages at the normal text size and two larger ones; a real display is checked by eye. **Back from the service to the AI assistant only:** the installed copy in Program Files removes the service, through one prompt, before anything is unpacked; a prompt answered No changes nothing. If a later step then fails, the result says the state of the PC plainly (service removed; program installed or not; which entries were moved) and the one thing to do, which is to run the installer again; the same is said when the service is being added and its prompt is answered No or its step fails. It adds no Start-menu or desktop entry, only an Installed-apps entry for the account and the uninstaller's files; this replaces batch 1's Start-menu entry for the diagnostics command (revisit if the second laptop shows the command is too awkward to type). It downloads nothing and contacts no server: it uses none of Inno Setup's download features, and CI reads Windows' record of connections for the compiler, each setup and uninstaller run and the program, with a positive control, and fails on any. The uninstaller does its own work before Inno Setup removes its files, so a declined prompt leaves the uninstaller in place to be run again. `/CLIENTFILE` and the other test switches exist only in test builds. **Signing** (owner and design reviewer, 2026-12-10; docs/DISTRIBUTION_NOTES.md, section D; docs/BUILDING.md): a release is signed in CI, on a tag's run only, with the owner's individual identity through Azure Artifact Signing; no password or key exists. Since 0.14.0 the signing job runs in a GitHub environment, `signing`, and Azure trusts that environment of this repository, not one named tag: GitHub's token for a job in an environment names the environment and no longer the tag. What Azure no longer checks, GitHub and the job do: the environment starts the job only after the owner approves that run, and only for a `v*` tag, which only the owner can create; the job refuses a tag whose commit is not on `main` before it signs in (confirmed by the first signing run in the public repository, `v0.14.0-rc1`, 2026-12-14: the subject GitHub presents for an environment's job names the environment, Azure accepted it, and the job waited for the owner's approval; still to be confirmed: that the environment refuses a run that is not for a `v*` tag, which is set and has not been tried). Administrators may not bypass the environment's rules: GitHub ticks that setting by default when an environment is made, and it is unticked, so the owner's own run waits for approval like any other. The credential in Azure exists only around a signing: the owner creates it before and deletes it after. It is the one protection outside GitHub: with the account on GitHub taken over, a tag could be made and a run approved, and nothing could sign, because between releases Azure holds no credential to accept. The cost: a release needs the owner at the Azure portal each time and cannot be fully automatic. Until 0.13.0 the credential named one exact tag. A release's files are attached to a draft by a separate job, the only one that may write to the repository; it proves each file is the one the job that made it checked, and never publishes (the owner does, after the gate). The program is signed first; the compiler then signs Setup, the uninstaller and Setup's temporary copies itself, because a Setup signed after the compile has those unsigned and Smart App Control blocks an unsigned program outright (seen on the second laptop, 2026-12-10). The job refuses a tag that is not on main, signs only the file the same run built and tested, checks each signature (valid, publisher as expected, RSA, timestamp) and keeps nothing if a check fails. Signing contacts Microsoft at build time; what a person runs still contacts nothing. A signed build's screens say the publisher is verified and is the author's own name; an unsigned build's screens say it is unknown. No test build is signed. Not tested by CI: the prompt answered No for real (it is injected), the screens as a person sees them, a restart, and the message when unpacking fails after the service was removed (guarded like the other two, with no way to inject it yet). | A hand-edited JSON file and an elevated terminal are the two steps most likely to go wrong for a tester (DISTRIBUTION_NOTES). The program already had every command; a shell that only shows, asks and runs them adds no second implementation to keep right |

## 3. Architecture

```
            MCP client (Claude desktop, Antigravity, ChatGPT desktop / Codex, VS Code)
                               │ stdio (newline-delimited JSON-RPC)
                               ▼
                   winperf-mcp.exe  --stdio          (user session, unelevated)
                   ┌─────────────────────────┐
                   │ src/mcp   protocol only │
                   │ src/tools tool handlers │
                   │ src/core  collectors    │◄── used directly when no service
                   └────────────┬────────────┘
                                │ named pipe \\.\pipe\winperf-mcp  (Phase 6)
                                ▼
                   winperf-mcp.exe  --service        (session 0, elevated)
                   ┌─────────────────────────┐
                   │ src/core  collectors    │
                   │ 1 Hz ring buffer        │
                   │ gated ETW capture       │
                   └─────────────────────────┘
```

One executable, three modes:

- `--stdio` — MCP server on stdin/stdout. Collectors run in-process, unelevated.
- `--service` — runs under the Windows Service Control Manager. No MCP on stdio.
- **auto-proxy** — a `--stdio` instance that finds the service's pipe forwards tool
  calls to it and adds user-session facts (foreground window) the service cannot see.
- `--dump <collector> [args]` — developer mode: run one collector and print JSON. No MCP.
  `args` is one JSON object or `key=value` pairs (added in Phase 2 because Windows
  PowerShell 5.1 strips the double quotes out of JSON passed to a program).

Source layout:

```
src/core/     collectors: no MCP, no JSON-RPC. Plain C structs in, plain C structs out.
              Each collector is split in two: `*_win.c` reads Windows into a snapshot
              struct; a pure file (e.g. `proc_delta.c`) turns two snapshots into rates
              and is unit-tested with synthetic snapshots, no Windows needed.
src/cli/      --dump developer mode: arguments in, collector JSON out.
src/tools/    one file per MCP tool: validate inputs, call core, build JSON.
src/mcp/      framing, JSON-RPC, protocol-version handling, tool registry.
src/svc/      service entry, named pipe, ring buffer (Phase 6).
src/main.c    argument parsing and mode selection.
third_party/  yyjson.
tests/        unit tests, protocol tests, oracle comparison scripts.
```

Rule: `src/core` never includes anything from `src/mcp`. That boundary is what makes
D2 reversible.

## 4. Telemetry tiers

**Tier 1 — bounded short-window snapshots (unelevated works, elevated sees more).**

| Data | Source |
|---|---|
| Processes, threads, CPU times, context switches, handles, I/O | `NtQuerySystemInformation(SystemProcessInformation)`, two samples, deltas keyed by PID + create time |
| Per-core CPU, DPC, interrupt, C-state residency, frequency | PDH `Processor Information` set via `PdhAddEnglishCounter` |
| Memory | `GetPerformanceInfo`, `GlobalMemoryStatusEx` |
| Disk latency / queue / throughput | PDH `PhysicalDisk` set |
| Network throughput, endpoints by PID | PDH `Network Interface`, `GetExtendedTcpTable` / `GetExtendedUdpTable` |
| GPU per-process, per-engine | PDH `GPU Engine`, `GPU Process Memory`, `GPU Adapter Memory` |
| GPU temperature, fan, power | NVML (`nvml.dll`, loaded at runtime if present) |
| Event logs | `EvtQuery` with an XPath filter |
| Service names per PID, package names | `EnumServicesStatusEx`, `GetPackageFullName` |

**Tier 2 — gated, elevated, bounded capture.**

In-process real-time ETW consumer that aggregates to top-N for a fixed window and
writes no file: DPC/ISR time by driver, context switches and wakeups by thread.
WPR is not automated; if a full trace is needed the tool tells the human how to
take one for Windows Performance Analyzer.

**History (service only).** A 1 Hz ring buffer holding only top-N summaries, so
"what happened two minutes ago" is answerable. Budget: under 0.1% of one core; if it cannot
meet the budget the rate drops (Phase 6: system totals every 1 s, processes every 10-30 s,
design 8.3). Memory, in MiB like design 8.3's caps (owner, 2026-11-29; it was "under 16 MB",
and the units are now explicit so the result never depends on them), as three limits:
- **the history:** under **12 MiB (12 582 912 bytes)**, enforced by its allocation caps
  (ring 4 MiB, two snapshot arenas 3 MiB each, scratch 1 MiB: 11 MiB);
- **the whole service process:** an alarm on private bytes, with headroom (the log line says
  WARN above it), not a figure to optimise towards: **24 MiB (25 165 824 bytes)** while no GPU
  vendor library is loaded, **48 MiB (50 331 648 bytes)** once one is (owner, 2026-12-01).
  Measured: the vendor library alone keeps 21 132 KiB; with it the service settles at
  37-38 MiB (41.7 MiB the highest reading), without it at about 16 MiB (COLLECTOR_NOTES 22);
- **no growth after warm-up:** once the ring has filled (about 90 minutes), private bytes
  grow by less than **256 KiB an hour**, fitted only over 10-minute windows in which no tool
  call ran: each run of such windows is fitted on its own and the runs are pooled
  (`core/mem_check.h`), so the level a call leaves on purpose (D9) is not read as growth.
  And with calls: **under 1 KiB a call** from round 2 of a 60-minute rotation of every
  service tool (`scripts/memory-per-tool.mjs rotation`; 0.36 ± 0.03 measured on
  2026-12-01). These are the checks that catch a leak, such as a counter query opened per
  call and never closed (D9). The log line also shows the bytes our own code holds
  (`core/mem.h`) beside private bytes, to tell our leak from heap fragmentation; neither
  limit stands in for an explanation of a measured rise (owner, 2026-12-01).

## 5. Service design (decision D4 explained)

A Windows service runs in "session 0", a separate, invisible desktop, usually as an
elevated system account. That brings two consequences:

1. An MCP client cannot start it or talk to it over stdio — it is already running,
   somewhere else.
2. It cannot see things that belong to the logged-in user, such as which window is
   in the foreground.

Two ways to bridge that:

- **HTTP on localhost.** The service listens on a TCP port. Any program on the
  machine can connect to that port, so it needs a token, and the MCP spec requires
  Origin-header checks to stop web pages from reaching it.
- **Named pipe + proxy (chosen).** A named pipe is a private Windows channel with an
  access list. The service creates one that only the allowed user (D15) may open. The
  normal stdio executable notices the pipe and forwards requests through it.

Chosen because: no listening network port, access control is done by Windows, every
client keeps using plain stdio, and the proxy lives in the user's session where it
can see the foreground window. HTTP remains possible later (the optional extensions, unscheduled; ROADMAP) for clients
that only speak HTTP.

Pipe protocol: the same tool-call JSON the tool handlers already use, length-prefixed.
The proxy never forwards raw MCP; the service never parses MCP.

## 6. Client compatibility

stdio is the common denominator.

| Client | Local stdio server | Config |
|---|---|---|
| Claude Desktop, Claude Code | Yes | `mcpServers` JSON |
| VS Code (agent mode) | Yes | `.vscode/mcp.json` |
| Antigravity (Google; replaces Gemini CLI, which no longer accepts personal accounts, 2026-11-27) | Yes (also Streamable HTTP) | `~/.gemini/config/mcp_config.json` → `mcpServers` |
| ChatGPT desktop app, Codex CLI, Codex IDE extension | Yes (shared config) | `~/.codex/config.toml` → `[mcp_servers.winperf]` |
| ChatGPT web, other browser-only apps | No — remote HTTP servers only | Out of scope; would need the optional HTTP transport (unscheduled) plus a tunnel |

Protocol versions: the 2026-07-28 revision made MCP stateless (no mandatory
`initialize` handshake; each request carries its version; `server/discover` is
required). Many clients still use the older handshake. **The server supports both**:
it answers `initialize` for older clients and handles version-in-request plus
`server/discover` for newer ones. Phase 1 starts by reading both spec revisions and
recording the exact message shapes in `docs/PROTOCOL_NOTES.md`; nothing about the
wire format is to be written from memory.

Client configs, the install step, and what each client was measured to do (protocol
generation, request timeout, parallel calls, prompts) are in `docs/CLIENTS.md` (Phase 3).
Clients run an installed copy of the exe, never the one in `build\`.

## 7. Safety and guardrails

- **No generic execution.** There is no tool that runs a command, script or query string.
- **Bounded inputs.** Every numeric input has a default and a hard cap enforced in
  `src/tools`. Out-of-range values are clamped and reported in `clamped[]`.
- **Bounded outputs.** Top-N everywhere; long strings truncated. `truncated: true` means
  the server left out something the request asked for (a server cap or a read limit),
  not the ordinary `top_n` cut, whose totals are in the data (Phase 4, `schema_version` 2).
- **Untrusted text.** Process names, window titles, event messages, service names, paths
  and every other string from other software reach the model. All of them go through one
  cleaning function (`text_clean`): length-limited, control characters and invisible
  characters (Unicode general category Cf, plus the Hangul blank fillers) replaced, and
  always placed in clearly named fields, never mixed into server-authored text.
  (Extended in Phase 3; COLLECTOR_NOTES §6.) Exception (Phase 12 item 4, the engineering
  team's decision 2026-12-05): in event messages the three direction marks U+200E, U+200F and
  U+061C are removed, not replaced, where at least one neighbour is not a letter or digit (the
  start or end of the text, a space or punctuation); Windows puts them around the parts of
  dates. A mark between two letters or digits keeps its `?`, since removing it would join a
  word invisibly. Every other invisible character is still replaced, and names elsewhere
  (processes, services, files) keep the `?` for every mark.
- **Access rights on other processes (Phase 3).** The most the server requests by default
  is `PROCESS_QUERY_LIMITED_INFORMATION` on a process, and no thread handle at all (thread
  data comes from the system process snapshot, which opens nothing). Only an explicit
  opt-in input (`include_thread_modules`) adds `PROCESS_QUERY_INFORMATION` and
  `THREAD_QUERY_INFORMATION` (measured as the minimum on 2026-11-27: the limited thread
  right is refused for the start address), and its description says so. Never `PROCESS_VM_READ` (the server reads no
  other process's memory), never a right that writes, and never a second attempt with
  other rights after a refusal: a refusal becomes `null` + `degraded[]`. Rights and their
  sources: COLLECTOR_NOTES §7.
- **Command text from other software (Phase 5).** Startup commands and service image
  paths can carry secrets (a password or token passed as an argument). By default a tool
  reports only the executable path, cleaned and cut at 260 characters, and `args_chars`,
  the length of the arguments. The opt-in `include_arguments` adds the arguments, cleaned
  and cut at 200 characters; its description says they can hold passwords or tokens.
  Environment variables in a command are left unexpanded. WMI query text is cleaned, cut
  at 200 characters, and its string literals are replaced by `'...'`. Owner's decision,
  2026-11-28.
- **Secrets.** Command lines (Phase 9, Issue #4, option (b); owner's decisions 2026-12-03):
  only on request (`process_detail`'s `include_command_line`, one process at a time), read
  with the user's own rights in the front-end, never by the service, through the limited
  query right alone (`NtQueryInformationProcess(ProcessCommandLineInformation)`, a class
  Learn does not document, looked up at run time; never `PROCESS_VM_READ`). Never more than
  Task Manager shows: the text ends at the first NUL Windows returns, and nothing after it is
  shown, counted or hashed. Cleaned, cut at 1 024 characters, never logged; the description
  says they can hold passwords and tokens. (Phase 3 found no documented way; the class was
  confirmed against `Win32_Process` on the owner's PC.) Environment variables are never read.
  SIDs in event messages are masked, default-deny: only a fixed allow-list of well-known
  SIDs is kept; `S-1-5-21-...-<RID>` keeps its RID, and every other SID with more than two
  sub-authorities keeps only its first two parts (`S-1-12-1-*`). Phase 4, owner's
  decisions 2026-11-27 and -28; rules in COLLECTOR_NOTES section 5.
  **Device instance IDs in event messages are masked** (Phase 10, owner's decision
  2026-12-04): `ENUMERATOR\device-part\instance-part` keeps its enumerator and device part,
  the instance part becomes `*` always (it can be a USB serial or a network adapter's or
  Bluetooth device's address), and a standalone 12-hex-digit run in the device part (not next
  to another hex digit, not inside braces: the Bluetooth address of `BTHENUM\Dev_...` and
  `BTHLE\Dev_...`) becomes `*` too. The same class as drive serials and the access point
  address, which the server never reports. After SID masking, before the cut, in both
  `sample_message` and `messages` and in `--dump events`; rules in `core/eventlog_ids.c` and
  TOOLS section 7.
  **Account names and addresses in event messages are masked** (Phase 12 item 3, the
  engineering team's decisions 2026-12-05): `<this PC>\<account>`, a labelled
  `<domain>\<account>` (Windows' well-known domains kept), profile folders `\Users\<name>\`
  (Public, Default, Default User, All Users kept), e-mail addresses, IPv4 addresses in an address
  context (loopback and 0.0.0.0 kept), IPv6 and hardware addresses. Same place in the order as
  the instance IDs, after them; rules and the oracle's numbers in TOOLS section 7. Accepted
  limits:
  - **An IPv4 address after "from" or "to" with no port is not masked** (B1). Both words precede
    versions too ("upgraded from 1.2.3.4 to 1.2.3.5"); in the owner's 30 days no address followed
    them, while every valid dotted quad with no address context was a version (147 Windows Error
    Reporting parameters, 176 labelled versions, 12 package folders).
  - **Host names are not masked** (B4): nothing tells a host name from a product or file name.
  **This PC's name in event messages is masked** (A5; Phase 12a item 1, the owner's and the
  engineering team's decisions 2026-12-06, `build\p12a-batch1.md` and `-batch2.md`). Survey M1 found
  it in no tool's output but event text: 179 places in the owner's 30 days, all in four positions.
  In any of its forms (NetBIOS, DNS host, fully qualified, read locally with `GetComputerNameExW`)
  and any case, it becomes `*` only in a name position: `<PC>\<account>` not inside a path,
  "computer <PC>", "(<PC>)", "<PC>$", and `\\<PC>\`. So `to the user <PC>\alice` reads
  `to the user *\*`, and `*\*` is always an account on this PC (A2 keeps every other domain). Not a
  rule for the word anywhere: pretending the PC was named OFFICE, DESKTOP, GAMING, HOME, SERVER,
  WINDOWS or LAPTOP, a whole-word rule hid product names in up to 8 504 messages (M2), the positions
  none (M2b), while keeping all 179 real places. A5 runs after A1, A2 and A4: they find an account by
  the name before its backslash, so masking the name first would leave the account showing (tested).
  The same path guard keeps A1 out of paths: on a PC named OFFICE, A1 had masked
  `Microsoft Office\root\...` as `Microsoft Office\*\...` (195 messages in M2b). Accepted limits:
  - **The name standing outside these positions is not masked** (0 of 179 on the owner's PC).
  - **A workgroup or domain name is not masked** (`WORKGROUP\*$`), as A2 keeps domain names.
  - **A one-level path after a space with no separator before it** (`Microsoft Office\setup.exe` on
    a PC named OFFICE) reads as `<PC>\<account>` (none in 30 days, M2b).
  The name does not appear in `system_snapshot` or any other tool (M1, 480 calls with every text
  option on). A5 also masks the name after an option label (`runas /user:<PC>\alice`), for
  command lines (item 2).
  **Paths and command lines get the same masks** (rule P1; Phase 12a item 2, the owner's and the
  engineering team's decisions 2026-12-06, `build\p12a-batch3.md` and `-batch4.md`). Survey M6:
  a profile folder `\Users\<name>\` showed in process image paths and command lines and in
  startup commands, 166 places, and the full SID of one scheduled task in `startup_items` since
  Phase 5, a breach of the standing rule. One rule for all of them, the event-text masks without
  the direction-mark step, in Phase 12's order (mask, clean, cut; `core/privacy_text.c`):
  `process_detail`'s `image_path` and `command_line`, `startup_items`' text fields and its `entry`
  input, `services_overview`'s `executable` and `arguments`, `wmi_activity`'s `sample_operation`.
  A masked path still identifies the program: `C:\Users\*\AppData\Local\Discord\Update.exe` keeps
  its folder, file and version, and `*` there is the signed-in user's own folder; on the owner's PC
  no two values and no two programs became one in any field (`--dump pathmasks`). What is computed
  from a path (versions, `running_count`, Task Manager's name, the Windows folder check) uses it
  whole, before masking. The front-end and the service mask alike. Accepted limits:
  - **An ssh-style git remote loses its host and user** (A4): `git@example.com:octo/repo.git`
    reads `*@*:octo/repo.git` (none on the owner's PC).
  - **Variables are not expanded**, as before: `%USERPROFILE%\...` shows as written.
  Rules and numbers in TOOLS section 3.
  **The logs and the installer's output** (Phase 12a item 5, `build\p12a-batch7.md`): what a log
  line takes from outside (a tool's string inputs, the client's name) and every line the installer
  prints get the same masks, before any cut; the allowed user's SID keeps its RID in `service.log`
  and in the installer's output, where a person's account reads `*\*` and Windows' own accounts are
  named (`svc/svc_names.c`). Program file names in process-event lines are kept. Lines written by
  earlier versions are not rewritten.
- **Network addresses (Phase 4).** Endpoint rows show ports, state and a remote *scope*
  (loopback, private, link-local, public) by default; the addresses themselves only with
  the opt-in `include_addresses`, whose description says it reveals who the PC talks to.
  **The server never resolves an address to a host name** (no DNS or NetBIOS lookups, no
  reverse lookups, no cache reads such as `DnsGetCacheDataTable`): a lookup is network
  traffic the server would cause, it can take seconds, and a name says more about the
  user than the address the opt-in shows. Owner's decision, 2026-11-27.
- **Active test (Phase 11, D21).** Only `network_latency` sends, and only when the front-end was
  started with `--enable-ping`: ICMP echo to each interface's gateway and to at most one public
  IPv4 address the owner configured. It reports aliases and roles, never an address. The service
  never sends. `--dump ping` sends the same requests when run by hand.
- **Other programs' configuration files (Phase 13, D22).** Only the commands `--register-client`
  and `--unregister-client` write to an AI client's configuration: one entry, after a backup,
  with every other byte kept, refused on any doubt. Nothing read from such a file is printed,
  logged or recorded. They are command-line actions, not tools: no tool can reach that code.
  Whoever can run commands on the PC, a person, the installer or a coding agent with a
  terminal, can run them like any other program.
- **Install places and their commands (Phase 13, D24).** One installed copy: under
  `%LOCALAPPDATA%\Programs` without the service, in the Program Files folder with it.
  `--verify-install` reads and reports, changing nothing; `--uninstall-user` removes only what
  this program wrote or created in the user's account, and lists what it left.
- **The front-end's own log (Phase 13, D24).** `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log`: the
  lines the AI app's log gets, never an answer; 512 KiB at most in two files; for the user's
  account only; `--no-log-file` turns it off.
- **The diagnostics file (Phase 13, D23).** `--diagnostics <file>` is the one output made to be
  posted. It is built by allow-list (no tool's answer, no program name, nothing from a client's
  file), every line passes the masks and three stricter rules of its own, it is capped at
  256 KiB, never written over a file and never sent. A command-line action, not a tool.
- **stdout hygiene.** Only JSON-RPC frames go to stdout. stdout is set to binary mode
  at startup. Diagnostics go to stderr and a rotating log file. No `printf` in the
  code base; a lint check enforces it.
- **Sampling windows.** The server is **single-threaded**. A tool that samples over a
  window (two snapshots `window_seconds` apart) sleeps between them and **does not read
  stdin during the window**; requests that arrive meanwhile wait in the pipe and are
  handled, in order, after the reply. That is what "one sampling call at a time" means
  in practice, and it keeps the server itself out of its own measurements. A client that
  needs an answer sooner should ask for a shorter window. (`notifications/cancelled`
  cannot interrupt a window for the same reason; it is ignored, as today.)
- **Window length is measured, not assumed.** Windows are timed with
  `QueryPerformanceCounter` (a steady clock that wall-clock changes do not move) around
  each snapshot, and every response reports `window_ms_actual` from it. Rates are
  divided by the measured length; `Sleep()` can overshoot and the snapshots take time.
- **Observer effect.** One sampling call at a time (others queue). Each response
  reports `cost_ms`, the server's own CPU time for that call. The server tags its own
  PID in results.
- **Degradation is explicit.** Each response carries `elevated` and `degraded[]`
  rather than silently omitting data: one entry per reason, `{fields: [...], reason}`, so
  five fields refused for one reason are one entry (Phase 4, `schema_version` 2).
- **Pipe security (Phase 6, D15).** Pipe ACL limited to the allowed user's SID (D15) and
  SYSTEM; first-instance flag set; message size capped (requests 64 KiB, responses 1 MiB,
  the length checked before any allocation); per-connection timeouts; the service validates
  every input again with the same tool handlers; the proxy checks the server before sending.
- **The service (Phase 6, D14, D19).** No privilege but SeChangeNotifyPrivilege; DLLs from
  System32 only; installed only by explicit `--install-service` / `--uninstall-service` from
  an elevated terminal, never by an MCP tool; the binary in an administrators-only folder
  with a quoted service path; nothing written to disk but its own log.
- **Per-user reads stay in the user's session (for Phase 6).** `startup_items` reads
  per-user registry keys (`HKCU`) and the user's Startup folder. A service runs as another
  account in session 0, where `HKCU` is that account's hive, so under the service design
  those reads must run in the user-session front-end (the stdio proxy), not in the
  service. The same applies to any later per-user read. Owner's note, 2026-11-28.
- **Server guidance (Phase 5).** The server instructions carry a short playbook (the common
  misreadings of this server's data, and how to answer: cite the numbers, name the
  process, say what could not be determined, present any fix as a step for the user). The
  `diagnose_slow_pc` prompt carries the full one. Both are server-authored text; the only
  outside text is the user's symptom, cleaned and quoted as theirs. A rule about reading
  one tool's output goes in that tool's description and in the prompt, not in the
  instructions, which every client receives on every connection and which are capped at
  2 048 bytes (owner, 2026-11-28).

## 8. Known limitations (by design)

- CPU temperature and fan RPM have no standard Windows API and need a kernel driver.
  Not provided. Fan spikes are diagnosed by correlating load.
- Driver-level DPC/ISR attribution needs an elevated ETW capture (deferred 2026-12-03; ROADMAP, "Deferred").
- Unelevated, protected processes and other users' process details are not visible.
- Numbers are defined in `docs/TOOLS.md`; they may differ from Task Manager or TMOG
  where those tools use a different definition.
- Per-connection network byte counts are not available without ETW.

## 9. C conventions

The project owner is learning C through this project, so the code favours being
readable over being clever.

- C17, MSVC `cl`, x64 only. CMake + Ninja with presets (`debug`, `release`, `asan`).
- `/W4 /WX /sdl`; `/analyze` in CI; AddressSanitizer preset run on tests.
- Win32 wide (`W`) APIs internally; UTF-8 at every external boundary.
- Memory: one arena per request, freed in one call when the request ends. No
  individual `free` calls in tool handlers. Long-lived state lives in explicit
  context structs; no mutable globals.
- Every buffer travels with its size. No `strcpy`, `sprintf`, `strcat`, `gets`.
- Every function that can fail returns a status; callers check it.
- One collector per file, one tool per file; files stay under roughly 400 lines.
