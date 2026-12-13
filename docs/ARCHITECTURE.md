# winperf-mcp — Technical Architecture

A guided tour of what this project is, how it works, and why it is built the way it is.
Written 2026-11-26, part-way through Phase 2. Sections marked **(planned)** describe
design that is locked but not yet built; everything else exists in the repository today.

For the decisions themselves see `DESIGN.md`; for exact message formats see
`docs/PROTOCOL_NOTES.md`; for Windows API details see `docs/COLLECTOR_NOTES.md`.

---

## 1. What it is

`winperf-mcp.exe` is a small native Windows program that lets an AI assistant measure
what your PC is doing. The assistant asks a narrow question ("which process is working
one core hardest over the next three seconds?") and gets back a compact, structured
answer it can reason about.

It is read-only. It cannot run commands, kill processes or change settings. It only
measures.

## 2. The problem it solves

Task Manager says a process is using 4% CPU. That sounds like nothing. On a 24-thread
processor, 4% is one thread running flat out: one core pinned at 100%, generating heat,
keeping the fans up and blocking the CPU from dropping into its low-power states.

This is the project's signature case, and it has a test. `tests/spinner/spinner.c` is a
tiny program that does nothing but burn one thread. Measured on the owner's machine:

| Figure | Reading | Meaning |
|---|---|---|
| `cpu_pct_total` | 4.104 | share of all 24 logical processors — looks harmless |
| `cpu_pct_of_one_core` | 98.49 | share of a single processor — the real story |

Every process report carries both numbers, plus `hottest_thread_pct`, so the low-total,
one-core-saturated process cannot hide.

The same idea runs through the rest of the design: report the figure that reveals the
problem, label exactly what it means, and keep the answer short enough that an AI can
read many of them without drowning.

## 3. MCP in a minute

The Model Context Protocol is a standard way for an AI client (Claude desktop,
Antigravity, ChatGPT desktop, VS Code) to use external tools.

- The **client** starts our program and talks to it over its standard input and output.
- Messages are **JSON-RPC**: one JSON object per line. A request has an `id` and a
  `method`; the reply carries the same `id`.
- The client asks `tools/list` to learn what tools exist. Each tool has a name, a
  description and a schema for its inputs.
- When the AI decides a tool would help, the client sends `tools/call` with the tool's
  name and arguments. Our reply is the tool's result.

That is the whole contract. The AI never sees our code; it sees tool descriptions and
results. Good descriptions and compact results are therefore part of the engineering.

## 4. The big picture

```
   You ──► AI client (Claude desktop, Antigravity, VS Code, ...)
                │  starts the exe; one JSON message per line on stdin/stdout
                ▼
        ┌──────────────────────── winperf-mcp.exe ────────────────────────┐
        │                                                                 │
        │  src/mcp     Protocol   split bytes into messages, validate,    │
        │                         route, write replies                    │
        │      │                                                          │
        │      ▼                                                          │
        │  src/tools   Tools      check arguments, apply limits, build    │
        │                         the JSON answer                         │
        │      │                                                          │
        │      ▼                                                          │
        │  src/core    Collectors read Windows, compute rates             │
        │                                                                 │
        │  src/cli     --dump developer mode: runs one collector and      │
        │              prints its JSON, no MCP (section 10)               │
        │                                                                 │
        └────────────────────────────────┬────────────────────────────────┘
                                         │ Win32 / NT APIs (read-only)
                                         ▼
                                      Windows
```

Each layer only knows about the one below it. The collectors have no idea MCP exists;
the protocol layer has no idea what a process is. That separation is the most important
structural rule in the code base, for three reasons:

1. **Testing.** The protocol can be tested with no Windows, and the arithmetic with no
   real processes.
2. **Replaceability.** If hand-maintaining the protocol ever becomes a burden, the
   protocol layer can be swapped for an official SDK without touching a collector.
3. **Reuse.** The Phase 6 service uses the same collectors and tool handlers with no MCP in it at all: the pipe carries tool calls, not MCP messages.

## 5. Life of one request

Here is what happens when the AI calls a tool, using the one tool exposed today.

**1. The client writes one line to our stdin:**

```json
{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"server_info","arguments":{}}}
```

**2. Framing** (`src/mcp/framing.c`). Bytes arrive in arbitrary chunks: half a message,
or three at once. The framer buffers them and hands back exactly one complete line. A
line over 1 MiB is thrown away up to its newline and answered with an error; the server
keeps running.

**3. A fresh arena** (`src/core/arena.c`). Every request gets its own memory pool with a
32 MiB cap. Everything allocated while handling the request comes from it and is
released in one call at the end. See section 9.

**4. Parse and validate** (`src/mcp/server.c`). The line is parsed as JSON. Then it is
checked: is it an object, is `jsonrpc` "2.0", is the `id` a string or integer, is the
method a string? Each failure has a defined JSON-RPC error code. Notifications
(messages with no `id`) never get a reply, as the standard requires.

**5. Route.** The method name selects a handler. `tools/call` looks the tool up in the
registry (`src/tools/all_tools.c`).

**6. The tool runs** (`src/tools/server_info.c`). It checks its arguments, gathers its
data and builds a result inside the standard envelope (section 10).

**7. Reply.** The result is serialised to one compact line and written to stdout in a
single write, so a reply can never be split or interleaved:

```json
{"jsonrpc":"2.0","id":7,"result":{"content":[{"type":"text","text":"{…}"}],"structuredContent":{…},"isError":false}}
```

The result appears twice on purpose: `structuredContent` for clients that read typed
data, and the same JSON as text for clients that only read text.

**8. The arena is freed** and the server waits for the next line.

When the client closes our stdin, the loop ends and the process exits.

## 6. The protocol layer

### One rule above all: stdout is sacred

The client reads our stdout as a stream of JSON messages. A single stray character —
a debug print, a Windows `\r\n` — corrupts it. So:

- Exactly one function in the whole program writes to stdout
  (`platform_write_stdout`).
- stdout is switched to binary mode at startup so Windows cannot rewrite line endings.
- All diagnostics go to stderr and an optional log file.
- A lint test (run by `ctest`) fails if any source file other than the platform layer
  (`platform_win.c`) mentions `stdout`, or if any file calls `printf`.
- An end-to-end test starts the real exe and asserts every output line is valid JSON-RPC.

### Two generations of MCP, one server

MCP changed fundamentally in its 2026-07-28 revision, and clients in the wild are split:

| | Legacy (2025-11-25 and earlier) | Modern (2026-07-28) |
|---|---|---|
| Opening | `initialize` handshake, then requests | no handshake |
| Version | negotiated once, remembered | carried in every request's `_meta` |
| Discovery | part of `initialize` | `server/discover` |
| Server state | per connection | none |

The server is **dual-era**: it decides per message. A request carrying the modern
`_meta` version field is served statelessly; an `initialize` switches on the legacy
behaviour for clients that need it. Observed: MCP Inspector and Claude desktop use the
legacy handshake; VS Code's agent host and Antigravity use the modern form. All work
against the same exe (`docs/CLIENTS.md`).

### Failing politely

Malformed JSON, a missing field, an unknown method, an oversized message, even running
out of memory mid-request: each produces a proper JSON-RPC error reply and the server
carries on. The protocol layer is exercised by a fuzzer (`tests/fuzz/`) that feeds it
hundreds of thousands of mutated messages under AddressSanitizer.

There is also a distinction the AI benefits from:

- **Protocol errors** (unknown tool, malformed call) are JSON-RPC errors.
- **Tool errors** (a PID that no longer exists, a bad argument value) are normal results
  with `isError: true` and a plain explanation, so the model can read it and correct
  itself.

## 7. How measuring works

Most performance figures are rates: CPU per second, bytes per second, context switches
per second. Windows does not report rates. It reports running totals since each process
started. So every rate-based collector follows the same pattern:

```
   snapshot A ──── wait window_seconds ──── snapshot B
        └────────────── delta = B − A ──────────────┘
                     rate = delta ÷ measured window
```

### The snapshot

One call, `NtQuerySystemInformation(SystemProcessInformation)`, returns every process
and every thread on the machine in a single buffer: CPU time used, memory, handles, I/O
bytes, context switches. On the owner's machine that is about 470 processes in one
system call, and it works without elevation because no process is opened.

This is the main reason the tool can be light. Opening each process individually would
mean hundreds of calls and would fail for protected ones.

### The delta, and why identity matters

Subtracting two snapshots sounds trivial. The care is in deciding what to subtract from
what:

- **PIDs are reused.** If a process exits and Windows gives its PID to a new one inside
  the window, subtracting the old totals from the new process produces nonsense. A
  process is therefore identified by **PID + creation time**, never PID alone. Threads
  likewise.
- **Processes come and go.** One that started mid-window has its whole life inside the
  window (`started`). One that exited is listed separately. One that cannot be matched
  gets no rate at all (`no_baseline`) rather than a made-up number.
- **Counters can wrap or go backwards.** That is detected and flagged, not silently
  turned into a huge number.

### Two clocks

- **`QueryPerformanceCounter`** is a steady stopwatch that never jumps. It times the
  window. Rates are divided by the *measured* length, reported as `window_ms_actual`,
  because a sleep of 3000 ms never lasts exactly 3000 ms.
- **Wall-clock time** is used only to compare against process creation times, which are
  recorded on that clock.

### Split in two, on purpose

Every collector is two files:

| File | Does | Tested by |
|---|---|---|
| `proc_snapshot_win.c` | reads Windows into plain structs | running on real Windows |
| `proc_delta.c` | pure arithmetic on two snapshots | unit tests with hand-made snapshots |

The pure half never calls Windows, so tests can construct situations that are nearly
impossible to produce on demand: a PID reused mid-window, a zero-length window, a
counter running backwards.

### A bug this caught

The first real run on a 24-thread machine reported a thread at 369,850% CPU. The cause:
Windows' Idle process reports 72 threads, and 24 of them (one per logical processor)
share thread id 0 and creation time 0, so the identity rule matched the wrong pairs.
The fix was to exclude any thread whose identity is not unique and count it in
`threads_without_baseline`. It now has a regression test. This is exactly the class of
surprise the snapshot/delta split and the real-machine verification step exist to find.

### Observer effect

A measuring tool that uses a lot of CPU distorts what it measures. Guardrails:

- The server is single-threaded and takes one sample at a time. During a window it
  sleeps; it does not even read new requests.
- No PowerShell and no WMI at run time: both are slow and spike the CPU.
- Every answer reports `cost_ms`, the server's own CPU time for that call. A 2-second
  process sample currently reads 31 ms. Windows only advances process CPU time at its
  15.6 ms clock tick, so that means somewhere between about 16 and 47 ms.
- The server marks its own process in results so it is never mistaken for a culprit.

## 8. Checking the numbers: the oracle

A measurement tool is only useful if its numbers are right, so they are checked against
an independent source. `tests/oracle/` reads the same quantities through a different
Windows path, the performance-counter system (PDH), from PowerShell through .NET, and
compares. Rates are computed by Windows' own formula for each counter
(`CounterSample.Calculate`); processes are matched by PID through the `ID Process`
counter; the two sampling windows are lined up by their timestamps, and the CPU
comparison is skipped as inconclusive if they differ by more than 100 ms. On 2026-11-26
every steady process (465), the spinner, and the memory and handle counts of every
matched process (477) were within their limits, as were system CPU and memory.

The tolerances in `docs/ORACLE.md` were written down **before** any comparison was run,
so they cannot be quietly tuned to fit the results. PowerShell is used here only as a
test instrument; it is never part of the running server.

## 9. Memory: the arena

C has no garbage collector. Normally every allocation must be individually freed, and
mistakes mean leaks or crashes. This project sidesteps most of that with an **arena**:

- Each request gets one arena.
- Code allocates from it freely and never frees individual pieces.
- When the request ends, one call releases everything.

Two consequences matter for a server that reads untrusted input:

- **No leaks across requests**, by construction.
- **A hard cap** (32 MiB per request). A hostile message cannot make the server consume
  unbounded memory; the allocation fails and the request gets a clean error.

The JSON library (yyjson) is wired to allocate from the same arena.

## 10. Tools and the response envelope

### The envelope

Every tool answer has the same outer shape, so the AI learns it once:

```json
{
  "schema_version": 7,
  "tool": "top_processes",
  "captured_at_utc": "2026-11-26T12:40:03.512Z",
  "window_ms_actual": 3004,
  "elevated": false,
  "via_service": false,
  "cost_ms": 7,
  "clamped": [],
  "degraded": [],
  "truncated": false,
  "data": { }
}
```

| Field | Why it exists |
|---|---|
| `captured_at_utc` | line the answer up with TMOG or an event log entry |
| `window_ms_actual` | the true sampling window |
| `elevated`, `degraded` | say plainly what could not be seen, instead of omitting it silently |
| `clamped` | which inputs were out of range and adjusted |
| `truncated` | the list was cut to the requested size |
| `cost_ms` | what the measurement itself cost |

Units live in field names (`_pct`, `_bytes`, `_ms`, `_per_s`), which is cheaper in
tokens than separate unit metadata and impossible to misread.

### The tool set

| Tool | Answers | Status |
|---|---|---|
| `server_info` | is the connection working; build and protocol details | **built** |
| `system_snapshot` | overall CPU, busiest core, memory and paging, free disk space, power plan; top offenders | **built** (Phase 3) |
| `top_processes` | who is using CPU / one core / memory / I/O / context switches | **built** (Phase 3) |
| `process_detail` | one process: path, version, parents, threads, services, priority; its command line on request | **built** (Phase 3; command line and version Phase 9) |
| `recent_events` | recent event log warnings and errors, grouped | **built** (Phase 3) |
| `cpu_core_activity` | per-core time, interrupts, DPCs, idle states, P/E core class | **built** (Phase 4) |
| `gpu_activity` | GPU use per adapter, engine and process; NVIDIA temperature, fan, power, clocks | **built** (Phase 4) |
| `disk_net_activity` | disk latency, per-process I/O, physical interfaces (wired or Wi-Fi, both link speeds, Wi-Fi signal and band), endpoints without addresses by default | **built** (Phase 4; link facts Phase 9) |
| `startup_items` | what starts with Windows or at sign-in, whether it is on and running; versions on request | **built** (Phase 5; versions Phase 9) |
| `services_overview` | automatic third-party services, with their process's CPU and memory; versions on request | **built** (Phase 5; versions Phase 9) |
| `drive_health` | each disk's identity, temperature, NVMe health log, failure prediction | **built** (Phase 5) |
| `wmi_activity` | who is behind a busy `WmiPrvSE.exe` (partly: failing callers, subscriptions, providers) | **built** (Phase 5) |
| `history` | what happened in the last hour: CPU, I/O, memory, process starts and exits, with gaps | **built** (Phase 6, service only) |
| `trace_capture` | which driver is causing DPC/ISR time | deferred (ROADMAP, 2026-12-03) |

Every numeric input has a default and a hard cap. There is no tool that takes a command,
a script or a free-form query. The only free-text input is a name to match exactly
(`startup_items` `entry`, `recent_events` `providers`), cleaned before it is used.

### Guidance for the model (Phase 5)

The tools return numbers; reading them well is the model's job, and the server helps in
three places, each with its own audience:

- **Server instructions**, sent to every client at connection: a short playbook of common
  misreadings and how to answer (cite the numbers, name the process, say what could not be
  determined, present any fix as the user's step). Capped at 2 048 bytes, since every
  connection pays for it.
- **Tool descriptions**, read when the model considers that tool: a rule about one tool's
  output lives there (for example, `recent_events`: the count inside an event's text is not
  the count in the window).
- **The `diagnose_slow_pc` prompt**, which a person picks from the client's menu (Claude
  desktop: + > Plugins > winperf): the full playbook, every rule, and the user's symptom
  quoted as their words.

All three are server-authored text in `src/tools/playbook.*`, written once and pasted where
they belong; a test checks each rule is where it was placed. The rules came from watching
models answer a real "my PC is slow" scenario (FINDINGS.md).

### Server state

Most of a request lives and dies in its own arena (§9). A few things must outlive it, and
they sit in one struct owned by `main`, the **tool context** (`src/tools/tool_ctx.h`),
handed to every tool call:

- **Open PDH queries.** Opening a performance-counter query costs 100+ ms; doing that per
  call would load the machine being measured. So each query lives in a *slot*, opened on
  first use and kept for the life of the server. A slot has its own small arena; when a
  query fails, the slot is closed, its arena freed, and it is not reopened for 60 s. A test
  reopens a failing slot 5 000 times to prove nothing leaks. There are four slots:
  `system`, `cores`, `gpu` and `disks`, each shared by every tool that needs that set
  (Phase 4). A tool opens all of its slots before its window's first sample, so a first
  call never measures its own setup. On the owner's machine the first `system_snapshot`
  (three slots, DXGI and NVML) costs about 250 ms, and later ones about 46 ms
  (`scripts/cost-run.mjs`, ORACLE.md).
- **The GPU adapter list and vendor library.** The DXGI adapter list is read once, and
  read again when the counters name an adapter it lacks. NVML is loaded from the system
  directory only, and kept open with the same 60 s retry rule. `--gpu-vendor off` never
  loads it. Unloading it when idle was measured in Phase 9 and gives nothing back: the
  library and the ten modules it brings in stay mapped after `nvmlShutdown` and
  `FreeLibrary`, with the same 21 MiB (COLLECTOR_NOTES 31; Issue #31 closed).
- **The collector table** (`collector_ops`): function pointers to every Windows read. The
  real table calls Windows; unit tests pass a fake that returns hand-made snapshots, so
  every tool is tested without Windows.
- **Test hooks**, compiled into debug builds only (`--test-slow-ms`).

The server answers **one request at a time**. Every tool finishes in a few seconds (the
longest window is 10 s), well inside the clients' measured timeouts: about 140 s in
Claude desktop, 180 s in Antigravity. So there are no progress notifications, and a
`notifications/cancelled` is read but not acted on (PROTOCOL_NOTES §9–§10; Issue #5).
Both clients were measured sending calls one at a time anyway.

### Developer mode

`winperf-mcp.exe --dump processes window_ms=3000` runs a collector and prints its JSON
with no MCP involved. It is how each collector is verified before it becomes a tool.
Collectors: `processes`, `system`, `cores`, `events`, `access`, `gpu`, `disknet`,
`drive`, `wmi`, `startup`, `services`, `sampler`, `procevents`, and in Phase 9 `versions`,
`link` and `gpuunload` (TOOLS.md, "Developer mode").

## 11. Safety model

| Risk | Defence |
|---|---|
| The AI is tricked into doing damage | The server cannot change anything. Read-only, no execution tool. |
| Hostile input crashes or exhausts the server | Size caps, per-request memory cap, fuzzing, AddressSanitizer in CI. |
| Text from other software manipulates the AI | Every string from another program (process, service and event text, paths, volume labels) goes through one cleaning function: control characters, bidirectional overrides and every Unicode "format" (invisible) character are replaced, the length capped, and tool descriptions call it data, not instructions. |
| Reading other processes looks like an attack | One fixed, minimal access right per feature (`PROCESS_QUERY_LIMITED_INFORMATION` by default), never memory reads, never a retry with more rights; what is refused is reported in `degraded[]` (DESIGN.md §7). |
| Secrets leak into the conversation | Command lines only on request, for one process, read with the user's own rights (never by the service), ending at the first NUL so never more than Task Manager shows, cut at 1 024 characters and never logged (Phase 9; DESIGN.md §7); environment variables are never read. Startup and service commands give only the program unless arguments are asked for, and then one entry can be asked for alone (Phase 5). Quoted values in WMI queries are masked. |
| Wi-Fi details reveal where the user is, or trigger a location prompt | Four WLAN queries only (radio state, link quality, signal strength, channel), loaded from System32 at run time; the query that carries the network name and the access point address, and that Windows gates behind location consent, is refused in code and banned by the lint. No name or address is read, so none can reach an answer, a log or a dump. Measured with desktop-app location allowed and denied, unelevated and in the service: no prompt (Phase 9). |
| Reading a program's version runs it, or reaches the network | The version resource is read with the file mapped as data: a test DLL whose startup code would leave a marker leaves none. Only files on local fixed drives are opened; a network path, mapped drive or removable media is skipped with a reason (Phase 9). |
| Opening a disk looks like an attack, or changes it | Devices are opened with no access at all, and only requests that need none are sent, checked at compile time (D13). SMART data that needs a read/write handle is not read. |
| The tool distorts what it measures | Single sample at a time, no heavy helpers, `cost_ms` reported. |
| Missing data misleads | `elevated` and `degraded[]` say what could not be seen. |
| Anything that starts a trace | Separate tool, absent unless the server is started with `--enable-trace`. **(planned)** |

## 12. The startup service (Phase 6)

Two things an on-demand tool cannot do:

1. **See the past.** "Why did the fans spin up two minutes ago?" needs something that
   was already watching.
2. **See everything.** Some data needs administrator rights, and nobody wants a
   permission prompt on every question.

The answer is the same exe running as a Windows service:

```
   AI client ── stdio ──► winperf-mcp.exe              (your session, normal rights)
                                  │
                                  │ named pipe, open only to your account
                                  ▼
                          winperf-mcp.exe --service    (session 0, LocalSystem, cut down)
                             · the same tool handlers
                             · a sampler: system totals every second,
                               the top processes every 10 s, the last hour in memory
```

- **Nothing about client setup changes.** The client still starts the normal exe. If the
  service answers, and is exactly the same build (D17), calls go through it; if not, the
  exe measures in-process as before, and `server_info` says why. `history` is the one tool
  that needs the service.
- **The pipe, not a network port.** Windows enforces who may open it: SYSTEM, the service
  itself, and the account that installed it. Nothing listens on the network. Each side
  checks the other before it believes a byte (D15).
- **A service with almost no powers.** It runs as LocalSystem with every privilege but one
  removed and a write-restricted token (D14). What elevation adds comes from SYSTEM's place
  in other processes' access lists, not from privileges. Another user's processes are not
  opened through it (D16), and it loads DLLs from System32 only (D19).
- **One thread does all its work** (D18): the pipe, the calls and the sampler, in one event
  loop. A tool's sampling window keeps the loop running, so the sampler never misses a tick.
- **The front-end stays in your session**, because a service cannot see which window you
  are using, or your own startup items. Calls that read with your own rights run there in
  full: `services_overview` with `include_arguments`, and `process_detail` with
  `include_command_line` (Phase 9); `svc_policy.c` routes them, and the service refuses them
  if they ever reach it.

**The sampler and `history`.** One process snapshot costs about 6 ms of CPU, so every
second would be six times the 0.1 % budget. The system totals are read every second, and
the process list every 10 s; the service lengthens that to 15, 20 or 30 s if its own cost
would pass the budget (design 8.3). Measured over a night: 0.08 % of one core. Every
reading carries a steady clock (QPC), so "three minutes ago" is found by age, and a sleep,
a Fast Startup power-on, a restart or a clock change shows as a **gap**: no rate is ever
computed across one. Nothing is written to disk.

## 12a. Process events in the service (Phase 7)

Snapshots every 10-30 s miss most short-lived processes: about 1 in 6 at idle (FINDINGS 2b),
and nearly all of the 140 a minute that two background loops start on the owner's PC
(FINDINGS 2g). So the service also listens to Windows' own record of process starts and
exits, through **ETW** (Event Tracing for Windows). This is the one place the program starts a
trace session without `--enable-trace` (D7's one standing exception, written out in D20).

```
   Windows kernel ── ETW real-time session "winperf-mcp-procevents" ──┐
                     (process starts and stops only, nothing else)    │ 1 s flush
                                                                      ▼
                     ETW thread: parse at fixed offsets per event version,
                                 stamp the time it reached our queue
                                      │  lock-free queue (D18)
                                      ▼
                     service thread: drain every second, and at the start of each
                                     `history` call, into the history ring:
                                     one row per process, exact times and exit codes
```

- **Exact, and honest about it.** Every start and exit has its own time and exit code.
  `history` says up to when its answer is complete (`complete_through_utc`, now minus 5 s).
  It says that only while the session is provably working:
  - the session answered a query within 15 s;
  - its thread was seen working within 15 s;
  - a snapshot cross-check found no start the session missed.

  Anything else opens a period that says snapshots stood in, and why.
- **Never guess an unknown format.** Each event version has its own table of offsets. A
  version the program does not know is never read; it is named once in the log and in the
  answer.
- **Small and stoppable.** 384-512 KiB of kernel buffers and about 1 us of CPU an event. The
  session is stopped with the service, at shutdown and at uninstall, and a leftover from a
  crash is stopped by name at the next start. `--process-events off` turns it off without
  reinstalling, and `server_info` shows its state.
- **Clocks.** All times are on QPC, which counts through sleep and hibernate. So a delay
  that spans a sleep is counted apart, and is never called "late".
- **Reach.** The ring holds 16 384 processes: about 2 hours at idle, about 3 minutes during
  a heavy build. `history` always states how far back the events go (#30). To find one
  process among the churn, `history` takes its file name (`name`).

## 12b. `history` schema 5 (Phase 8, v0.7.1)

- **Runs.** A program that starts a helper every two seconds fills any list of "newest
  processes" within a minute. The query (`core/hist_query_events.c`) first merges every
  process in the period from its rows, then groups the short-lived ones with exact times by name
  and parent name; three or more become one run with a count, the first and last start, the
  typical interval, lifetimes and exit codes. A run replaces its rows; `coalesce: false` brings
  them back. Snapshot times are never merged, so a run is always made of exact facts.
- **Ending where the answer is complete.** For process starts and exits, the period ends at
  `complete_through_utc` (now minus 5 s) while the session is live, so the newest bucket's
  counts can be exact; what happened in the last 5 s is still listed and counted apart.
- **UTC from the readings.** Every time is mapped to UTC through the nearest 1-second system
  reading's own clock (`core/hist_time.c`), so a later clock correction does not move older
  times; ordering still uses QPC alone.
- **Two stops in the sampler** (Issue #29): a suspend notice's "sleep coming" mark is taken
  only by the resume or by a gap longer than 2 s, and the first cross-check after a wake waits
  one snapshot unless the session has delivered since. A process's stop delivered before its
  start (per-processor buffers) now joins its start instead of dropping it
  (`core/hist_etw.c`; the recent-row index is `core/hist_etw_index.c`).

## 12c. Phase 9 (v0.9.0): command lines, versions, link facts

- **Command lines, on request** (`process_detail include_command_line`). Read with the user's
  own rights in the front-end only (`svc_policy.c` routes the call there; the service refuses
  it), through `PROCESS_QUERY_LIMITED_INFORMATION` and
  `NtQueryInformationProcess(ProcessCommandLineInformation)`, never `PROCESS_VM_READ`. The text
  ends at the first NUL, so never more than Task Manager shows; cut at 1 024 characters; never
  logged (`core/proc_cmdline*.c`).
- **Program versions** (`process_detail` always; `include_versions` on `services_overview` and
  `startup_items`). The version resource is read with the file mapped as data, from local fixed
  drives only (`core/file_version*.c`). The exe's **application manifest** declares Windows
  10/11 and `asInvoker` and nothing else: without it Windows reports its own files as 6.2 to
  this program. It is part of the build identity (D17).
- **Link facts** (`disk_net_activity`, `schema_version` 6). GetIfTable2 gives the medium and
  both link speeds, now null unless the interface is connected. A `wifi` object comes from four
  WLAN queries in `core/wifi_win.c`, with `wlanapi.dll` loaded from System32 at run time and the
  types declared by hand with size checks. The location-gated query that carries the network
  name and the access point address is refused in code and banned by the lint
  (`tools/disknet_links.c`; COLLECTOR_NOTES 30). They work in the service (session 0) as in the
  front-end.
- **The GPU vendor library stays loaded** (D9 unchanged): unloading it was measured and returns
  no memory (Server state, above).

## 12d. Phase 10 (v0.10.0): client-found usability

- **Which link carries new traffic** (`disk_net_activity` `default_route`,
  `default_route_elsewhere`; `core/netroute*.c`, `tools/disknet_route.c`). The default routes and
  interface metrics come from the routing table; the lowest combined metric decides, and on a tie
  Windows' own lookup (`GetBestInterfaceEx` for a documentation address) picks. That lookup was
  measured with a packet capture to send nothing (COLLECTOR_NOTES 32).
- **A pid by name** (`find_processes`, `core/proc_find.c`, `tools/find_processes.c`): one process
  snapshot, no window, no process opened; the size budget is a pure function of the rows'
  written sizes.
- **Speed & Duplex on wired rows** (`core/speed_duplex*.c`): the adapter's driver key, found
  through the Configuration Manager and opened read-only; no device is opened (D13). The decoding
  is pure and follows Microsoft's published table only.
- **Smaller `history` lists** (`max_rows`, `max_runs`; `core/hist_query_events.c`): the caller's
  limits inside the 30 entries the ring answer shares; `truncated` only for the server's cap.
- **The next process's command line: measured, not built** (`--dump nextproc`): watching
  catches every start, but a process a service starts refuses the read to an unelevated
  front-end, and the service never reads command lines (FINDINGS 2m).
- **Exit-only names** (`core/hist_etw.c`, `core/hist_name.c`): an exit whose start the ring does
  not hold is looked up in the last process snapshot by pid and create time; otherwise the
  kernel's 14-character name stays, marked `name_cut`.
- **Driver facts** (`core/devdriver*.c`): `CM_Get_DevNode_PropertyW` on the interface's
  Net-class device (matched by `NetCfgInstanceId`), read-only, no device opened, no WMI. The same
  properties exist on every device, so other classes could use the reader.
- **Event drill-down** (`core/eventlog_win.c`, `core/eventlog_msgs.c`, `tools/recent_events*.c`):
  event ids join the level and age in Windows' query, still built from numbers only (DESIGN 7);
  a group's messages are kept under a written-size budget; each log's oldest event is read with
  one forward query.
- **Device instance IDs masked** (`core/eventlog_ids.c`): a pure, in-place pass after the SID
  mask and before the cut; fuzzed (`fuzz_instance_ids`).

## 12e. Phase 11 (v0.11.0): the first tool that sends traffic

- **A gate in the tool registry** (`tools/tool.h`, `tools/all_tools.c`): a tool definition can
  carry a `gate` bit; `tool_listed()` is the one test that `tools/list`, `tools/call`,
  `server_info` and the service's dispatcher all ask, so a gated tool that is off is absent and
  refused exactly like an unknown name. The front-end sets the bit from its own arguments
  (`--enable-ping`); the service's state never has it. Any later flagged tool uses the same bit.
- **`network_latency`** (`core/ping*.c`, `tools/network_latency.c`, `latency_run.c`,
  `latency_out.c`): ICMP echo through IP Helper (`IcmpSendEcho2Ex`), each request sent from the
  interface's own address (found with `GetBestRoute2` for that interface's LUID, which sends
  nothing), round-robin under a 10 s deadline. Every ICMP call goes through a table of function
  pointers (`ping_ops`), so the tests run the tool and the dump against a fake clock and fake
  replies. Front-end only: the route table and the service's dispatcher both refuse it.
- **Nothing else can send:** a lint rule keeps the ICMP calls in `core/ping_win.c` and refuses
  name lookups and socket calls everywhere; `imports_check` reads the program's import table.
- **Measure first:** `--dump ping` measured the API, binding to an interface and Windows' timeout
  floor before the tool was designed (COLLECTOR_NOTES 35).

## 12f. Phase 12 (v0.12.0): fixes from client testing

- **Event pages** (`core/eventlog_page.c`): one group's messages read below an event record
  number (`EventRecordID < n` joins Windows' query, numbers only), identical messages folded by a
  64-bit hash of the cleaned text, a page closed by rows, a written-size budget or 5 000 events
  formatted; each event formatted in a scratch arena emptied before the next. The cursor is the
  server's own text, parsed strictly. `core/eventlog_msgs.c` is gone.
- **Power-ons** (`core/powerlog.c`, `powerlog_win.c`, `tools/power_cache.c`): a pure rule over
  three System-log events; the read kept in the tool's long-lived state (D9) and repeated only
  when the boot time or the time asleep changes.
- **Event text, in order** (`ev_mask_message`): direction marks at word edges
  (`core/eventlog_marks.c`), SIDs, device instance IDs, account names
  (`core/eventlog_accounts.c`), addresses (`core/eventlog_addresses.c`); then `text_clean` and the
  cut. Each pass is pure, in place and never lengthens; `fuzz_privacy` checks the whole chain is
  idempotent. The reader passes this PC's names (`GetComputerNameExW`) to the account mask.
- **Oracles in the program:** `--dump eventpage`, `--dump boot` and `--dump masks` (the last
  formats every event of a period, which found the handle-cache fault in `eventlog_win.c`).

## 13. How we know it works

| Layer | What it proves | Where |
|---|---|---|
| Compiler | no warnings at the strictest level; static analysis clean | `/W4 /WX /sdl`, `/analyze` |
| Unit tests | allocator, framing, protocol, delta arithmetic | `tests/test_*.c` |
| Lint | stdout untouched, banned functions absent, files small | `tests/lint.cmake` |
| Fuzzing | hostile protocol input never crashes | `tests/fuzz/` |
| Sanitizer | no memory errors while all of the above run | `asan` preset |
| End-to-end | the real exe over real pipes; the spinner reads ~100% of one core | `tests/e2e/` |
| Oracle | figures agree with an independent Windows source | `tests/oracle/`, `docs/ORACLE.md` |
| CI | all of it, on a clean Windows machine, on every pull request and every push to `main` | `.github/workflows/ci.yml` |
| Real clients | MCP Inspector, VS Code, Claude desktop and Antigravity call the tools; both AI clients found a spinning process from "my fans are loud" | `docs/CLIENTS.md` |

Two habits back this up. Wire formats and Windows structures are written from the
published documentation into notes files before code is written, never from memory. And
nothing is called working until it has run on the real machine and the output is
recorded.

## 14. Where it stands

| Phase | Scope | State |
|---|---|---|
| 0 | Design, governance, repository | done |
| 1 | Toolchain, protocol skeleton, `server_info` | done, `v0.1.0` |
| 2 | Collectors as a CLI: processes, system, per-core counters, event log | done, `v0.2.0` |
| 3 | First four real tools; Claude desktop and Antigravity verified | done, `v0.3.0` |
| 4 | GPU, per-core, disk and network tools; GPU, disk and network fields in the first tools | done, `v0.4.0` |
| 5 | Slow-PC diagnosis: startup items, services, drive health, WMI attribution, a diagnostic prompt | done, `v0.5.0` |
| 6 | Startup service, named pipe, history | done, `v0.6.0` |
| 7 | Process starts and exits by ETW in the service (D20), `history` schema 4 | done, `v0.7.0` |
| 8 | Consolidation: Issue #29, `history` schema 5 (runs, the period ending where it is complete, UTC from the readings) | done, `v0.7.1` |
| 9 | Opt-in command lines, file versions and the application manifest, network link facts (`schema_version` 6); the GPU vendor library unload measured and not built | done, `v0.9.0` |
| 10 | Client-found usability: the default route and Speed & Duplex (#42), a pid by name (#37), a smaller `history` default (#38), the next process's command line measured and not built (#43), exit-only names (#39), driver facts and event drill-down, device instance IDs masked | done, `v0.10.0` |
| later | Optional: HTTP transport, AMD/Intel GPU details | unscheduled |
| 11 | Network test and measure, tier 2: a routing hint for driver questions, `network_latency` (ICMP echo behind `--enable-ping`, DESIGN D21) | done, `v0.11.0` |
| 12 | Fixes from client testing: event pages and folding (`schema_version` 7), uptime and the kind of power-on, account names and addresses masked in event text, the "?" around dates; a 30-day severity lookback measured | done, `v0.12.0` |
| 12a | Privacy before distribution: this PC's name and profile folders masked everywhere a tool reports them, PRIVACY.md, 30 days of errors without event ids, the service log and the installer's output masked | done, `v0.12.1` |
| 13 | Distribution: the set-up commands (`--register-client`, `--diagnostics`, `--verify-install`, `--uninstall-user`; D22 to D24), the installer (D25), signed releases from CI, three runs on a second laptop | done, `v0.13.0` |
| - | Opt-in trace capture for driver attribution | deferred (ROADMAP) |

## 15. Glossary

| Term | Meaning |
|---|---|
| **MCP** | Model Context Protocol: how AI clients discover and call external tools. |
| **JSON-RPC** | A simple request/reply format in JSON; each request has an `id`. |
| **stdio** | Standard input and output: the pipes a parent program uses to talk to a child. |
| **Framing** | Cutting a byte stream into whole messages. |
| **Arena** | A memory pool freed all at once. |
| **Snapshot / delta** | Two readings of running totals, and the difference between them. |
| **Logical processor** | One hardware thread. A 16-core CPU with hyper-threading on some cores can show 24. |
| **Context switch** | The CPU moving from one thread to another; a high rate suggests polling. |
| **DPC / ISR** | Driver work done at high priority; too much causes stutter and audio crackle. |
| **Elevated** | Running with administrator rights. |
| **Session 0** | The hidden session where Windows services run. |
| **Named pipe** | A private channel between programs on one machine, with an access list. |
| **Oracle** | An independent source used to check our numbers. |
| **Observer effect** | A measuring tool changing what it measures. |
| **ETW** | Event Tracing for Windows: the kernel's own event stream, read here through one small real-time session (D20). |
| **QPC** | QueryPerformanceCounter: a steady high-resolution clock; it keeps counting through sleep and hibernate. |
