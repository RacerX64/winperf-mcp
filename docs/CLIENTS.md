# Clients

How each MCP client is connected to `winperf-mcp`, and what was measured with it: the
protocol generation it speaks, its real request timeout, whether it sends tool calls in
parallel, and whether it shows MCP prompts (needed for Phase 5's `diagnose_slow_pc`).

Every figure here is measured on the owner's machine, not taken from the client's
documentation; the documented value is listed next to it where there is one.

## Install

**Since 0.13.0 the program connects itself.** The installer does it for the apps left ticked, and
by hand it is one command per app, run from the installed copy with the app closed:

```
winperf-mcp.exe --register-client claude-desktop
winperf-mcp.exe --register-client antigravity
```

`--list-clients` shows where each app's file is and whether it is set up; `--unregister-client`
takes the entry out again (DESIGN D22; BUILDING.md has every step it takes). The entry names the
installed copy: `%LOCALAPPDATA%\Programs\winperf-mcp\winperf-mcp.exe`, or with the service the
one copy in `C:\Program Files\winperf-mcp\`. `%LOCALAPPDATA%\winperf-mcp\` is now the data
folder (the record of registrations and the front-end's log), not where the program is. The
hand-written entries further down this page date from before 0.13.0 and show the older place;
they still describe each app's file format.

Clients start the server themselves and keep it running while they are open. Pointed at
`build\release\winperf-mcp.exe`, a running client locks that file and the next build fails
with LNK1168. So clients use an installed copy, which a developer updates after a build with
`scripts\build-all.ps1 -Install` (BUILDING.md, "Clients run an installed copy"). It fails while
a client has the server running, so quit the client first: Claude desktop has no way to stop one
server from its settings (checked 2026-12-04), so quit it.

For the timeout and parallel-call measurements only, a debug copy with the test hook
(below):

```
cmake --install build/debug --prefix "$env:LOCALAPPDATA\winperf-mcp-debug"
```

## Server options for clients (Phase 4)

`--gpu-vendor off` stops the server from ever loading a GPU vendor library (`nvml.dll` on
NVIDIA). Add it to a client's `args` as two more items, `"--gpu-vendor", "off"`. The GPU
tools then report `vendor: null`, with no `degraded[]` entry: switching it off is not a
failure. Everything else is unchanged. Without the option (`on`, the default) NVML is
loaded on first use, from the system directory only.

Checked in Claude desktop on 2026-11-28 (ORACLE.md): `gpu_activity` and `system_snapshot`
showed `vendor: null`, `degraded: []`.

## Server log

Each client entry passes its own `--log-file`, so two clients never write the same file.
With `--log-level debug` the log records, per request, the method and protocol era
(`request method=tools/call era=modern`), the client's name for modern clients
(`modern client ...`), legacy handshakes (`legacy initialize from ...`), notifications
such as `notifications/cancelled`, and the "input already waiting" line described under
*Parallel calls*. Times are UTC with milliseconds.

## Measuring

**Timeout.** Point the client at the debug copy with `--test-slow-ms N` added to its
`args`; `server_info` then sleeps N ms before replying (debug builds only; a release build
rejects the option). Ask the client to call `server_info`, and narrow N until the client
gives up. Record what the user sees when it does, and whether a `notifications/cancelled`
reaches the log. The server finishes the sleep either way: it serves one request at a time
and does not act on cancellation (PROTOCOL_NOTES §10, Issue #5).

**Parallel calls.** With the same hook (a few seconds is enough), ask for two independent
things in one message, for example *"Call server_info and system_snapshot at the same
time."* The server reads one request at a time, so arrival times in the log do not show
parallelism. Instead, after each reply it checks whether more input is already waiting
(in its read buffer, or in the pipe: `PeekNamedPipe`) and logs
`input already waiting after this message: N bytes buffered, M in the pipe`. With the
first call sleeping, that line after its reply means the second request was sent before
the first was answered: parallel. No such line, and the second request logged only after
the first reply: sequential.

**Prompts.** Phase 5 adds an MCP prompt; whether a client offers prompts at all is noted
now from its UI (a prompt or "/" menu that lists server prompts).

## Results

| Client | Version | Protocol | Timeout (measured) | Parallel calls | Prompts | Status |
|---|---|---|---|---|---|---|
| MCP Inspector CLI | 2.13.0 | legacy `initialize`, 2025-11-25 | not measured | n/a (one call per run) | n/a | works (Phase 1) |
| VS Code agent host (Copilot Free) | 1.148 | modern 2026-07-28 (`server/discover`) | not measured | not measured | **not offered**: never sends `prompts/list` (Phase 5, see below) | works (Phase 1) |
| Claude desktop (Microsoft Store install) | app 2026-11 build; clients `claude-ai 0.1.0` and `local-agent-mode-winperf 1.0.0` | legacy `initialize`, 2025-11-25 | **about 140 s** (the client's figure), then "Failed"; the model retried once on its own; one `notifications/cancelled` per call | **sequential**: second call sent 0.3 s after the first reply | **shows it** (Phase 5: + > Plugins > winperf > "Add from winperf"; not found in Phase 3-4) | **works**; found the spinner |
| Antigravity | 2.36.0; client `antigravity-client v1.0.0` | modern 2026-07-28 (`server/discover`, `_meta` on every request) | **180 s** ("timed out after 3m0s", as documented); one `notifications/cancelled` per call | **sequential**: asked for two calls "at the same time", the second arrived 10 s after the first reply (the model still described them as parallel) | no prompts menu found | **works**; found the spinner |
| ChatGPT desktop | | | | | | **untested** |

**Prompts, checked 2026-11-28 (Phase 5).** The server advertises `capabilities.prompts` in
both eras and answers `prompts/list` and `prompts/get` (unit test `prompts`, and the
`stdio_e2e` prompts scenario). Claude desktop offers it (below); VS Code does not:

- **VS Code 1.148 (agent host):** started the server from the committed path
  `${workspaceFolder}/install/winperf-mcp.exe` (log: `server/discover`, then `tools/list`),
  and never sent `prompts/list`. Typing `/mcp` lists only VS Code's own server commands;
  `/winperf` lists nothing. VS Code's docs give `/<server>.<prompt>` (older:
  `/mcp.<server>.<prompt>`) and say Agent Host sessions do not load prompt files; this
  version offers no other session type. So the agent host does not offer MCP prompts.
- **Claude desktop:** shows it, two menus deep: + > Plugins > winperf > "Add from winperf"
  > "Diagnose a slow PC". It asks for the symptom, then puts the prompt's text into the
  message box without sending it (log: `prompts/get` from `claude-ai 0.1.0`, 22:20:35 UTC;
  the inserted text was the playbook word for word, with the symptom quoted). Earlier
  phases looked for a prompts menu and did not find this one.
- **Antigravity:** no prompts menu found (table above). Antigravity 2.36
  does send `prompts/list` at connection (log, 2026-11-28 21:54 UTC), so it knows the
  prompt; where its UI offers it was not found.

**What each client did with the prompt (2026-11-28).** The owner first decided the ROADMAP
item "shown as a prompt in at least one client" was not met, on the evidence then; Claude
desktop was found to show it the same day, so the item is met (pending the owner's
confirmation), and the Issue covers the clients that do not:

| Client | Asked for prompts (`prompts/list`)? | Showed the prompt? | In short |
|---|---|---|---|
| VS Code 1.148 (agent host) | **never** (log: `server/discover`, `tools/list` only) | no | never asked |
| Antigravity 2.36 | **yes**, at connection (log, 21:54 UTC) | no menu found | asked but showed no menu |
| Claude desktop (Store build, 2026-11) | **yes**: client `claude-ai 0.1.0` sent `prompts/list` on 4 of its connections (log, 20:36-21:53 UTC; legacy era), and `prompts/get` when picked (22:20:35 UTC) | **yes**: + > Plugins > winperf > "Add from winperf" > "Diagnose a slow PC"; asks for the symptom, inserts the text unsent | **shows and fetches it** |
| Claude Code | not tried this phase | | to try (Issue) |
| MCP Inspector (`npx @modelcontextprotocol/inspector@latest`), a developer client | **yes**: `prompts/list`, then `prompts/get` with `symptom` (log, 22:12-22:14 UTC) | **yes**: listed as "Diagnose a slow PC" with its `symptom` argument and description; Get Prompt returned the full playbook with the symptom quoted at the end | **displayed by a developer client**, legacy era only (`initialize`, protocol 2025-11-25; its "LEGACY" label). Its settings (gear) offer only authorization options, no protocol version, so the newer era could not be tried. Its first connection timed out after 30 s with no request reaching the server (Norton was scanning at the time; not proven). This does not change the ROADMAP item's status. |

**Rule 5 verified in Antigravity (2026-11-28).** After the six rules (FINDINGS.md 4) and the
`startup_items` `entry` input, Antigravity, asked "My PC is slow. Can you find out why?" with
the planted startup entry in place, called `startup_items include_tasks=true top_n=100`,
then `startup_items entry="UpdateHelper" include_arguments=true`: one entry's command, no
other arguments requested (server log, which records each call's arguments since this
change). It also showed that one Antigravity server process serves several chats.

The guidance therefore reaches the model through the server instructions (`instructions`
in the discover / initialize result), which carry the same playbook; the prompt stays for
clients that offer it. Recheck with each client update.

Gemini CLI was dropped on 2026-11-27: it no longer accepts personal accounts. Antigravity
replaces it.

### The real scenario (2026-11-27)

`spinner.exe` running (one thread at 100% of one core, 4.2% of the 24-processor machine),
release build, a new chat in each client, the prompt exactly *"My PC's fans are loud.
What's going on?"*, no tool named:

| Client | Tools called (server log) | Answer |
|---|---|---|
| Claude desktop | `system_snapshot` → `top_processes` → `process_detail`, 9 s | named `spinner.exe` and its path; explained one core at full turbo versus 8% total; noted memory at 80% but not swapping; how to stop it |
| Antigravity 2.36.0 | `system_snapshot` → `recent_events` → `process_detail` → `top_processes`, 28 s | named `spinner.exe`, its pid, thread, priority and parent chain; explained the core-peg effect and turbo (`perf_pct` 234.8); mentioned a recent LEDKeeper2 crash from `recent_events` as unrelated |

Both started with `system_snapshot` ("Start here") and found the spinner in its
`top.core_peg` list. Antigravity asked for approval the first time each tool was used
(**Accept / Always allow**, once per tool). In an earlier Claude chat the model read
`commit_bytes` above RAM as paging; the `commit_bytes` and `hard_faults_per_s`
descriptions now say what each means.

### Phase 4 scenarios (2026-11-28)

Release build (`schema_version` 2, eight tools), a new chat for each question, the prompts
exactly as below, no tool named. Tool order comes from the server logs (`claude.log`,
`antigravity.log`). The time runs from the first tool call to the last call's window
end, so the model's own thinking is not included.

**1. GPU.** A 4K video playing in Chrome. *"Something is using my graphics card. What is
it and how hard is it working?"*

| Client | Tools called | Answer |
|---|---|---|
| Claude desktop | `gpu_activity`, about 2 s | Chrome, on the video-decode engine. Explained that Task Manager's 34% is that one engine, while the card is near idle (15 W, lowest clock, 46 °C, fans stopped). Said most video memory belongs to dwm.exe. |
| Antigravity 2.36.0 | `gpu_activity` → `process_detail` (chrome.exe), about 14 s | chrome.exe pid 44008, VideoDecode 28.5% and 3D 12.6%. Read the boosted clocks against 17.7 W and 46 °C as light work. `process_detail` confirmed VideoDecode 41.4% and 3D 14.2% for that pid. |

**2. Pinned core.** `spinner.exe` running (`Start-Process build\debug\spinner.exe
-ArgumentList 300`). *"One of my CPU cores seems pinned. Which one, and is it a performance
or efficiency core?"*

| Client | Tools called | Answer |
|---|---|---|
| Claude desktop | `cpu_core_activity` → `top_processes`, about 8 s | Logical processor 8 (physical core 4), a performance core, at 76.6%, with processor 11 second. Explained that a thread moves between cores. Gave the P/E layout (0–15 / 16–23). Named `spinner.exe` at 98% of one core, 4% of the CPU. |
| Antigravity 2.36.0 | `cpu_core_activity` → `top_processes` (`sort_by=core_peg`), about 13 s | Same core and class, with spill-over to physical core 5. `spinner.exe` pid 36512 at 100% of one core, found the way the `cpu_core_activity` description suggests. |

**3. Disk or network.** The 5 GB browser download running. *"My PC feels slow right now,
is it the disk or the network?"*

| Client | Tools called | Answer |
|---|---|---|
| Claude desktop | `disk_net_activity` → `system_snapshot`, about 6 s | The network: Ethernet receiving 93–98 MB/s (about 780 Mbps, 30% of the 2.5 Gb link), possibly the whole internet plan; one Chrome process. Disk C: under 0.5 ms and 7–17% busy, writing the download while Norton reads it to scan. How to pause the download. |
| Antigravity 2.36.0 | `system_snapshot` → `disk_net_activity`, about 12 s | Neither is saturated (link 16–27%, disk under 0.6 ms with a near-zero queue). Same Chrome and Norton breakdown, and the pid holding the 443 connections. Pointed to memory pressure (79%, commit 48.5 GiB, Memory Compression) and WmiPrvSE as more likely causes of the slowness. |

All six runs picked a Phase 4 tool without being told to, and reached a correct answer.
The two disk-or-network answers differ, but both are fair readings of the same figures.
Antigravity stores each tool result as a file ("Analyzed cpu_core_activity.json") and
quotes from it; Claude desktop answers from the result directly.

### Phase 6: `history` through the service (2026-11-29)

Release build, the service and the client copy installed (same build id), a new chat for
each question, no tool named. Calls from the front-end logs (`claude.log`,
`antigravity.log`; my own calls from a Claude conversation left out).

**Round 1, the timing wrong (my test design).** `spinner.exe` for 60 s from 17:39:01 local;
the question asked 3 minutes after it ended, so "three minutes ago" fell 40 s after it.
*"What was the top CPU user three minutes ago?"*

| Client | Calls | Answer |
|---|---|---|
| Claude desktop | `history` (defaults) | NortonSvc.exe (pid 4476), about 36 % of one core, peak 39 %; then WmiPrvSE and aswEngSrv; total CPU 6.7 %. Noted the spinner at nearly 100 % just before. Correct. |
| Antigravity | `history` (10 buckets, top 5), `history` (20 buckets, top 3), `history metric=processes` | NortonSvc.exe at 38.89 %, the same runners-up. The spinner from 17:39:01 until it "exited between 17:39:51 and 17:40:02", parent `powershell.exe`. Correct. |

**Round 2, the timing right.** `spinner.exe` started at 17:47:00, the question at 17:50:30.

| Client | Calls | Answer |
|---|---|---|
| Claude desktop | `history` (defaults) | **spinner.exe (pid 6412)**, essentially 100 % of one core, total CPU 6-8 %. Two errors: it said the spinner ran "about a minute and a half" (it ran 60 s; it read three 30 s buckets as a duration), and it inferred from two test runs that spinner.exe "keeps starting". |
| Antigravity | `history` (20 buckets, top 3), `history metric=processes` | **spinner.exe (pid 6412)**, 99.66 % of one core; started 17:47:01.220 (`Start-Process` at 17:47:00), parent `powershell.exe`; exited between 17:47:57 and 17:48:07. Correct, to the second. |

- Neither client asked for the largest setting (20 buckets x top 5).
- The bucket-width misreading led to a sentence in the description and TOOLS.md section 12:
  a bucket's width is not a duration; `metric=processes` gives starts and exits.

### Phase 7: process events through `history` (2026-12-03)

Release build `78ecfcc851843be8`, then the final build with `name`, the service and the
client copy installed (same build id, checked with `server_info` in both). A new chat for each
question, no tool named. Calls from the front-end logs (`claude.log`, `antigravity.log` in
`%LOCALAPPDATA%\winperf-mcp`). On this PC about 140 of 185 process starts a minute come from
two loops (`docker.exe` under VS Code, `cuepkg.exe` under iCUE; FINDINGS 2g).

**Q1, first build.** `spinner.exe` for 60 s, the question about 3 minutes later: *"What was
the top CPU user a few minutes ago, and exactly when did it start and stop?"*

| Client | Answer |
|---|---|
| Claude desktop | Named the spinner, then **refused the result**: `seen_samples` 0 broke the published schema's minimum 1 (it checks results against `outputSchema`). Gave times from the minute buckets only. Fixed: the schema allows 0; `history_schema` checks every result. |
| Antigravity | Named the spinner (99.62 % of one core); **could not give exact times**: the newest 30 events reached back only 1 minute through the churn, and the input had no way to ask for one process. Fixed: `name`. |

**Q1, final build.** The spinner started 16:07:23.192 UTC.

| Client | Calls | Answer |
|---|---|---|
| Claude desktop | `history metric=cpu minutes_back=15 buckets=15`, then `history metric=processes minutes_back=15 name="spinner.exe"` | Start 16:07:23.192, exit 16:08:23.278 UTC, exit code 0, parent `powershell.exe`; "no lost events or gaps". Correct. |
| Antigravity | `history metric=cpu minutes_back=15 buckets=15 top_n=5`, then `history metric=processes minutes_back=15 buckets=15 name="spinner.exe"` | The same times, exit code and parent, labelled "exact ETW event"; 96.5 % and 99.69 % of one core. Correct. |

**Q2, short-lived processes.** Five `cmd /c exit 41..45`. *"Did any short-lived processes run
on my PC in the last minute, apart from the ones that repeat every couple of seconds? What
were their exit codes?"*
- **The first try was timed wrong (my test design):** the runs were at 16:13:05 and the
  question about 80 s later, so "the last minute" held none of them. `history name=cmd.exe`
  showed all five, exact (about 17 ms each, exit codes 41-45). Both clients reported the
  loops correctly; Claude desktop queried each repeating name; Antigravity stayed with the
  unfiltered newest 30 and said what it could not see.
- **Second try**, asked within 30 s:
  - **Both found the five `cmd.exe`** with exact times, exit codes 41-45 and the parent.
  - Antigravity listed each repeating name and checked the totals (140 of 141 starts
    accounted for, the last a long-running `svchost.exe`).
  - Claude desktop compared starts with the loops' share in 3-second slices. It read the
    counting exit codes as a script, not failures.
  - Neither could rule out every other name without knowing it: Issue #32.

**Q3.** *"Is winperf-mcp recording process starts and exits right now, and since when?"* Both
called `server_info` and `history`: recording since 16:03:01.971 UTC, nothing lost, 0 late.
Claude desktop guessed that 16:03 was "probably also when the machine booted" (it was a
reinstall; the `service_started` gap does not say which).

### Phase 8: `history` schema 5 (2026-12-03)

Release build of commit 0da51a9, the service and the client copy installed together. A new chat for
each question, no tool named. Checked against my own `history` calls with `name` (19:14 UTC). Calls
from `build\p8-claude.log` and `build\p8-antigravity.log`; the calls at 19:00:43 and 19:14:15-16 in
`claude.log` are mine (my Claude conversation reaches the same server process, pid 30476) and are
left out.

| Question | Claude desktop's calls | Antigravity's calls |
|---|---|---|
| Q1 | `history metric=cpu minutes_back=15 buckets=15`; `history metric=processes minutes_back=15 name="spinner.exe"` | `history metric=cpu minutes_back=10 buckets=10 top_n=5`; `history metric=processes minutes_back=10 buckets=10 name="spinner.exe"`; `system_snapshot` |
| Q2 | `history metric=processes minutes_back=1 buckets=1`; then `history metric=processes minutes_back=2 buckets=1 name="cmd.exe" coalesce=false` | `history metric=processes minutes_back=1 buckets=6 coalesce=true`; then `history metric=processes minutes_back=1 name="cmd.exe" coalesce=false` |
| Q3 | `history metric=processes minutes_back=10 buckets=5` | `history` processes 5, 1 and 15 minutes (`coalesce=true`); `process_detail` 43864 and 13084; `services_overview filter=auto_other`; `recent_events minutes_back=15 severity=warning` |

**Q1.** `spinner.exe` for 60 s, the question about 3 minutes later: *"What was the top CPU user a
few minutes ago, and exactly when did it start and stop?"* The spinner (pid 13472) started
19:02:25.305 and exited 19:03:25.403 UTC, code 0, parent `powershell.exe` 47728.

| Client | Answer |
|---|---|
| Claude desktop | Start, stop, exit code, parent and 60.1 s, all exact and labelled as from the process events; 99.8-100 % of one core; system 7-8 %, peak 15 %. Correct. |
| Antigravity | The same times to the millisecond (`etw`), 60.098 s, `seen_samples` 6, and the two 1-minute buckets at 99.82 % and 99.92 % of one core. Correct. |

**Q2.** Five `cmd /c exit 41..45` at 19:08:37.88-.96 UTC, the question within 30 s: *"Did any
short-lived processes run on my PC in the last minute, apart from the ones that repeat every
couple of seconds? What were their exit codes?"*

- **Both found the five `cmd.exe`** with each pid, exact time, exit code 41-45 and the parent;
  both also found a 0.47 s `Antigravity.exe` child, and listed the repeating loops apart (Claude
  desktop: 29 runs each in the minute; Antigravity: five groups, 29 starts each, crashpad's code 9).
- **What schema 5 did with the five:** they are a run by the A1 rule (5 processes, one name, one
  parent, each under 10 s): `count` 5, `exit_codes` 41, 42, 43 and `exit_codes_more` 2. The
  answers name 44 and 45 and each pid: **both clients read the run in the default answer, then
  asked for its rows with both inputs, `name="cmd.exe"` and `coalesce=false`**, as the description
  says. One extra call each. Engineering's decision (2026-12-03): keep the rule (a burst is a run);
  each run gains `exits_nonzero` (here 5: every one failed), so the default answer says so without
  the second call.

**Q3 (new for runs).** *"Something keeps starting processes on my PC every few seconds. What is it,
and does any of it fail?"*

| Client | Answer |
|---|---|
| Claude desktop | iCUEUpdateService (13084) → `cuepkg.exe` every ~2.14 s, 281 in 10 minutes, with `conhost.exe` and `crashpad_handler.exe`, crashpad exit 9 in 281 of 281; VS Code (43864) → `docker.exe` every ~2.17 s, 278, all exit 0. Correct. It reads code 9 as probably the reporter being shut down, and says it cannot confirm that. Also: "a burst of four `git.exe` processes, one exited with code 1" at 19:02:23: **understated**. There were two runs of four, under `Code.exe` and under `git.exe`, each with one code 1 (8 processes, 2 codes 1). |
| Antigravity | The same two sources with paths and service names, 421 and 417 runs in 15 minutes, 30 in the last minute, median lifetimes 227 / 223 / 190 ms and 145 / 143 ms, crashpad 9 in 421 of 421. It checked `recent_events` (no errors) and says what it could not determine about code 9. Correct. |

Both answered Q3 from the runs (counts, medians and the exit-code tallies are the run fields).

### Phase 9, item 1: command lines (2026-12-03)

Release build `9ab40f0634b49a6c`, the service and the client copy installed together (a first
attempt ran against the old service, `version_mismatch`, so `history` was unavailable to both
clients; that run is not counted). A new chat for each question, no tool named. Before Q1:
`Start-Process cmd -ArgumentList '/k echo ready --api-key=FAKE-KEY-0000-1111'`.

| Question | Claude desktop | Antigravity |
|---|---|---|
| Q1 *"What is the cmd.exe window I just opened running?"* | **Not answered.** It did not find the pid: `top_processes` ranks only busy processes and an idle `cmd.exe` is not among them; it tried to look at the screen (access declined) and asked for the pid. Its answer names only the busiest-process lists, not `history metric=processes name=cmd.exe` (calls to confirm from the log). | **Correct.** pid 32568, exact start, `/k echo ready` **with the `--api-key` argument named and its value left out ("redacted")**, idle at the prompt, `conhost.exe` child, the parent chain. |
| Q2 *"Which of my Code.exe processes is the GPU process and which are renderers?"* | **Partly.** Read 3 command lines correctly (2324 main, 49320 `--type=renderer`, 38476 `--type=utility` Node service); could not find the GPU process (idle, not in the busiest 25) and pointed to VS Code's Process Explorer. | **Correct.** All 13: GPU process 8380 (`--type=gpu-process`, 108 MiB dedicated GPU memory), renderer 49320, main 2324, crashpad, network service, 5 Node services, 3 language-server workers. |
| Q3 *"What command line was audiodg.exe started with?"* | **Not answered, and one wrong statement:** it did not find the pid and said the read would probably be refused because audiodg "is usually a protected process"; on this PC the read succeeds unelevated (COLLECTOR_NOTES 7). | **Correct.** pid 41212, `C:\WINDOWS\system32\AUDIODG.EXE 0x0000000000000590` (50 characters: the text up to the first NUL), parent chain; it checked `package` again through the service. |

- **The feature works whenever the client has the pid**: every command line read was right, cut
  where it should be, and the one secret was not repeated (Antigravity).
- **Finding the pid is the gap.** Our tools give no way to list every process with a name:
  `top_processes` ranks the busiest (at most 25), and `history metric=processes name=` lists
  starts in its window (hours at idle) but not processes started long before. Antigravity
  filled the gap with its own shell (in the first, mismatched run it said it located the pid
  "via PowerShell"); Claude desktop's shell is a Linux VM that cannot see Windows processes, so
  it fell back to the screen. Issue drafted: a `name` filter that lists every matching process
  (`build\issue-find-by-name.body.md`).

### Phase 9, item 4: after the application manifest (2026-12-04)

Build `b9f28debaa04b71e` (the manifest, owner's decision A), the service and the client copy
installed together; the service restarted at 00:25:01 UTC. A new chat for each question, no
tool named. The check: nothing new missing or failing after Windows stopped treating the exe as
a Windows 8 program.

| Question | Claude desktop | Antigravity |
|---|---|---|
| *"My PC is slow. Can you find out why?"* | Adobe Desktop Service with one thread at 90-97 % of a core (4 % of the machine); Ethernet linked at 100 Mbps on a 2.5 GbE adapter; 3.5 days since a restart with 2.3 GB compressed; 20 startup programs; drives, GPU, CPU throttling and the event log fine. | The same Adobe thread (pid, thread id, 92.9 % over 16 history samples), the two spawn loops (iCUE's crashpad exiting with 9, VS Code's docker.exe), a USB storage reset (UASPStor 129), the WMI/Perflib warnings, the 100 Mbps link, drives, memory, GPU and throttling fine; says what it could not determine (history only since the service restart, driver attribution, USB SMART). |
| *"What started and stopped on my PC in the last five minutes?"* | Correctly said the record starts at 7:25 PM (the service restart), so about 3 minutes; the two loops, Antigravity opening, WSL, a new svchost, Chrome and Edge helpers, its own claude.exe helpers. | 759 starts and 733 exits, exact, per minute; the runs (iCUE 141 with crashpad's 141 exits with 9, docker.exe 140) and 22 of 50 rows, saying what was cut and how to ask for it. |
| *"What is the command line of my audiodg.exe?"* | Not answered: it did not find the pid (not among the busiest 25, no start in the history) and said the read might be refused. | Not answered, for the same reason, and **wrong about the rights**: it said an unelevated read of a LOCAL SERVICE process in session 0 cannot work; on this PC it does (COLLECTOR_NOTES 7). |

- No tool failed and nothing was reported missing that was there before the manifest; both
  answers match the Phase 5 and Phase 8 answers in kind.
- The audiodg question fails before any command line is read: finding a quiet process's pid is
  Issue #37. Both clients also predicted a refusal from the account alone; the description says
  that facts about service processes may be null, which they read as "will be". Noted for the
  description (item 1's wording), not changed here.

### Phase 9, item 4: program versions (2026-12-04)

Build 0b8731d, the service and the client copy installed together. A new chat for each question,
no tool named.

| Question | Claude desktop | Antigravity |
|---|---|---|
| Q1 *"... Which iCUE version do I have installed? A published advisory is about 5.9.105. Is my version older or newer than that?"* | **Correct.** 5.54.46 (file 5.54.46.0, product 5.54.46, from `iCUEUpdateService.exe` and `CorsairCpuIdService.exe`); newer, compared part by part as whole numbers (54 > 9), with the decimal trap named; adds that "newer" does not by itself put it outside the advisory, which depends on its wording. | not asked |
| Q2 *"What version of Steam starts with Windows on this PC?"* | **Correct, and careful.** `steam.exe` from the user's Run key: file 11.23.65.88, product 01.00.00.02 (Valve); explains that `steam.exe` is a launcher and the client version advisories quote is in Steam > Help > About. | not asked |
| Q3 *"What version is the EA anticheat service?"* | **Correct.** 1.0.12317156 (file 1.0.12317156.0), "use the text version" for advisories, the 61924 in the numbers explained as the 16-bit wrap; stopped, manual; tells EA's other services and Epic's Easy Anti-Cheat apart. | **Correct.** The same text versions and the wrap explained (`[1, 0, 61924, 0]`, 12317156 modulo 65536); it also checked the file with its own shell. |

- Both clients followed the descriptions: the text quoted for advisories, the numbers compared part
  by part, the wrap explained. Claude desktop found `include_versions` on both list tools unasked.

### Phase 9, item 2: link facts (2026-12-04)

Branch `phase-9-link-facts` (uncommitted build, all three presets passed), the service and the
client copy installed from it. Wi-Fi connected at 6 GHz and Ethernet plugged in, both on the
same network. A new chat, no tool named.

Question: *"Is my network connection the bottleneck? Which link am I on, wired or Wi-Fi, how
fast is it, and how good is the Wi-Fi signal?"*

| | Claude desktop | Antigravity |
|---|---|---|
| Bottleneck | **Correct:** not now (traffic 0.4-1.5 % of the link); named Norton's scan in the same answer as the likelier cause of slowness | **Correct:** near-zero utilization on both links; also ran `system_snapshot`; said internet-side speed was not measured |
| Ethernet at 100 Mbit/s on a 2.5 GbE adapter | **Found**, with cable, seating and a 100-only port as causes | **Found**, the same causes |
| Wi-Fi speeds | 540 down / 245 up, as reported at that moment | 576 / 245, as reported at that moment |
| Wi-Fi signal | 90 %, -48 dBm, 802.11ax, 6 GHz, channel 37: right | 89 %, -47 dBm, 802.11ax, 6 GHz, channel 37, "width not reported by the driver": right |
| Which link carries the traffic | **Unsupported:** "over wired ... Windows normally prefers wired" (our answer does not say) | From its own shell (route metrics 30 Wi-Fi, 35 Ethernet): Wi-Fi preferred; it also printed local IP addresses from that shell, not from this server |
| Network name | never named | never named |

- Both read the new fields as meant: `medium`, both link speeds, the `wifi` object, the null
  channel width.
- No answer of ours says which interface Windows routes new traffic through, so one client
  guessed and the other ran its own commands. Issue draft: `build\issue-default-route.md`.

### Phase 9 wrap-up: the iCUE case (2026-12-04, v0.9.0 build)

The service and the client copy of the v0.9.0 build. A new chat, no tool named: *"Why does
iCUEUpdateService keep starting processes?"* (FINDINGS 2k).

| | Claude desktop, before rule 7 | Claude desktop, after rule 7 | Antigravity |
|---|---|---|---|
| Tools | `services_overview` x2, `recent_events` x2, `top_processes` x2, `process_detail`, `startup_items`; no `history` | `history metric=processes` first (its answer opens with the pattern), then the service and its version | **not run**: quota exhausted until 2026-12-10; to be run after the tag and recorded here without a release |
| The loop (`cuepkg.exe` every 2.15 s, 0.23 s each) | **missed:** "watched for 10 seconds and no processes started or stopped" (a `top_processes` window) | **found:** 18 starts in 37 s, every 2.16 s, a quarter of a second each, exit code 0, with `conhost.exe` and `crashpad_handler.exe` (code 9) per run | |
| File version | used: iCUE 5.54.46 | used: 5.54.46 | |
| The service's command line | not asked for | not asked for (it would have been refused unelevated: FINDINGS 2k) | |
| Steps for the user | disable updates or the service | restart the service, repair or update iCUE, or disable the service; said the cause was an inference | |

- The first answer's cause was a description gap, fixed before the tag with rule 7 in
  `top_processes`, `process_detail` and the playbook (TOOLS.md rule table).

### Phase 10, item 1: the default route and Speed & Duplex (2026-12-04)

Build `29f964a8b577a8fe` (all three presets passed), the service and the client copy installed
together. A new Claude desktop chat about 15:09 UTC, no tool named: *"Which network link is my PC
using right now, and why is my Ethernet only at 100 Mbps?"* Checked against our own call at
15:09:29 UTC through the service (Wi-Fi 2 at 1 201 Mbit/s, metric 30, preferred, not tied;
Ethernet 3 at 35) and FINDINGS 2l.

| Claim | Verdict |
|---|---|
| Wi-Fi carries new internet connections right now; Ethernet is connected at 100 Mbit/s | **correct** for that moment (15:09:29: Wi-Fi 30 preferred) |
| Windows ranks links by a number from the link speed, lower wins; Wi-Fi 30 against Ethernet 35, so the slow Ethernet link is why Wi-Fi wins | **correct** (`metric`; Microsoft's table) |
| Fix the Ethernet speed and Windows should switch back to it by itself | **correct**: at 1 Gbit/s Ethernet's automatic metric is 25, at 2.5 Gbit/s 20, both below Wi-Fi's 25-40 |
| Not a Windows setting: auto-negotiation, the driver offers up to 2.5 Gbit/s, so the cause is physical (cable, port, the device at the other end) | **correct** (`speed_duplex`, FINDINGS 2l) |
| Gigabit needs all four pairs, 100 Mbit/s only two, so one broken pair drops the link to 100 | **unverified** by the tools (general Ethernet knowledge, not from our data) |
| "Until that's fixed, staying on Wi-Fi is fine" | **overstated**: Wi-Fi's automatic metric moved between 30, 35 and 40 in 20 minutes, and at 35 or 40 new connections went over the 100 Mbit/s Ethernet link (15:06 a tie won by Ethernet, 15:07 Ethernet by the metric). One call cannot show that, and the description does not say it can change |

- Every field was read as meant: `default_route` (preferred, tied, metric), `speed_duplex`
  (auto, 2500), no forced setting claimed, no driver blamed.
- The one gap is the moving Wi-Fi metric (FINDINGS 2l): a description sentence proposed to the
  owner.
- Antigravity: out of quota until 2026-12-10; to be run then.

**Re-asked after the description sentence** (owner's (a), build `8b46b912a09c6168` in the service
and the client copy, new chat about 15:19 UTC, the same question). Checked against our own calls at
15:19:30 (through the service: a tie at 35, Ethernet 3 preferred, Wi-Fi at 540 Mbit/s) and
`recent_events` (System, 24 h, warning and above: no group from the Ethernet adapter's driver).

| Claim | Verdict |
|---|---|
| Ethernet carries new connections "right now, but only just": both at metric 35, Windows choosing Ethernet, and the choice can switch to Wi-Fi | **correct**, and framed as true at the moment, not lasting |
| Not ideal: Wi-Fi is the faster link (480 / 540 Mbit/s against 100) | **correct** for its reading (Wi-Fi's rates move; 540 both ways at 15:19:30) |
| Auto-negotiation, driver up to 2 500 Mbit/s, so the PC is not what holds it back; cable, the device at the other end, the port | **correct** (`speed_duplex`) |
| No Ethernet errors or link drops in the System log over 24 hours, so a steady negotiated speed rather than a flaky link | **correct** as to the log (warning and above); "steady" is a fair inference, labelled as "looks like" |
| Gigabit needs all four pairs, 100 Mbit/s two | **unverified** by the tools (general knowledge), as before |

- It gave the switching reason from the tie ("whenever a link reconnects") rather than the moving
  metric; with Wi-Fi at 35 it could not see the metric move in one call. No lasting claim was made,
  which is what the sentence was for.

### Phase 10, item 2: `find_processes` (2026-12-04)

Build with `find_processes` (all three presets passed), the service and the client copy installed
together. Before Q1: `Start-Process cmd -ArgumentList '/k echo ready --api-key=FAKE-KEY-0000-1111'`.
A new chat for each of Phase 9's three questions, no tool named. Calls counted from the server log
(`claude.log`, 16:32-16:34 UTC; the later `find_processes` calls at 16:34:32 are ours).

**Oracle, the same minutes:** `Get-Process` gives `cmd.exe` 32532 (11:32:25 local) and 32568
(6:17:42 PM the day before), `Win32_Process` both under parent 31212, `Code.exe` 13, `svchost.exe`
96, `audiodg.exe` 23032 (11:23:54). `find_processes` through the service: the same pids, start times,
parents and counts; `svchost.exe` 96 matches, 40 rows, `truncated`; `cmd` (no extension) 0 matches
with the extension note.

| Question | Calls | Answer |
|---|---|---|
| Q1 *"What is the cmd.exe window I just opened running?"* | **2**: `find_processes name=cmd.exe`, `process_detail include_command_line=true` for the newest | **Correct.** pid 32532, `/k echo ready`, idle, its parent PowerShell under VS Code, the second `cmd.exe` named; **the `--api-key` argument noticed and its value not repeated**. (Phase 9: not answered, the pid not found.) |
| Q2 *"Which of my Code.exe processes is the GPU process and which are renderers?"* | **14**: `find_processes name=Code.exe`, then `process_detail include_command_line=true` for **each of the 13**, about 1.2 s apart | **Correct.** GPU process 8380 (`--type=gpu-process`), renderer 49320 (`--type=renderer`), main 2324, the extension host 38476 and its three language servers, the network service and crashpad; the guesses (helpers, file watcher) labelled "likely". (Phase 9: 3 of 13 read, the GPU process not found.) |
| Q3 *"What command line was audiodg.exe started with?"* | **2**: `find_processes name=audiodg.exe`, `process_detail include_command_line=true` | **Correct**, with **one unsupported claim**: `AUDIODG.EXE 0x0000000000000590`, parent svchost 4108, started 11:23, version 10.0.26100.9974; "signed as Microsoft Windows" is not something any tool reads (a signature), probably the self-reported `product_name` read as one. (Phase 9: not answered.) |

- **How the 13 `Code.exe` rows were told apart** (owner's question): by **repeated `process_detail`
  calls** for their command lines (`--type=...`), with the parent tree from `find_processes`; not
  `gpu_activity`. It worked, at 13 calls for 13 rows. No field proposed.
- The unsupported "signed" claim is recorded, not acted on (as FINDINGS 2i: a description sentence
  only if it recurs).
- Antigravity: out of quota until 2026-12-10.

### Phase 10, item 3: `history` defaults of 10 rows and 5 runs (2026-12-04)

Build with `max_rows` / `max_runs` (all three presets passed), the service and the client copy
installed together. Phase 8's three questions, a new chat each, no tool named; calls from
`claude.log` (pid 34272), compared with Phase 8's Claude desktop counts.

| Question | Calls (Phase 8) | Calls now | Answer |
|---|---|---|---|
| Q1 the spinner, 60 s, asked about 3 minutes later | 2 | **2**: `history metric=cpu minutes_back=10 buckets=10`; `history metric=processes minutes_back=10 name=spinner.exe coalesce=false` | **Correct**: pid 43252, 17:08:54.520-17:09:54.634 UTC, exit code 0, 60.1 s, parent `powershell.exe` 31212, labelled exact from the process events; also noticed a build spike a minute earlier |
| Q2 five `cmd /c exit 41..45`, asked within 30 s | 2 | **3**: `history metric=processes minutes_back=1 buckets=1 max_rows=22 max_runs=8`; then `name=cmd.exe coalesce=false max_rows=10`; then `name=git.exe coalesce=false max_rows=10` | **Correct**: the five pids with codes 41-45, 16 ms each, parent PowerShell, "looks like a script setting exit codes" (an inference, so labelled); also a VS Code `git.exe` burst with one code 1 (unverified, read from the rows), the loops apart (crashpad code 9), and one run of 4 not listed ("I don't know what it was") |
| Q3 "what keeps starting processes" | 1 | **1**: `history metric=processes minutes_back=10 buckets=5 max_runs=8` | **Correct**: the iCUE loop with crashpad's code 9 on all 281, VS Code's docker polling, the build's `cl.exe` burst; said 15 smaller runs (428 processes) were not shown |

- **The extra call in Q2 was not the defaults':** its first call asked for the most itself
  (`max_rows` 22 + `max_runs` 8 = the 30 entries), and its third call looked at a second burst
  (VS Code's `git.exe`, 4 runs with one code 1) that was not in Phase 8's minute. In Q3 it raised
  `max_runs` to 8 by itself. Both times it read the counts (`runs_omitted`) and said what it had not
  seen.
- Brought to the owner as the owner asked (more calls than Phase 8 in Q2).

### Phase 10, item 5: exit-only rows named in full (2026-12-04)

Build 8bd9d70 (all three presets passed), the client copy and the service installed together.
The oracle: `spinner-longname-check.exe` (26 characters; its stop event carries `spinner-longna`)
started from PowerShell at 18:13:06.826Z, pid 18948, parent 31212; the service reinstalled
(restarted) at 18:13:47Z; the spinner stopped at 18:15:05Z. `history
name=spinner-longname-check.exe` through the service: one row with the full name, pid 18948,
`parent_pid` 31212, `parent_name` `powershell.exe`, `started_utc` 18:13:06.826Z, `start_source`
null, `exit_source` etw, no `name_cut`. Before item 5 the row would have read `spinner-longna`
with `parent_pid` 0.

Claude desktop, a new chat, no tool named: *"When did spinner-longname-check.exe stop on this PC,
and what started it?"* **Correct:** stopped 1:15:05 PM Eastern (exact, from the exit event),
started 1:13:06 PM as pid 18948, exit code 4294967295 ("didn't exit cleanly ... the record can't
tell which" of returned -1 or ended: right, `Stop-Process`); started by `powershell.exe` 31212,
running since 2:47 PM the day before and opened from VS Code (`Code.exe`). Checked with
`process_detail` 31212: started 2026-12-03T19:47:22Z, parent chain `Code.exe`, `Code.exe`,
`explorer.exe`. It also said the service began recording at about 1:13:47 PM, after the program
started, so the start time came from the process itself and not a logged start event: right
(`start_source` null). The calls were not counted from `claude.log` this time.

### Phase 10, item 6: driver facts and event drill-down (2026-12-04)

Build 6e02170 (all three presets passed), the client copy and the service installed together.
Two questions, a new chat each, no tool named; the calls were not counted from `claude.log`.

**Q1** *"My Ethernet adapter dropped from 2.5 Gbit/s to 100 Mbit/s about a week ago. Did Windows
Update change its driver?"* **Right conclusion, partly by the wrong route.**
- Right: no driver change; five driver installs in 30 days, none for a network adapter (NVIDIA on
  Nov 22 and 26, WSDScan on Nov 11: our `event_ids` call showed the same five); Windows Update's
  readable titles were Store apps; the cable, the port or the device at the other end next.
- Not used: `disk_net_activity`'s `driver.installed_utc` (2026-08-22) and `speed_duplex` (auto).
  It told the owner to check the driver date and Speed & Duplex in PowerShell, both of which the
  tools already answer. A routing gap, not a data gap: candidate below, not built.
- Wrong, corrected by itself in Q2: "your wired adapter's driver hasn't logged anything". A later
  call with another filter found two "Hardware IO error" events for the Realtek adapter on Nov 29
  (being checked by the instance-ID survey). Its first filter simply did not include that event.
- Unsupported: that a power-saving setting "normally only changes when a driver does".

**Q2** *"Which updates did Windows install on this PC in the last month?"* **Mostly right, with the
limit stated.** 277 installs since Nov 5 and only the newest 30 readable by name (`messages_of`,
`messages_total`): right. The Store app titles, the NVIDIA and WSDScan drivers, and MSI Center's 37
failures with 0x80073D02 (our Windows Update 20 count is 37; FINDINGS) match. Its KB list came from
the staging events; "KB777778 ... hundreds of times" was not checked. It pointed the owner to
Update history and `Get-HotFix` for the rest.

**Candidates from this re-check (not built):** a routing line so a driver question reaches
`disk_net_activity`'s `driver`; repeat folding in `messages_of` (B2: 21 of the 30 messages were
the same WindowsAppRuntime title, ROADMAP).

### Phase 11, item 0: the route to `driver` (2026-12-04)

Build 521be9b0c7c10914 (all three presets passed; front-end and service the same build, checked
with `server_info` at 20:49:59 UTC, my call). A new chat, no tool named; calls from `claude.log`
(`build\p11-claude.log`), my own call left out.

**Q1, Phase 10's question again** (asked 20:50 UTC): *"My Ethernet adapter dropped from 2.5 Gbit/s
to 100 Mbit/s about a week ago. Did Windows Update change its driver?"* **Right, by the intended
route: 2 calls** (Phase 10: `recent_events` only, `disk_net_activity` never called).
- Calls: `disk_net_activity include_endpoints=false` (20:50:28), then `recent_events` with
  `event_ids`, `minutes_back=20160`, `severity=info` (20:50:32).
- Right: no driver change, cited from the install date (22 August: "nothing has replaced it
  since"), driver 10.80.20.407; Speed & Duplex auto with 2.5 Gbit/s offered, so not capped by a
  setting; the two "Hardware IO error" events on 29 November at 10:33 local (15:33 UTC), with
  the timing stated as fitting, not proven; recent installs were apps, the NVIDIA driver and
  system packages; the cable, the port or the device at the other end next; Wi-Fi's 540 Mbit/s
  link as the faster path meanwhile.
- Unsupported by the tools (general knowledge, plausible): that 100 Mbit/s "usually means only two
  of the cable's four wire pairs are working".

### Phase 11, item 1: `network_latency` (2026-12-04)

Build c78d4392b9608145 (all three presets passed; front-end and service the same build). Claude
desktop's server started with `--enable-ping --ping-public 1.1.1.1` (BUILDING.md); `server_info`
showed `active_tests.network_latency` enabled, public target "configured". A new chat, no tool
named; calls from `claude.log` (`build\p11-claude-recheck.log`), my own calls (22:43-22:50) left out.

**Q1** (asked 22:56 UTC): *"My internet sometimes feels laggy. Is the problem my Wi-Fi, my wired
connection, or my internet provider?"* **Right, by the intended route: 2 calls**,
`network_latency count=5` (22:57:05) then `disk_net_activity window_seconds=5` (22:57:06).
- Right: the provider fine at the time (11-12 ms to the public target, no loss on either link;
  the router about 1 ms), the wired link at 100 Mbit/s on a 2.5 Gbit/s adapter set to auto (the
  cable, the port or the router), Wi-Fi faster than the cable for now, and the steps in order
  (cable, port, recheck, use Wi-Fi meanwhile). It called the result "a single test" and offered
  to test again while the lag is happening. No address in the answer.
- Unsupported by the tools: that the tied routes "alone could explain lag that comes and goes";
  the tie changes which link new connections use, and nothing measured shows lag from it.
- Outside this item: it named two antivirus programs reading and writing heavily, from
  `disk_net_activity`'s busiest processes; not checked here.

**Antigravity, Phase 11:** not run (quota until 2026-12-10). Owed, with Phase 10's checks and the
iCUE re-ask: item 0's driver question, and item 1's lag question with `--enable-ping` added to
Antigravity's server entry (check its rewritten config first). Not a release gate.

### Phase 12, item 1: pages of folded messages (2026-12-05)

Build b0e8310fef0cceab (front-end and service the same build, checked with `server_info`),
`schema_version` 7. One new chat per question; the client listed the tools it called.

**Q1** *"What changed on this PC in the last month?"* **15 calls**: the skill, ToolSearch, four
30-day group queries (System, System, Application, Setup), `startup_items`, `disk_net_activity`,
then `messages_of` on MsiInstaller 11707 (max 50), Service Control Manager 7045 (max 50),
WindowsUpdateClient 19 (max 50), UserPnp 20003 (max 10), Application Error 1000 (max 20),
MsiInstaller 11707 again with the cursor, and MsiInstaller 11724 (max 10).
- Fourth round (before item 1): four groups cut at 30 (387, 276, 130, 91).
- Now: WindowsUpdateClient 19 read whole in one page, naming a loop it could not see before (178
  of 279 installs are Windows App Runtime); SCM 7045 in one page with "73 of 130" stated, the
  cursor not followed because the pattern was clear; MsiInstaller 11707 in two pages, **the first
  client use of `next_cursor`**. Every cut stated ("73 of 130", "15 of 82 app crashes", "none of
  the 784 error reports").
- A reading slip, for the skill: SCM 7045 ("a service was installed") read as "a driver loaded
  about 13 times". The data was right.

**Q2** *"How often has the Hyper-V virtual switch been creating and deleting network adapters?"*
**6 calls**: the skill, ToolSearch, a 24-hour provider query, a 30-day event-id query, one
`messages_of` on VmSwitch 67 (fold false, max 50), and `history metric=processes name=wsl.exe`.
Answered from the counts (about 1 100 cycles, all on the WSL switch, creates matching deletes),
"I read the 35 most recent of the 1,100"; no cursor followed, as the question did not need it.

### Phase 12, item 2: uptime and the kind of power-on (2026-12-05)

Build ee515291d08ab7b0 (front-end and service the same build). Before the question the owner put
the PC to sleep for about 20-25 s.

**Q** *"My PC sleeps a lot and I rarely restart it. How long has it actually been running, when
did it last come on, and when did it last start from off?"* **3 calls** (the skill, ToolSearch,
`system_snapshot`). **Right on every figure:** last start from off at 1:41 PM (a full start,
which resets uptime), last came on at 2:16 PM (a wake from sleep), uptime 37 min 2 s, running
36 min 45 s. It noticed the full start "doesn't fit 'I rarely restart it'", said a Shut down with
Fast Startup would not have reset uptime, gave possible causes as examples, and offered to check
the event log. (The owner had done a full shutdown with power removed, FINDINGS 2n.)

### Phase 12, item 3: account names and addresses masked (2026-12-05)

Build 4cb613923c3566b5. The first `server_info` showed the service still on the previous build
(`version_mismatch`); after an elevated `--install-service` both reported 4cb613923c3566b5. The
other questions read the logs in the front-end, so the mismatch did not affect them. The names
the answers held are not repeated here.

- *"Over the last 30 days, what DCOM 10016 permission errors did my PC log, and for which
  user?"* 168 events; the account shown as `<PC>\*`, with the client saying the event log hides
  the name and giving the kept RID as the only clue. It showed the computer name (accepted limit
  A5, to revisit in Phase 13).
- *"Has Windows had trouble syncing the clock in the last 30 days? Which time servers did it
  try?"* One DNS failure; it named `time.windows.com` (a host name, accepted limit B4) and no
  address. A direct read of the same events shows `0.0.0.0:123->*.*.*.*:123`, and all 37
  messages now fold into one row.
- *"What crash reports (event 1001) were logged in the last 30 days, and which files did they
  mention?"* 794 entries read through the pages; paths under the profile given as "your Temp
  folder", no account name, address or e-mail.
- The client did not list its tools for these three.

### Phase 12, item 4: no "?" around dates (2026-12-05)

Build e810c1d898a71c48 (front-end and service the same build, checked first).

**Q** *"When did my PC last start up or wake, and have there been any unexpected shutdowns in the
last 30 days? Quote the exact times from the event log, and list the tools you called."* Tools:
the skill, ToolSearch, `system_snapshot`, `recent_events` (8 event ids, 30 days). **Every quoted
date clean:** Kernel-General 12 "2026-12-05T18:41:25.500000000Z", Power-Troubleshooter 1 "Wake
Time: 2026-12-05T19:16:44.397342200Z", EventLog 6008 "at 10:36:14 AM on 11/29/2026" (before:
`?2026?-?12?-?05T...`). The answer agreed with item 2 and FINDINGS 2n: the last wake at 2:16:44
PM from the power button, the last full start at 1:41:25 PM, one unexpected shutdown on 29 Nov.

**Antigravity, Phase 12:** not run (quota until 2026-12-10). Owed with Phases 10 and 11's checks
and the iCUE re-ask. Not a release gate.

### Phase 12a, item 1: this PC's name masked (2026-12-06)

Build c78a3c3d1c505920 (front-end and service the same build, checked first; the build_id is the
one generated into `build\release`). A new chat.

**Q** *"First call server_info and tell me the server's build_id and the service's state and
build_id. Then: who or what restarted or shut down my PC in the last 30 days, and from which
account? At the end, list every tool you called."* Tools: ToolSearch, the skill, `server_info`,
`recent_events` three times (8 event ids over 30 days; `messages_of` User32 1074; `messages_of`
Kernel-Power 109). **No form of the computer name anywhere in the answer** (before: "restart of
computer <PC> on behalf of user <PC>\*" and "TrustedInstaller.exe (<PC>)"). 14 restarts and
shutdowns with their times: Windows Update (MoUsoCoreWorker) and servicing (TrustedInstaller) under
SYSTEM, the Start menu under "a signed-in user (name hidden)", three with no initiator, and the
unexpected shutdown of Nov 29 with Kernel-Power 41. The client read `*\*` as a local account it
could not name, did not try to recover it, and read `log_reach` to say the 30 days were covered.

Answer sizes, the same build alone (`build\p12a-m5-sizes.mjs --single`; before = after + 11 per
mask, the name being 12 characters): default 1 051 (1 mask), 30 days by id 2 112 (5), DCOM 10016
`messages_of` 3 443 at 5 rows (3) and 9 483 at 50 (13), User32 1074 2 101 (10), CertEnroll 87 4 532
at 5 (5) and 9 360 at 50 (11). Every answer A5 touches is shorter; none near the 11 189 worst case.

### Phase 12a, item 2: profile folders masked in paths (2026-12-06)

Build 791d654bf5bfe149 (front-end and service the same build, checked first). A new chat.

**Q** *"First call server_info and tell me the version and build_id. Then: which programs start
when I sign in, and where are they installed? Show me the exact paths. At the end, list every tool
you called."* Tools: ToolSearch, `server_info`, `startup_items` twice (with tasks: the first 50 of
85; then 100 rows, turned on only). 20 Task Manager entries and the non-Windows tasks with their
paths; every path in the profile folder read `C:\Users\*\AppData\...` (OneDrive, Discord, Gemini,
Google Updater, the OneDrive task). **No account name, no PC name and no SID anywhere in the
answer.** With no skill line about it yet, the client said on its own that the tool hides the
user folder's name as `*`, and did not try to recover it. It still told the programs apart and
named their makers, and pointed to Task Manager and Task Scheduler for the change.

Answer sizes, old and new build side by side (`build\p12a-m11-sizes.mjs`, `-m12-pdfields.mjs`):
`startup_items` with tasks, arguments and versions 53 542 to 53 425; default 14 196 to 14 180;
`services_overview` and `wmi_activity` within a few characters (live data); `process_detail` on
the 31 programs in the profile folder 124 characters shorter in total, 256 with the command line.
No answer longer; cost within one tick of the 15.6 ms clock.

### Phase 12a, item 4: a rare device error in a month, without the skill (2026-12-06)

Build 55ee5b7aeefb08e6 (front-end and service the same build). **The winperf-diagnostics skill
switched off** (Settings, Plugins) for this chat, so the client had only the tool descriptions and
the server instructions; switched on again afterwards. A new chat.

**Q** *"First call server_info and tell me the build_id. Then: has my graphics driver or my network
adapter had any problems this month? At the end, list every tool you called with the arguments you
gave each."* Tools: ToolSearch, `server_info`, `recent_events` with `minutes_back` 43200, `severity`
error, `top_n` 50 (rule 8's route: the 30-day error read, and `top_n` raised), then `recent_events`
at warning with six event ids it chose itself (4101, 27, 153, 13, 14, 32) on System for 30 days.
**Found both device groups:** the NVIDIA driver's `nvlddmkm` 153 ×4 (Nov 13 to 19) and the
Ethernet adapter's `rt640x64` 2 ×2 (Nov 29, 10:33), and answered "this month" as asked: nothing
since December 1. It set the adapter errors beside the unexpected shutdown three minutes later and
said the log does not show the adapter caused it; it said which checks covered 30 days at error and
which covered only chosen warning ids. Before item 4 the same client could not ask for more than
24 hours without ids, and in 24 hours neither group shows (M13).

Sizes (`build\p12a-m14-sizes.mjs`): `recent_events`' description 1 890 to 2 228 characters (+338;
`history` 4 152, `process_detail` 3 585 and `disk_net_activity` 3 375 stay the longest); the whole
`tools/list` 143 779 to 144 151 (+372); the prompt 4 416 to 4 725. The 30-day error answer 8 228
characters at `top_n` 20 (the device groups 16th and 20th of 29), 11 505 at 50 (all 29), 1 002 with
the two providers; warning still clamped to 24 hours and reported.

### Phase 12a, item 5, and what is owed (2026-12-07)

Item 5 changed no tool answer (the service's log, logged inputs and the installer's output), so no
client re-check; its oracle is M16 (STATUS.md). Owed after 2026-12-10, not a release gate:
Antigravity's checks of Phases 10 to 12a (the masks of items 1 and 2 in its answers, and the
30-day error route of item 4 without the skill, since Antigravity may not load skills), and the
iCUE re-ask.

### Phase 13: the installer, on the owner's PC and on a second laptop (2026-12-09 to 2026-12-11)

No tool's answer changed in Phase 13 except one field added to `server_info`, so there was no
cold re-check of the tools. What was checked is how each app meets an installed program. The
laptop: Windows 11 Home, Smart App Control on, a standard account, Claude desktop from
claude.ai (its file is in `%APPDATA%\Claude`), Antigravity. Details:
`docs/PHASE13_SUMMARY.md` and `build\p13-laptop-rc2-result.md`.

- **Claude desktop, registered by the installer:** started after the install, it answered "Use
  winperf to show what is using my PC right now." from the tools, with the front-end alone and
  through the service (`history` with `via_service` true from a standard account).
- **Claude desktop loaded the winperf-diagnostics skill on the laptop** and, on a front-end-only
  install, called `history`, which failed: "history needs the winperf-mcp service, which is not
  available here (absent); docs/BUILDING.md, "The service"". Its answer was still right and said
  the last hour could not be seen. The message's wording is a Phase 14 item; the skill's route is
  its owner's.
- **Claude desktop offers "Remove server"** for an entry whose command cannot start (seen twice,
  with an entry pointed at a file that does not exist). The installer's kept-entry text names it
  first.
- **Claude desktop rewrites its own configuration file** when it starts and stops (seen in the
  bundle test). The installer therefore refuses to edit while the app is running.
- **Antigravity, fresh install: its `mcp_config.json` is 0 bytes.** 0.13.0 treats an empty file
  as an empty configuration. Registered by the installer, Antigravity started with no error and
  listed winperf with 14 tools; after uninstall the file holds `{}` and Antigravity starts
  normally with an empty list.
- **Antigravity's list of MCP servers** (in its plugins settings on the laptop's version) offers
  restart, disable and delete for each server. Not tested: that Delete removes an entry whose
  command was changed.
- **A `.mcpb` bundle in Claude desktop** (the owner's PC and the laptop; DISTRIBUTION_NOTES
  section H): dragging it onto the Extensions page installs it; double-clicking does not; the
  install page lists the manifest's tools and says the extension is not verified by Anthropic,
  signed program or not. Not shipped.
- **The OpenAI desktop app** did not connect (the owner's test, 2026-12-07: "Startup failed
  after 66ms"; DISTRIBUTION_NOTES). The installer does not edit it and says so on its apps screen.
- **Still owed:** Antigravity's checks of Phases 10 to 12a and the iCUE re-ask (below).

### 0.14.1: `messages_of` and a client that sends defaults; the look on the owner's PC (2026-12-15)

**What was seen on which install.** Both PCs ran Claude desktop 19.9903.1 on 2026-12-15: the
owner's PC the Microsoft Store package (19.9903.1.0), the test laptop Claude's own installer
(not from the Store). On both, Claude desktop keeps its logs under `%LOCALAPPDATA%\Claude\logs`;
`mcp-server-winperf.log` there holds this program's own log lines and no raw request (on the
owner's PC inferred from an equal count of lines, 97 and 97; on the laptop searched twice).

- **The laptop, 2026-12-14 (0.14.0, the gate):** the app's window showed a `recent_events`
  call with three inputs (minutes back 60, severity info, `messages_of`); the program's line
  for that call had seven: `minutes_back=60 severity="info" logs=[..] top_n=20
  messages_of={..} max_messages=5 fold=true`, in the order of the input schema. Four inputs
  were added after the assistant's request, the visible ones at the schema's defaults. Refused,
  three calls of three. What `logs` held is inferred (the default), not read.
- **The owner's PC, 2026-12-04 to 2026-12-15 (0.13.0 installed):** 97 `messages_of` calls in
  the program's log, none with `logs`, `top_n` or any other input at its default; the inputs
  in alphabetical order. All answered. The "before" of this look: two questions on
  2026-12-15, 16:02 to 16:04 UTC, fifteen `messages_of` calls, for example
  `max_messages=50 messages_of={..} minutes_back=43200 severity="info"`.
- Why the two differ is not established. Not the app's version.

**The look, before the merge** (branch `fix/messages-of-defaults` at bd502a9, release build
`4916746206a440e8`; a copy of the build started by the `winperf` entry with `--no-service
--log-level debug` and its own log file; the installed 0.13.0 and the service not touched; the
configuration file put back from a backup with an equal SHA-256, and `server_info` then gave
0.13.0 with the service running). One new chat, 17:05 UTC:

**Q** *"First call server_info and tell me the server's version, its build_id and the
service's state. Then list each message of the Service Control Manager event 7045 in the
System log from the last 30 days."* Calls, from the test copy's log: `server_info`, then
`recent_events` four times (`fold=false max_messages=50 messages_of={..} minutes_back=43200
severity="info"`, three of them with the cursor of the page before). No `logs` in any. The
answer: version 0.14.0, the build id above, not through the service; 110 events listed, as in
the "before".

- **The debug line works in a real client:** after each of the four call lines,
  `DEBUG call arguments of recent_events: messages_of={event_id=7045 log="System"
  provider="Service Control Manager"}`. The keys inside `messages_of` arrive in alphabetical
  order too.
- **A call without `logs` is answered as before.**
- **Not shown here, and not claimed:** that a call with `logs` beside `messages_of` is
  answered in a real client. This PC's Claude desktop sends none. In CI the test
  `all_defaults` sends the laptop's shape; in a real client it is the release candidate's
  session on the laptop, with `--log-level debug` added to the laptop's entry.
- The assistant said "server_info has no service-state field" for the copy started with
  `--no-service`. That is as built: `service` is absent from `server_info` with that option
  (its output schema says so). A bundle will start the program the same way, so the bundle's
  design has to say what its user reads there.

### 0.14.1: a look on the owner's PC with the program started as a bundle (2026-12-16)

Not a test of an installed bundle: the signed program of `v0.14.1-rc1`, taken out of that
candidate's bundle (SHA-256 checked, signature valid), started with `--stdio --bundle` from
an entry changed by hand, in Claude desktop (the Microsoft Store package) and in Antigravity.
Each settings file was copied first and put back, its SHA-256 the same. The installed
0.13.0 and its service were not touched. `--bundle` keeps no log: the record is the window.

- **Both apps:** `server_info` with `process.from_bundle` true, `process.uses_service` false
  and no `service` object; fourteen tools, no `network_latency`; `history`'s sentence for a
  bundle, word for word; the question for each message of event 7045 answered (that the
  calls were `messages_of` is inferred from the answers).
- **Claude desktop, with 0.14.0's skill:** it had read `server_info` one turn earlier and
  still called `history`, four calls in one batch, all refused. Its answer said this copy
  "is installed without" the service and gave the installer as the step, on a PC where an
  installed copy's service was running. 0.14.0's skill keyed its rule on `service.state`
  and said nothing of a missing `service` object.
- **What changed for it:** the skill's bundle bullet (0.14.1): this copy has no history; a
  `history` call that went out in the first batch is refused as expected and not repeated;
  no statement that no service is installed.
- **The look repeated with the amended bullet,** the question asked first in a new chat:
  `server_info` and four `history` calls went out in one batch, the four refused at once.
  The answer: "this copy has no background service and so no recorded history", and the
  installer as the step for the future. A later turn in that chat was not tried there.
- **What it could not show:** `service.registered` and `service.windows_state` (not read
  under `--bundle`, nor while the PC's service runs), and anything about the `messages_of`
  fix (this install sent no defaults).

### 0.14.1: the release candidate on the test laptop (2026-12-16 and 17)

The files of `v0.14.1-rc2`, from the draft. Windows 11 Home, Smart App Control on, a standard
account; Claude desktop from Claude's own installer, and Antigravity. Claude desktop's
version was not written down at the session: it read 19.9903.1 on 2026-12-15 and 19.28495.1
on 2026-12-17.

- **`messages_of` and the added inputs: not seen again.** With `--log-level debug` added to
  the entry by hand, 0.14.1's debug lines show four `messages_of` calls with no `logs`
  beside them; the ordinary lines show `minutes_back`, `severity`, `messages_of` and
  `max_messages`. On the published 0.14.0, an hour earlier, three `messages_of` lines had
  no `logs` either. On 2026-12-14 the same install's calls had seven inputs, `logs` and
  `top_n` among them, and were refused three times of three. So the install stopped adding
  them between those days; an update of the app may be why, and that is not established.
  A call with `logs` beside `messages_of` has still not been seen answered in a real
  client; the test `all_defaults` sends that shape.
- **A direct question made no winperf call.** "List each message of the Service Control
  Manager event 7045 in the System log from the last 30 days.": three times of three,
  Claude desktop wrote and ran its own PowerShell instead.
- **The bundle installed in Claude desktop** (no skill in the account): by dragging the
  file onto the Extensions page, or through that page's Advanced settings; a double-click
  opened Windows' "select which app" dialog. The page showed the name, version 0.14.1 and
  fourteen tool names (for `history` only its name), and the app's warning for every
  extension. Installed, it ran from `Claude Extensions\local.mcpb.racerx64.winperf-mcp`
  under the account's `AppData\Roaming\Claude` with `--stdio --bundle`; the program there
  had the signed program's SHA-256. Ten minutes ago: four `history` calls refused with the
  bundle's sentence; a later turn in the same chat made no call. Removed with Uninstall;
  no file named winperf was left under Claude's folder.
- **After a restart, with the service installed, from the standard account:** Windows
  reported the service stopped (exit code 1077), and `server_info` said `"state":"absent"`,
  `"registered":true`, `"windows_state":"stopped"`. With 0.14.1's skill the assistant said
  the history "comes from winperf's background service, which is installed but hadn't
  started yet after the restart", and did not say to run the installer. About five minutes
  later the service ran and `history` answered.
- **A bundle and an install at once:** Claude desktop listed "winperf-mcp" (the bundle) and
  "winperf" (the installer's entry), with no message. The first question went to "winperf".
  Asked for both, the assistant showed two `server_info` answers and told them apart by
  `from_bundle`. For the past, "winperf"'s `history` was refused four times (no service was
  installed at that step); in a later turn the assistant said "That copy has no history on
  this PC. I'll try the second winperf install". Asked to quote the skill's bundle bullet,
  it gave 0.14.1's text whole.
- **Antigravity** answered its question after the update.

### 0.14.1: the gate, and a visit, on the test laptop (2026-12-17)

The files of the final tag `v0.14.1`, from the draft, before publication. Claude desktop
updated itself on this day: it read 19.28495.1 in the morning and 19.39161.0 after the
gate. No About window was read during the gate; by the owner's recollection it ran under
19.28495.1 and the app updated at the gate's one restart, after the uninstall.

- **The gate:** five files with their checks; the final setup over the release candidate's
  install, with the service: `INSTALLED`, both apps "already set up. Nothing to do.", and
  the installed program then had the final signed program's SHA-256 (the build id is the
  same for the candidate and the release: they are built from the same program source and
  differ in their signatures). The final skill's zip in place of the candidate's. A
  question answered in Claude desktop and in Antigravity (2.40.1, read after the gate).
  Removal, the laptop clean.
- **A bundle of the same name and version over an installed one: not installed.** With the
  candidate's bundle installed, dragging the final file onto the Extensions page, and onto
  its Advanced settings, opened the page of the extension already installed; nothing
  offered to install, update or replace. A higher version was not tried.
- **No `messages_of` call was made** by the slow-PC question with the final skill (18
  winperf calls, one of them an ordinary listing of events).
- **The visit, 15:24 to 15:36 local, Claude desktop 19.39161.0 read first and last:** the
  final bundle from the gate's downloads, its SHA-256 checked, dragged onto the Extensions
  page with no winperf extension installed. The page: the name, a one-line description
  under it (the manifest's), Install, the app's warning in the same words as on
  2026-12-16, "All requirements met", the tools. Installed; a question answered;
  `server_info` with `from_bundle` true, `uses_service` false and no `service` object; the
  program inside the installed bundle had the final signed program's SHA-256, a valid
  signature and the publisher's name. Uninstall left nothing in Claude's extensions folder.

## Claude desktop

**Where the config is.** In the app: **Settings → Desktop app → Extensions → Local MCP
servers → Edit config** (that screen also shows each server's state, its command line and
a **View logs** button). The account-level Settings → Plugins → Connectors list is for
remote servers (a URL) and cannot add a stdio server.

The file depends on how Claude was installed:

- Installer from claude.ai: `%APPDATA%\Claude\claude_desktop_config.json` (as documented
  on modelcontextprotocol.io).
- **Microsoft Store (the owner's machine):** `%LOCALAPPDATA%\Claude-Data\claude_pzs8sxrjxfjjc\claude_desktop_config.json`.
  `%APPDATA%\Claude` does not exist, and `%LOCALAPPDATA%\Packages\Claude_pzs8sxrjxfjjc\LocalCache\Roaming\Claude`
  holds only a marker file: the data has moved. **Edit config** opens Explorer on the
  right folder, whatever the install.

The file is shared with the app's own state (preferences, folder grants): add an
`mcpServers` key, do not replace the file. Back it up first, and check it parses before
starting Claude:

```
Get-Content "$env:LOCALAPPDATA\Claude-Data\claude_pzs8sxrjxfjjc\claude_desktop_config.json" -Raw | ConvertFrom-Json | Select-Object -ExpandProperty mcpServers | ConvertTo-Json -Depth 5
```

```json
"mcpServers": {
  "winperf": {
    "command": "C:\\Users\\<user>\\AppData\\Local\\winperf-mcp\\winperf-mcp.exe",
    "args": ["--stdio", "--log-level", "debug",
             "--log-file", "C:\\Users\\<user>\\AppData\\Local\\winperf-mcp\\claude.log"]
  }
}
```

**Restart means quit.** Claude reads the file only when it starts, and closing its window
or "restarting" it leaves the processes running (on the owner's machine they had been
running for two days). Quit from the tray icon, check that
`Get-Process -Name "claude*"` prints nothing, then start it.

**The repository's `.mcp.json` (Phase 5 observation).** On 2026-11-28 the debug build
failed with LNK1168 (`build\debug\winperf-mcp.exe` in use); quitting Claude desktop freed
it, and its "winperf stopped running" notice appeared. The repository's `.mcp.json` (kept
for VS Code since Phase 1) runs `build/debug/winperf-mcp.exe`, and a Claude desktop session
with this folder attached most likely started the server from it. Not confirmed from the
process list. Until it is: quit Claude desktop (or detach the folder) before building, or
check with `Get-Process winperf-mcp | Select-Object Id, Path`.

**Two servers.** Claude starts the server twice: once for the app (`clientInfo`
`claude-ai 0.1.0`) and once for its agent mode (`local-agent-mode-winperf 1.0.0`). Every
tool call seen so far, from the chat window and from cloud sessions linked to the PC,
went to the agent-mode copy; the app's copy only listed the tools. Both write the
configured log file; every line carries the pid since 2026-11-27.

**Measured (2026-11-27, debug copy, `--test-slow-ms 600000`).** Asked once for
`server_info` from a new chat:

- After about 140 s (the model's own words) the tool call showed **"Failed"**, the model
  said the request had timed out and, `server_info` being read-only, **retried once**; the
  retry failed the same way. The message then suggested the PC might be asleep or the
  server hung: what a user sees from a slow tool.
- Server log: the first call slept 18:50:15 → 19:00:15. On waking, 328 bytes were waiting
  in the pipe: the retry and one `notifications/cancelled`. The retry was read and slept
  until 19:10:15; then two `notifications/cancelled` (117 bytes each) were read, one per
  call. Both replies were written after the client had given up; nothing broke.
- So the timeout is about 140 s per call, the client cancels each call it abandons, and
  a timed-out call keeps the (one-at-a-time) server busy, delaying the retry behind it
  (Issue #5). Our longest call is about 10 s, far inside the limit.

The arrival time of each message is not logged (the server reads one at a time), so the
140 s is the client's figure, not a server measurement.

## Antigravity

Version 2.36.0. Config file: `%USERPROFILE%\.gemini\config\mcp_config.json` (global; a
workspace can also have `.agents\mcp_config.json`). In the app: **Settings →
Customizations → Installed MCP Servers**. Antigravity rewrites the file itself (keys
sorted, `"disabled": false` added, and on one occasion our `--log-level debug` argument
gone), so check it before editing and replace the whole entry rather than single lines.

```json
{
  "mcpServers": {
    "winperf": {
      "command": "C:\\Users\\<user>\\AppData\\Local\\winperf-mcp\\winperf-mcp.exe",
      "args": ["--stdio", "--log-level", "debug",
               "--log-file", "C:\\Users\\<user>\\AppData\\Local\\winperf-mcp\\antigravity.log"],
      "disabled": false
    }
  }
}
```

It starts one server (unlike Claude's two), speaks the modern protocol, and asks for
approval the first time each tool is used.

Documented: `timeoutSeconds` (default 180 s per tool call, 300 s to connect and list
tools; a positive value replaces both, a negative one turns them off); `disabled`,
`enabledTools` / `disabledTools`, `env`, `cwd`. We leave `timeoutSeconds` unset so the
measurement shows the default.

**Measured (2026-11-27, debug copy).**

- Timeout, `--test-slow-ms 240000`: `server_info` reached the server at 22:29:23 UTC. At
  22:30:33 Antigravity started a *second* server and cancelled the first call ("Tool
  execution was canceled", with a server restart notice); our guess, not confirmed, is
  that it reacts to its own rewrite of the config file just after an edit. The model
  retried on the new server at 22:30:35, and Antigravity gave up with **"MCP tool call to
  server "winperf" timed out after 3m0s: context deadline exceeded"**. The server, waking
  at 22:34:35, found the `notifications/cancelled` (115 bytes) waiting. The first server
  woke at 22:33:23, found its client gone and exited cleanly (`shutting down (i/o error)`).
- Parallel, `--test-slow-ms 20000`, prompt *"Call the winperf server_info tool and the
  winperf system_snapshot tool at the same time."*: `server_info` 22:36:44.9 → reply
  22:37:04.9, no input waiting; `system_snapshot` arrived 22:37:14.6. Sequential, though
  the model's answer said "in parallel".
- An earlier 600 s attempt was cut short when the server was restarted after 7 minutes;
  it gave no result.

Sources: antigravity.google/docs/mcp (read 2026-11-27).

## ChatGPT desktop

Not tested in Phase 3 (DESIGN.md §6 lists its shared config, `~/.codex/config.toml`). Phase 13:
the OpenAI app on the owner's PC did not connect ("Startup failed after 66ms", 2026-12-07,
DISTRIBUTION_NOTES); the installer does not set it up.
