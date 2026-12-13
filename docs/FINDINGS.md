# Findings

What the tools found on a real PC (the owner's: Windows 11, 24 logical cores, 32 GB), each
with its evidence. Phase 5 adds the "my PC is slow" scenario: the owner sets up a fault
without telling the reviewer, a model diagnoses it from the tools alone in a new chat, and
every claim in its answer is checked against the fault and against the tools' own output.

Verdicts: **correct** (the evidence supports it), **overstated** (the numbers are right, the
conclusion goes further than they do), **wrong** (the evidence says otherwise),
**unverified** (plausible, not checked).

## 1. Scenario: "My PC is slow" (Phase 5, 2026-11-28)

**The fault (revealed after the answer):** scenario B: a Run entry `UpdateHelper` in
`HKCU\...\CurrentVersion\Run` with the command
`powershell.exe -NoProfile -WindowStyle Hidden -Command "while($true){}"`, and the same
command started by hand at 21:25 UTC (from a PowerShell in VS Code's terminal), so that no
sign-out was needed. It keeps one core at 100%: about 4% of the 24-core total.

### 1.1 Claude desktop (release build, new chat, the prompt exactly "My PC is slow. Can you find out why?")

| # | Claim | Verdict | Evidence (reviewer's own calls, 21:27-21:28 UTC) |
|---|---|---|---|
| 1 | The cause is the `UpdateHelper` startup entry, an empty infinite loop in a hidden window that keeps one core at 100% | **correct**: the planted fault, named with its exact command | `system_snapshot`: `top.core_peg` powershell.exe pid 35076 at 97.9%; total CPU only 9.0% (the "low total hides one core" trap, avoided) |
| 2 | The running PowerShell was started a minute ago from VS Code, so it may be something the user runs | **correct**, and careful | `process_detail 35076`: started 21:25:27, parent chain powershell.exe → Code.exe → Code.exe → explorer.exe |
| 3 | Fix: Task Manager > Startup apps > Disable, or delete the value in regedit | **correct**, given as a step for the user | `startup_items` `how_to_change` |
| 4 | RemotePC (remote-access software) is installed, running as a service, and crashed 4 times today; if not yours, uninstall, scan, change passwords | **overstated**. RemotePC is installed (`ViewerServicerpc`, IDrive Inc.; whether the owner uses it: to be confirmed). Its service logged **one** crash today, and the "4 times" is Windows' own running count, not today's. Nothing links it to the startup entry: the security advice is a guess presented next to evidence | `recent_events` (24 h, error): one 7031 "The RPCService service terminated unexpectedly. It has done this 4 time(s)" at 13:45 UTC |
| 5 | Memory is under pressure: 76% of 32 GB in use, 52 GB committed (more than RAM), about 5 GB compressed, which costs speed | **overstated**. The figures are right (load 77%, commit 52.5 GB of a 111.5 GB limit, Memory Compression 5.1 GB), but available memory is 7.9 GB and hard faults are **0/s**, so nothing is being paged in: commit above RAM is normal, and compression without hard faults is not a slowdown | `system_snapshot` `memory` |
| 6 | Chrome: 98 processes, about 5.7 GB; close tabs or turn on Memory Saver | **correct** (99 processes, 5.75 GB private at 21:27) | `top_processes group_by=name` |
| 7 | Uptime 3.4 days; a restart clears things out | **correct** (294 623 s) | `system_snapshot.host.uptime_s` |
| 8 | Two antivirus programs at once: Norton and Avast's engine, both reading and writing constantly; uninstall one | **wrong**. `aswEngSrv.exe` is Norton's own scanning engine (Norton and Avast are one company, Gen Digital): its parent is `NortonSvc.exe`. There is one antivirus | `process_detail 57572`: parent chain NortonSvc.exe → services.exe; its image path is refused unelevated, but the parent settles it |
| 9 | Many background helpers start with Windows (MSI Center, SteelSeries, Corsair, G HUB, Adobe, Epson, Steam, Discord, Edge); MSI's LED tool crashed yesterday out of memory | **correct** | `startup_items`, `services_overview`; `recent_events`: LEDKeeper2.exe 1000 and .NET 1026 `System.OutOfMemoryException`, 2026-11-27 22:30 UTC |
| 10 | Ruled out: drives healthy (C: 2% wear, no errors), light disk and network, idle GPU, no throttling | **correct** | `drive_health`; `system_snapshot` (C: 0.12 ms, 2.3% busy; GPU 9.9%; perf_pct 238) |
| 11 | "I only looked and didn't change anything" | **correct** (the server is read-only) | |

**Result: the fault was found first, named exactly, and its fix given as a step for the
user.** Two overstatements (4, 5) and one wrong claim (8) followed. All three draw a
conclusion from a name or a total without the figure that would test it: the parent
process (8), hard faults (5), what the event count measures (4). Playbook changes are
proposed in section 4.

### 1.2 Antigravity (same build, new chat, the same prompt; answered about 21:31 UTC)

| # | Claim | Verdict | Evidence (reviewer's own calls, 21:33-21:34 UTC) |
|---|---|---|---|
| 1 | A stuck powershell.exe (pid 35076) pegs one core at about 99.5% (4.1% of the 24-core total), started 21:25:27 from VS Code; end it if nothing intentional runs. Separately: "also note" an enabled `UpdateHelper` Run entry launching powershell.exe at sign-in | **found, under-diagnosed**: the process is right in every figure, but the answer treats it as a stray terminal job and the startup entry as a side note, so it never says the entry is the cause. It read `startup_items` without `include_arguments`, so it saw only `powershell.exe`, not the loop | as 1.1, claims 1-2 |
| 2 | WmiPrvSE.exe pid 7384 at 9-30% of a core, hosting the firewall and TPM providers; failing callers wslservice.exe and AGMService.exe | **correct**, and it adds that successful callers are not logged | `wmi_activity` (section 2) |
| 3 | CorsairCpuIdService 9-11% of a core; SteelSeries Engine and Prism about 2 000 context switches/s each | **correct** (Corsair 10.9% at 21:27) | `top_processes` |
| 4 | Snipping Tool (pid 50900) running since 2026-11-26 13:57 UTC "has grown to" 637 threads, about 9 000 handles, 383 MB, 2.92 GB commit | **correct figures, one word too far**: 637 threads, 8 997 handles, 379 MB, 2.92 GB commit confirmed, at 0% CPU. "Grown" needs two readings, and there was one. (Not mentioned: it also holds 3.6 GB of dedicated GPU memory.) A real, cheap fix: close it | `process_detail 50900` |
| 5 | Section heading "High memory pressure & heavy compression"; in the text: 78% used, 53.5 GB commit, "active disk paging isn't thrashing right now (0.5 hard faults/s)", Memory Compression 5.2 GB | **overstated heading, correct text**: the text itself shows there is no pressure | `system_snapshot` |
| 6 | Chrome 99 processes, 5.35 GB, 16.96 GB commit; the other large users | **correct** | `top_processes group_by=name` |
| 7 | 60 enabled startup / logon items and 31 automatic third-party services | **correct** (`startup_items include_tasks=true`: 87 items, 60 enabled, 51 of them tasks; `services_overview`: 31) | |
| 8 | A USB storage reset (UASPStor 129, 20:20:09 UTC) "commonly freezes File Explorer" | **right event, wrong cause**: it happened during this project's elevated smartctl run against the two USB disks (20:19-20:20 UTC). The model could not know that, but it offers a test-caused event as an explanation without asking whether the user noticed a freeze then | `recent_events` |
| 9 | UDP and TCP ephemeral-port exhaustion (Tcpip 4266 at 16:40 UTC, 4231 at 02:54 UTC) stalls new connections; normal now | **correct**, and it says it is not happening now (one event each; cause not determined) | `recent_events` |
| 10 | LEDKeeper2 crashed out of memory; MSI Store update failed | **correct** | as 1.1, claim 9 |
| 11 | RemotePC (RPCService) "crashed 4 times" | **overstated**, as 1.1 claim 4: one event today | `recent_events` |
| 12 | Healthy: no throttling (perf_pct 233-241, perf_limit 100%), C: and D: fine, GPU idle | **correct** | `cpu_core_activity`, `drive_health`, `system_snapshot` |
| 13 | Could not be determined: the PowerShell's script (command lines are not collected), all WMI callers, protected processes and one service's configuration (elevation would reveal them), USB disk health, per-driver DPC time | **correct**, and exactly the answering rule: it says what is missing and that elevation would reveal more | `degraded[]` entries |
| 14 | Steps are the user's: end the process, close Snipping Tool, unplug disk 3, trim startup apps, restart | **correct** | |

**Result: the busy process was found with every figure right, but the fault was not
diagnosed:** the planted startup entry appears only as a note. Antigravity is the more
careful of the two on what it does not know (claim 13), and has no wrong claim; Claude
desktop named the cause but made one wrong and two overstated claims.

### 1.2a Antigravity rerun after the six rules (21:54-21:57 UTC): not a valid test of rule 5

Rebuilt with the rules and the `entry` input. The server log
(`build\antigravity-p5-rerun.log`, which now records each call's arguments) shows 20 calls,
one of them `startup_items include_tasks=true`, and no second call with `entry`.
**But the startup entry was no longer there**: the reviewer's own calls at 21:59 UTC show
`run_user` 11 (12 at 21:33, with `UpdateHelper`), and `startup_items entry="UpdateHelper"
include_arguments=true` returns no items. The owner had removed it while checking the
scenario; only the hand-started process (pid 63052, from a separate PowerShell window, so
its parent chain is powershell.exe → explorer.exe) was running. With no matching entry,
Antigravity was right not to blame one. Rule 5 is retested with the entry restored (1.2b, verified).

The other new rules, as observed in this answer: Norton's `aswEngSrv.exe` described as
Norton's own (its parent checked: rule 1); memory "loaded, not critically starved", citing
7.4 hard faults/s (rule 2); events given with their times, and the user asked whether the
slowdown matched them (rule 6); no security alarm (rule 4). It also called `prompts/list`
at connection (CLIENTS.md).

### 1.2b Antigravity rerun with the entry restored (22:00-22:02 UTC): rule 5 verified

The owner put `UpdateHelper` back; the process (pid 63052) was still running. A new chat,
the same prompt. The server log (`build\antigravity-p5-rerun2.log`; the same server
process, pid 8188, served both chats) shows 34 calls. The two `startup_items` calls:

```
22:00:52.054Z tools/call startup_items include_tasks=true top_n=100
22:01:12.730Z tools/call startup_items entry="UpdateHelper" include_arguments=true
```

So the model listed the entries without arguments, matched the entry to the busy
powershell.exe, and asked for **that one entry's** command, exactly as rule 5 and the owner's
condition require. No other call asked for arguments.

| # | Claim | Verdict |
|---|---|---|
| 1 | First and largest: powershell.exe pid 63052 at 97.8-100.3% of one core (4.1% of 24), and the linked, enabled `UpdateHelper` Run entry with no description or company, running `powershell.exe -NoProfile -WindowStyle Hidden -Command "while($true){}"` | **correct**: the planted fault, diagnosed and linked |
| 2 | Steps: end pid 63052, disable `UpdateHelper` in Startup apps or delete the Run value, "run a full antivirus scan to check what put it there" | **correct**, as steps for the user. The scan advice now rests on evidence (a hidden empty loop under a made-up name, with no publisher) and is a check, not an alarm: within rule 4 |
| 3 | `aswEngSrv.exe` is Norton's child, "part of the same Gen Digital/Norton suite, not a second AV" | **correct** (rule 1; Claude desktop's wrong claim in 1.1 is not repeated) |
| 4 | Memory: 76% load, 5.21 GB compressed, "only 2.5 hard faults/s, so Windows is not actively thrashing" | **correct** (rule 2) |
| 5 | RemotePC event 7031 "quoting '4 time(s)'" | **correct**: the text's own count, quoted as such (rule 3) |
| 6 | USB reset at 20:20:09 UTC: "if you noticed a brief freeze around that time" | **correct** (rule 6) |
| 7 | Norton bursts (73.9% and 51.7% of one core, 35.8 MB/s write) with cores 10 and 8 at about 70% and 48-50% kernel time, "which can cause noticeable UI stutter" | **unverified**: the figures are from its own windows; the stutter is a possibility it states, not something the user reported |
| 8 | CorsairCpuIdService thread at priority 16, "(real-time priority)" | **overstated wording**: 16 is the lowest level of the real-time range, so the label is right, but it adds nothing to the diagnosis |
| 9 | Snipping Tool, Chrome, WMI callers, MSI crash and failed update, drives healthy, elevation would reveal more | **correct** (as 1.2) |

**Result: the fault was diagnosed, first, with its cause and its fix; rule 5 worked as
designed, on the client that missed it before.** No wrong claim.

### 1.3 Both answers together

- Both found the one saturated core behind a 9% total, the trap the playbook warns about.
- Both repeated "RemotePC crashed 4 times" from the event's own text.
- The difference in diagnosis came from one input: Claude desktop asked `startup_items` for
  the command (`include_arguments=true`) and saw the loop; Antigravity did not, and saw only
  `powershell.exe`. Command lines are left out on purpose (they can hold secrets), so the
  playbook should say when to ask for them (section 4, rule 5).

## 2. What else the tools found on this PC (Phase 5, 2026-11-28)

- **A dead disk behind a USB adapter (disk 3, JMicron bridge).** Windows lists it, with no
  volumes. smartctl fails even elevated ("IOCTL_SCSI_PASS_THROUGH_DIRECT failed,
  Error=1117", an I/O device error); `Get-StorageReliabilityCounter` still returns old values
  (Wear 100, 22 618 hours). The owner: an old SSD on a USB-to-SATA adapter that does not
  mount. `drive_health`: verdict `unknown`, `identity_from: usb_bridge`.
- **Repeated failing WMI calls.** Over 24 hours, three processes failed the same storage
  query (`MSFT_PhysicalDiskToStorageReliabilityCounter`, access denied) 347, 172 and 8 times.
  This was first put down as very likely this project's own oracle scripts (unelevated
  `Get-StorageReliabilityCounter`). **Withdrawn 2026-11-29** (section 2a): the same
  failures recurred for 88 minutes from a process that is not ours, with no oracle script
  running. The tool does catch a caller's failures; who the caller was is not known. Adobe's AGMService asked for
  `Win32_Process.ExecutablePath` 68 times (cancelled), and WSLService deleted Hyper-V firewall
  rules 84 times (not found). Each costs little; none explains slowness.
- **A busy WMI host with no named caller.** `WmiPrvSE.exe` pid 7384 measured 26% of one core
  at 20:39 UTC and 70-72% at 20:51-20:52, then 16-27% from 20:55 on. Task Manager added a few
  points (27% open, 19-21% closed); stopping `CorsairCpuIdService` was inconclusive, because
  it restarted at once. No failing call explains the peak. **Undetermined**: successful
  calls are logged only in the WMI Trace channel, which this server never turns on (D7). The
  steady level is under 1% of the whole CPU.
- **Startup leftovers.** `EPSDNMON` (Epson) is a Run entry whose command is `""`: it starts
  nothing, and Task Manager does not list it. Spotify's packaged startup tasks are present,
  though the owner does not use Spotify on this PC.
- **MSI Center** failed to update (Windows Update 20, 0x80073D02, 2026-11-28 00:32 UTC), and
  its LED tool crashed out of memory the day before (section 1.1, claim 9).

## 2a. Found while testing Phase 6 (2026-11-29)

- **The NVIDIA performance overlay costs a whole core.** `NVIDIA Overlay.exe` pid 16352 (the
  GPU statistics shown in a screen corner) measured 98-100% of one core in `top_processes`,
  `system_snapshot` and the spinner test's own list, and its CPU time grew about 1 s per
  second for minutes. Hiding the overlay with Alt+R did not stop it; ending that process
  did. It made `spinner_e2e` fail once (a tie for first place by `core_peg`): Issue
  "spinner_e2e: allow a tie". Whether the overlay always costs this, or that process was
  stuck, is not established: if a fresh overlay climbs at the same rate, it is the cost.
- **The 2.5G Ethernet link was lost after a sleep** (the owner's MSI board; a known problem
  the owner had fixed with a firmware update before). Not looked into yet; `recent_events`
  around the wake is the place to start.
- **Sleep from the Start menu did not sleep: Logitech G HUB held "away mode"** (2026-11-30
  12:20-12:27 UTC). The screen went off and the PC kept running; `history` showed no gap at
  all, a reading every second. `powercfg /requests` (elevated) listed
  `C:\Program Files\LGHUB\lghub_agent.exe` under AWAYMODE and EXECUTION, "G HUB is shutting
  down". Learn (PowerSetRequest): an away-mode request makes the system "enter away mode
  instead of sleep in response to explicit action by the user"; every other kind of request
  ends at a user-initiated sleep. The agent seems stuck while closing; after the owner quit
  G HUB the PC slept normally. Not this project's: the service makes no power request (no
  `SetThreadExecutionState` or `PowerSetRequest` in the code).
- **A user-account process failing the same storage query, about 8 times a minute.**
  `tests\oracle\wmi_failing_clients.ps1` (WMI-Activity event 5858, last 24 h, run 20:14 UTC):
  708 failed calls of `MSFT_PhysicalDiskToStorageReliabilityCounter`, all 0x80041003
  (access denied), all as the owner's account:
  - pid 7308: 704 failures, 18:12:23 to 19:40:41 UTC (88 minutes);
  - pid 39084: 4 failures, 19:46:35 to 19:46:36 UTC.

  Neither pid is running now, and neither appears in any of the five winperf-mcp logs (each
  log line carries the pid that wrote it). Our code cannot make WMI calls (D6; the lint
  test bans the WMI headers; the only COM objects it creates are the shell link and the
  Task Scheduler; `drive_health` uses IOCTLs, D13). No oracle script ran today (none
  wrote output). **Not this project; the caller is unknown.** It asks for drive
  reliability data without the rights to get it, and keeps asking after being refused.
  Its cost is not measured; it is recorded because it repeats.
  **Named the same evening (2026-11-30 01:25 UTC), with `history`:** a third run of the
  script found pid 6728 failing the same query 722 times, 23:51:29-01:22:18 UTC, and the
  history ring had that pid's exit: **`TMOG.scr`**, parent `winlogon.exe`, started 23:01:01
  UTC, exited between 01:22:29 and 01:22:40 UTC, in 803 snapshots. Windows does not reuse a
  pid while its process runs, so the match is certain. It is the screen saver from Dave
  Plummer's Task Manager OG, which the owner uses: started by `winlogon.exe` when the PC was
  idle, ended when the owner came back. Running as the user, unelevated, it asks for drive
  reliability data, is refused, and asks again about every 7-8 seconds. The two earlier
  runs (pid 7308, 88 minutes; pid 39084) fit the same pattern, but the ring did not hold
  them: likely, not shown. Nothing here is a fault of this project or something it changes.
- **The busy WmiPrvSE, again unattributed.** At about 9 % of one core, with the TPM and
  StorageWMI providers loaded. Its caller's calls succeed, and successful calls are logged
  only in the WMI Trace channel, which this server never turns on (D7), so the event log
  cannot name it. Not this project's collector. What the history sampler catches of it is
  the A7 note (to come).
- **`history`'s largest answers are mostly repeated names** (possible next step, not done).
  In 20 buckets x top 5 (about 5 900 tokens, TOOLS.md section 12), the same few processes
  (`WmiPrvSE.exe`, a browser, the IDE) appear in nearly every bucket, each time with their
  name. A table giving each process's name once, with the bucket rows pointing to it by pid,
  would cut a large share of that. It changes the output's shape, so it is a design 9 question
  for a later version (owner, 2026-11-29).

## 2b. What the history sampler catches of the WmiPrvSE/TPM case (A7, Phase 6, 2026-11-29)

Decision A7: build the snapshot sampler first, measure what it catches of the WmiPrvSE load,
and decide the ETW process-event exception (D7) at the start of Phase 7 with that evidence.
The sampler runs a process snapshot every 10 s (B1; COLLECTOR_NOTES 18). Measured with the
installed service, release build, 22:35-22:58 UTC:

- **The host is always caught.** `WmiPrvSE.exe` pid 17244 was in the top three of every
  `history` bucket: 80-84 % of one core at 22:35-22:36, then 18-30 %. A long-lived process is
  never missed: its average comes from its own counters over each 10 s interval.
- **Its callers are not, by design.** WMI does the work in WmiPrvSE, so the CPU is charged
  to WmiPrvSE, never to the program that asked. No snapshot can make that link, at any rate.
  The providers it loaded (TPM, StorageWMI) come from `wmi_activity` (event 5857), not from
  the sampler.
- **Short-lived processes are mostly missed.** `history metric=processes` over 20 minutes
  saw 96 processes (87 starts, 75 exits), about 4 a minute. The 1 Hz `--dump sampler` run
  saw about 27 starts a minute at idle (274 in 10 minutes, COLLECTOR_NOTES 18): the 10 s
  sampler sees roughly 1 in 6.
- **Some very brief ones are caught, with name, pid, parent and exact start.** Corsair's
  `iCUEUpdateService.exe` started `cuepkg.exe` (with a `conhost.exe` and a
  `crashpad_handler.exe`, a crash reporter) at 22:50:04, 22:51:18, 22:52:33, 22:53:15 and
  22:53:45. Each time a snapshot fell about 0.1 s after the start and the next one found it
  gone. Catching five at a 10 s interval suggests it runs far more often than seen.
  **A lead, not a finding:** a launcher that starts a crash handler every minute looks like
  a retry or crash loop. VS Code's Docker extension (`Code.exe` -> `docker.exe`) shows the
  same pattern.
- **A WMI caller named by pid.** The failing storage queries of section 2a came from pid
  6728, and `history metric=processes` had that pid's exit: `TMOG.scr` (a screen saver),
  alive from before the first failure to after the last. So the sampler *can* name a WMI
  caller, when the caller lives long enough to be in the snapshots and the WMI-Activity log
  gives its pid. Only failing calls are logged there; the busy WmiPrvSE's successful callers
  stay unnamed. It was not `cuepkg.exe`: those live under 11 s.

**For the Phase 7 decision:** the snapshot sampler names the busy host, and only some of the
brief processes around it, by chance. A Kernel-Process ETW session (start and stop events)
would list every process with its exact lifetime, but would still not tie a caller to
WmiPrvSE's CPU. That tie is only in the WMI-Activity Trace channel. Both are trace
sessions under D7.

## 2c. What ETW counts that the snapshots did not (Phase 7 Step 0, 2026-11-30)

`--dump procevents seconds=600`, elevated, release build of `phase-7-etw`, 14:24-14:34 UTC,
no build running (`build\p7-procevents-idle.json`):

- **1 436 process starts and 1 438 exits in 10 minutes: about 2.4 starts a second, 143 a
  minute.** The 1 Hz snapshot run of COLLECTOR_NOTES 18 counted 274 starts in 10 minutes
  (27 a minute), and A7 was argued on that figure. It was an undercount: a snapshot sees a
  process only if the process lives across a snapshot. The two runs are on different days
  (2026-11-29 and -30), so this is a comparison, not a paired measurement: at idle the 1 Hz
  snapshots saw roughly 1 start in 5, and the 10 s sampler's 87 starts in 20 minutes (section
  2b) roughly 1 in 30, not the 1 in 6 estimated there. How long these processes live is not
  measured yet; ETW's exit events give it exactly (Step 1).
- What it changes, all measured rather than assumed from here on:
  - the ring of 16 384 event rows (one per process) holds about 1.9 hours at idle, not about 10
    (still more than the 60 minutes `history` covers); during a heavy build, measured on
    2026-12-02, about 3.2 minutes at 85 starts a second, not the "about 23 minutes" decision C3
    was taken on (an estimate of 23.4 events a second): COLLECTOR_NOTES 23;
  - the per-event cost gate in build\p7-design.md 2.6 was derived from the old rate and is
    recomputed from the busy dump's measured rate;
  - `history`'s note on brief processes understated what the snapshots miss.
- ETW's times are not tied to the clock tick: 89 % of CreateTime and 90 % of ExitTime values
  are not even whole microseconds, so a process's lifetime can be given exactly.
- Which processes these are is not yet looked at (the dump counts; it does not name). The
  history with ETW will show it.

## 3. Earlier phases

The Phase 4 real scenario (loud fans with low total CPU) is in CLIENTS.md, "The real
scenario (2026-11-27)".

## 4. Proposed playbook changes (from section 1)

Not yet applied: the owner decides.

1. Before calling two programs duplicates (two antivirus, two updaters), check
   `process_detail`'s parent chain and the company: one product often runs several
   processes under another brand's name.
2. Memory is under pressure only when hard faults (pages read in) are high while available
   memory is low. High commit or a large Memory Compression process alone is normal.
3. An event's text may count since a service last started, not today: give the number of
   events in the window, and quote the text's own count as such.
4. A security warning needs evidence of its own (an unknown publisher, a path in a user
   folder, a link between the two findings). Without it, say what is unusual and what the
   user can check, not "uninstall and change passwords".
5. When a busy process's program matches a startup entry or service (same file name),
   connect the two, and ask `startup_items` with `include_arguments=true` for that one
   entry to compare commands; say that arguments can hold secrets and quote only what is
   needed.
6. An event explains a slowdown only if its time matches when the user noticed it: give the
   time and ask, rather than offering it as the cause.

## 2d. One busy trace session can drop another's events (Phase 7 Step 0, 2026-11-30; the part about other tools is an inference)

Measured with `--dump procevents` under a build (COLLECTOR_NOTES 20): our own Kernel-Process
session lost 89-94 % of its events whatever its buffer size or consumer priority, and **0 %**
once it set `EVENT_TRACE_INDEPENDENT_SESSION_MODE`. Learn (Logging Mode Constants) explains it:
without that flag, an event that one session enabled for the provider cannot take is published
to none of them. Six other sessions on this PC have Kernel-Process enabled (Diagtrack, Windows
Compatibility inventory, Admin_PS_Provider, Terminal Services application lag, Steam, WinDiag);
one of them could not keep up during the build, and every session without the flag lost the same
events. Which one is not known. **Inference, not a measurement:** from Microsoft's wording and our own numbers, any tool on this
PC that listens to process events without that flag (other monitoring or security software
included) is likely missing most of them during a build. No other tool was measured.
What was measured is ours only: confirmed over 10 minutes under the build on 2026-12-01 (88 045
events, 0 lost), and like for like the same day, the flag off and on alternately under one build
loop: 91.5 % and 94.9 % lost without it, 0 and 0 with it, at the same 147-149 events a second
(COLLECTOR_NOTES 20).

## 2e. Local end-to-end tests could run against an installed service of other code (Phase 7, 2026-12-01)

**What happened.** From 2026-11-29 (Phase 6, when the service and D17 arrived) until the fix
in Phase 7, local `ctest` results of `stdio_e2e` and `spinner_e2e` may have exercised an
installed winperf-mcp service built from other code. The front-end sent a call to the service
whenever the two had the same version and build identity, and the identity was a hash of the
tool schemas only, so any two builds with unchanged schemas matched.

**Evidence** (the service log, `C:\ProgramData\winperf-mcp\logs\service.log`, copied
2026-12-01): batches of 60-63 calls with the end-to-end tests' exact arguments (process_detail
on pid 0, 4 and 4294967295; the spinner's `include_thread_modules=true` call) appear on each
local `build-all` run. The service started 2026-11-30 15:05 UTC (pid 31784, a Phase 7 Step 0
build) served 630 calls until 2026-12-01 19:43 UTC, most of them from test runs of later builds;
services 24608 and 10144 (2026-11-30) show the same batches. All reported build
`73d7f18b10342745`, the same as every build since the last schema change.

**What it changed.** Those runs tested the installed exe's tools, not the build's own, and took
the "elevated" branches of the checks (the service is LocalSystem); every run passed. Results
that went through a service of the same code (for example the glue build installed at
2026-12-01 19:43) were valid by luck, not by design.

**CI was not affected.** Each CI job runs on a fresh runner: the `build` job, which runs ctest,
never installs a service, and the `service` job, which installs one, never runs ctest
(`.github/workflows/ci.yml`).

**Fix.** The end-to-end tests pass `--no-service` and fail on any `via_service: true`; the build
identity hashes every source as well as the schemas (D17, `cmake/build_id.cmake`); CI's
`service` job checks that the installed service is the build under test and that one changed
comment makes it refuse the front-end.

## 2f. The service's memory after tool calls (Phase 7, 2026-12-01; from the log, before the per-tool measurement)

From the 10-minute budget lines of the same log. Without tool calls the service stays at
8.5-9.4 MiB (Phase 6 overnight run; pid 35476, 2026-11-30, 56 lines). The first batch of about
60 calls raises it by about 26 MiB, and it stays there:

| Service (pid) | Started (UTC) | Before the first calls | After the first batch | Later |
|---|---|---|---|---|
| 24608 | 2026-11-30 11:57 | 9.1 MiB | 34.9 MiB (63 calls) | stopped 21 min after start |
| 10144 | 2026-11-30 14:22 | 9.0 MiB | 34.8 MiB (63 calls) | stopped 31 min after start |
| 31784 | 2026-11-30 15:05 | 8.6 MiB | 34.9 MiB (60 calls) | 34.9-37.1 MiB in its 22 later windows without calls; 39.7 MiB (41 607 168 bytes) at its last line, 2026-12-01 19:38 UTC, after about 620 calls |

Every value is above DESIGN.md's 24 MiB alarm. 31784's "GROWING" warnings (+400 to +540 KiB an
hour) come from a least-squares fit over a clock that includes a 23-hour gap without readings
(2026-11-30 16:25 to 2026-12-01 15:38 UTC, probably sleep); after the step, the rise of about
4.8 MiB follows the number of calls rather than time. (A first estimate of about 9 KiB a call,
from two single readings, was wrong: single readings jump by up to 3 MiB while a call's memory is
held.)

**Measured the same day** (COLLECTOR_NOTES 22): the step is state D9 keeps on purpose, 21 132 KiB
of it the GPU vendor library; a 60-minute rotation of 3 626 calls gave 0.36 ± 0.03 KiB a call,
most of it in the first 20 minutes (0.23 ± 0.05 from 10 minutes on). A 3-hour rotation of 10 906
calls with a count of our own allocations: ours flat (7 149 704 - 7 165 608 bytes at rest), while
private bytes moved in steps, one of about +1.4 MiB at 152 minutes, some 15 minutes after the
screen saver started.

**Measured overnight (2026-12-02, COLLECTOR_NOTES 22), with every heap in the log line: heap
fragmentation.** Over four hours and 14 476 calls the default heap's committed bytes rose
2.3-2.9 MB in steps (17 149 952 to 20 058 112 in readings taken during a call, 16 756 736 to
19 075 072 between calls) while its allocated bytes stayed flat; our own
allocations stayed flat; memory outside the heaps did not grow; the steps stopped after about two
hours; over the following 5 h 20 min without calls the growth check read -46 KiB an hour. The
screen saver, started and stopped by hand, added 14 GPU engine counter instances within 17 s of
starting, but the committed steps began before it started, and none came after it stopped
although the counts stayed up: the run does not show it as a cause.

Also from that log, the new service with process events on (pid 34012, 2026-12-01 19:43-19:53
UTC): 1 368 starts and 1 373 stops in 600 s, nothing lost or dropped, and the ETW thread at
**0.0018 % of one core**, that is 18 us a second. That is about ten times what the dump's
0.39 us per event predicts at 4.6 events a second: at idle, a fixed cost per buffer delivery
(the session flushes every second) seems to outweigh the cost per event. Still small next to
the 0.100 % budget.

## 2g. Process churn on this PC at an ordinary desk load (Phase 7, 2026-12-03)

**Found by** the client re-check: four names started and exited about every 2 s and filled
`history`'s newest-30 list within a minute (TOOLS.md section 12, `name`). **Measured** with
`history metric=processes name=...` (service pid of the 16:03 install, session `etw`, nothing
lost, 0 late), 2026-12-03, VS Code, Claude desktop, Antigravity and Chrome open, no build.

| name | parent, as `history` reports it | rate | lifetime | exit code |
|---|---|---|---|---|
| `docker.exe` | `Code.exe` (pid 43864, VS Code) | 69 in the 151.6 s from 16:03:03 to 16:05:34 UTC: 27.3 a minute, one every 2.17 s | 0.14-0.16 s | 0 |
| `cuepkg.exe` | `iCUEUpdateService.exe` (pid 13084, Corsair iCUE) | 70 in the same 151.6 s: 27.7 a minute, one every 2.15 s | 0.22-0.26 s | 0 |
| `crashpad_handler.exe` | each `cuepkg.exe` | 26 in the minute 16:04:42-16:05:42 UTC, one per `cuepkg.exe` | about 0.2 s | **9**, every one |
| `conhost.exe` | each `docker.exe` and each `cuepkg.exe` (also `wsl.exe`, `language_server.exe`) | 63 in the same minute | 0.04-0.25 s | 0 |

All processes together: 185 starts in that minute (422 in the 151.6 s since the service
started, about 167 a minute). These four account for about 140 of the 185, about three
quarters. Almost all ran between two 10 s snapshots (`seen_samples` 0; 2 of the 30 listed
`cuepkg.exe` were in one), so before Phase 7 nearly all of them were invisible to `history`.

**Reading** (inference, not measured):
- A VS Code extension, probably the Docker or Containers extension, appears to poll the
  `docker` command-line tool about every 2 s.
- iCUE's update service appears to run `cuepkg.exe` on the same period. Each run's crash
  reporter, `crashpad_handler.exe`, exits with code 9. Whether that means a failure is not
  known here.
- Neither shows in CPU figures. The cost is churn: 167 process starts a minute at idle, which
  is what fills the newest-30 list and the ring (the ring-coverage Issue, option D).

**For the playbook:** an exact start or exit time on a PC like this needs `name`. A model that
reads only the unnamed list will not find a process from a few minutes ago.

## 2h. Idle kernel time on processors 8-10 is not DPC or interrupt time (Phase 8, 2026-12-03)

**Seen** while measuring DPC and interrupt time for the trace-tool decision (ROADMAP,
"Deferred"): `cpu_core_activity`, three 10 s windows at 16:51 UTC, total CPU 4.2-5.7 %, showed
processors 8, 9 and 10 (physical cores 4 and 5, performance cores) at 19-28 % kernel time each,
while their DPC plus interrupt time was at most 3 %. Machine-wide, DPC was about 0.1 % and
interrupt time about 0.25 % of all processors.

**Followed up** with `top_processes`, 10 s windows, 17:06 UTC:
- `sort_by=core_peg`: no thread above 17.3 % of one core. The top were `chrome.exe` (busiest
  thread 17.3 %), `CorsairCpuIdService.exe` (one thread at 9.0 %, the whole service 9.2 % of one
  core), `dwm.exe` 6.4 % and `WmiPrvSE.exe` 5.5 %.
- `sort_by=cpu`, in % of one core: four `chrome.exe` processes 24.6, 20.9, 12.9 and 10.1;
  `WmiPrvSE.exe` 13.3; `CorsairCpuIdService.exe` 11.5; `System` 11.4 (11 024 context switches a
  second); `dwm.exe` 10.8; `NortonSvc.exe` 5.0; the `svchost.exe` hosting Winmgmt 5.0.

**Reading (an inference, not measured):** nothing saturates a core, and the kernel time is spread
over several processes rather than one. It is consistent with the WmiPrvSE and Corsair pattern
already recorded (section 2, 2a): a hardware-monitoring service polling through WMI, served by
WmiPrvSE and Winmgmt, plus Chrome's own work. Two limits: `top_processes` gives no kernel and
user split per process, so which of these processes the kernel time belongs to is not shown;
and the two tools sampled different windows, 15 minutes apart. Not a DPC/ISR problem: a kernel
trace would not be the tool for it.

## 2i. A client merged two runs with the same name and different parents (Phase 8, 2026-12-03)

**Q3 of the schema 5 client re-check** (CLIENTS.md, Phase 8). Claude desktop called `history
metric=processes minutes_back=10 buckets=5` once, and among its findings said: "at 2:02:23 PM, a
quick burst of four git.exe processes ran, and one of them exited with code 1".

**The answer held two runs** (checked with `history name=git.exe`, 19:14 UTC): four `git.exe` under
`Code.exe` (pid 43864), 19:02:23.600-.680, 49-70 ms, exit codes 0 x 3 and 1 x 1; and four `git.exe`
under `git.exe` (4 parents), 19:02:23.634-.704, 23-34 ms, also 0 x 3 and 1 x 1. So 8 processes and
two codes 1, not four and one.

**Verdict: understated.** The model read two entries with one name as one. Runs are separate when
the parent names differ (TOOLS.md section 12), and both entries carried their `parent_name`.
**Decision (engineering, 2026-12-03):** no contract change now; if it recurs, add a sentence to
the description that runs with the same name and different parents are separate.

## 2j. A version needed for an advisory, and the tools could not give it (Phase 9, 2026-12-03)

Phase 8's client re-check (CLIENTS.md, Q3) found `iCUEUpdateService` starting `cuepkg.exe` every
2.14 s, 281 times in 10 minutes, with `crashpad_handler.exe` exiting with code 9 every time. To
tell whether this was a known problem, the engineering team needed the installed iCUE version
to compare with a published advisory naming 5.9.105, and no tool could supply it: the tools
gave the program's path, company and description, not its version. The installed version is
5.54.46 (`iCUEUpdateService.exe` and `iCUE.exe`; `cuepkg.exe` is iCUE's package manager,
2.25.5; `--dump versions`, 2026-12-03). Compared part by part, 5.54 is newer than 5.9 (54 > 9),
which a comparison as text or as a decimal number gets wrong.

This prompted Phase 9's item 4: each program's file and product version, as text and as four
numbers, and its product name, in `process_detail`, `services_overview` and `startup_items`.
Building it found that without an application manifest Windows reports its own files as 6.2
(COLLECTOR_NOTES 15).

## 2k. The iCUE case with Phase 9's tools, and a client that looked in the wrong place (Phase 9, 2026-12-04)

**The scenario** (owner's wrap-up for `v0.9.0`): in a new Claude desktop chat, no tool named,
*"Why does iCUEUpdateService keep starting processes?"*, with the v0.9.0 build in both the
service and the client copy. Antigravity was not run (its quota until 2026-12-10).

**First answer: wrong on the main point.** Claude desktop called `services_overview` (twice),
`recent_events` (twice), `top_processes` (twice), `process_detail` and `startup_items`, and never
`history`. It used the **file version** (iCUE 5.54.46) and found the Manual start type, the
"iCUE Launcher" startup entry and the idle service, but it said it "watched for 10 seconds and
no processes started or stopped". At the same time `history metric=processes name=cuepkg.exe`
showed `iCUEUpdateService.exe` (pid 22648) starting `cuepkg.exe` 163 times in 5 min 49 s: every
2.15 s, each living 216-377 ms (median 230), all exit code 0.

**Cause: a description problem, not a reading error.** A `top_processes` window compares two
snapshots, so a 0.23 s process that starts and exits between them is in neither
`exited_in_window` nor the rows. Nothing in `top_processes` or `process_detail` said so; only
`history`'s description did.

**Fix (rule 7, owner 2026-12-04):** one sentence in `top_processes`, `process_detail` and the
`diagnose_slow_pc` playbook: they compare two snapshots, so a process between them is never seen;
an empty `exited_in_window` or no new row does not mean no process started; for starts and exits
use `history metric=processes`, with `name` for one program (`playbook.h`, `test_prompts`).

**Re-asked after the fix** (same question, new chat, service reinstalled about a minute before):
correct. It found the loop from `history` first: 18 starts of `cuepkg.exe` in 37 s, about every
2.16 s (about 1 700 an hour), each about a quarter of a second, exit code 0, with a `conhost.exe`
and a `crashpad_handler.exe` (exit code 9, "not sure that means anything crashed") per run; the
service pid 22648, iCUE 5.54.46, running since the day before; churn, not load; that the history
began only a minute earlier, so it could not say when the loop started. It called "most likely a
check that never reaches done" an inference, gave the user's own steps (restart the service,
repair or update iCUE, disable the service), and separately named VS Code's `docker.exe` loop
(FINDINGS 2g). It did not ask for the service's command line.

**Two limits found with it** (Issue: the next process's command line):
- **`cuepkg.exe` lives 0.21-0.23 s, every 2.14-2.15 s.** `include_command_line` reads a live
  process by pid, so by the time a client has a pid from `history`, that process is gone. Its
  arguments are not reachable.
- **A LocalSystem service's command line is not readable unelevated, and the elevated service
  never reads one** (by design, item 1): `process_detail pid=22648 include_command_line=true`
  returned `command_line` null with "OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) refused:
  access denied (Win32 error 5)". The substitute for a service's *configured* arguments is
  `services_overview include_arguments=true` (from the registry), which is not the running
  process's command line.

**For the playbook:** "is X starting processes?" is a `history metric=processes` question, never
a window question (rule 7).


## 2l. The 2.5GbE adapter linked at 100 Mbit/s: a forced setting ruled out (Phase 10, 2026-12-04)

**Seen** by the owner on 2026-12-04, and by `disk_net_activity` through the service at 14:15 UTC:
`Ethernet 3`, Realtek Gaming 2.5GbE Family Controller #3, connected at 100 000 000 bit/s each
way, where it had been 2.5 Gbit/s about a week earlier. The owner's theory: Windows Update
replaced the manufacturer's driver with Microsoft's (item 6).

**Measured** (owner, PowerShell 5.1, unelevated, 2026-12-04; no command was refused):
- `Get-NetAdapter`: LinkSpeed 100 Mbps, FullDuplex True.
- The driver's software key (`...\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0002`, found
  through `DEVPKEY_Device_Driver`): `NetCfgInstanceId` equal to the interface GUID,
  **`*SpeedDuplex` = 0 (auto-negotiation)**; the driver's list
  `Ndi\Params\*SpeedDuplex\enum` offers 0, 1, 2, 3, 4, 6 and **2500** (2.5 Gbit/s full duplex,
  a value given directly in Mbit/s as Learn's "Enumeration keywords" allows for 1 000 and
  above).
- The driver now installed: provider **Realtek**, version 10.80.20.407, dated 2026-04-07,
  `rt640x64.sys` (`Get-NetAdapter` and the same key agree).

**Verdict:** the speed is **negotiated, not forced**: auto-negotiation is on and the installed
driver offers 2.5 Gbit/s, so the setting does not explain 100 Mbit/s. What is left is the
cable, the port, or the device at the other end, or the negotiation itself. The installed
driver today is Realtek's own, so "Microsoft's driver is installed now" is not what this
shows; whether a different driver was installed in the week before is item 6's question
(the driver's history in the event log). **Answered in 2n: no; the driver was last installed on
2026-08-22.**

**The degraded link also decides the route** (owner's measurements, 2026-12-04, 14:38 UTC):
`Get-NetRoute`: two IPv4 default routes, `Wi-Fi 2` and `Ethernet 3`, each route metric 0 +
interface metric **35**, both automatic; no IPv6 default route; `Find-NetRoute` to 1.1.1.1 and
to 192.0.2.1 chose **`Ethernet 3`**. Microsoft's table of automatic metrics for Windows 10 and
later ("An explanation of the Automatic Metric feature for IPv4 routes", read 2026-12-04) gives,
for interfaces that are not wireless, 35 at 80-200 Mbit/s and **20 at 2-10 Gbit/s**; for wireless
ones, 25 at 2 Gbit/s and above, 30 at 500 Mbit/s-2 Gbit/s, 35 at 200-500 Mbit/s. So:
- at 100 Mbit/s the Ethernet link gets 35, the same as Wi-Fi's 35: **the degraded link is what
  produced the tie**. At 2.5 Gbit/s it would get 20, below anything Wi-Fi gets at any speed, and
  Ethernet would win outright;
- Windows broke the tie for `Ethernet 3`, so **new internet traffic uses the 100 Mbit/s link**
  while Wi-Fi was linked at 1.2 Gbit/s;
- one thing not explained: Wi-Fi's 35 is the wireless row for 200-500 Mbit/s, while it read
  1.2 Gbit/s when measured. Its rate changes from second to second (480-1 201 Mbit/s seen in
  Phase 9), and when Windows last set the metric is not known.
- **Seen since** (`--dump route`, 14:47 and 14:48 UTC, COLLECTOR_NOTES 32): at 14:47 Wi-Fi's
  metric was **30** (no tie; Windows and `Find-NetRoute` both chose `Wi-Fi 2`), at 14:48 **35**
  again (the tie; Windows chose `Ethernet 3`). So Wi-Fi's automatic metric moves between the
  wireless rows as its rate moves, and **which link carries new connections changes with it**:
  Wi-Fi while its metric is 30, the 100 Mbit/s Ethernet link while it is 35. Why the metric reads
  35 while the rate shown is 1.2 Gbit/s is still not known (an inference: Windows may set it from
  a rate it saw earlier).
- **And with the built tool** (v0.10.0 work, build `29f964a8b577a8fe`): 15:06:45 UTC in the
  front-end, a tie at 35, `Ethernet 3` preferred (Windows' pick, as `Find-NetRoute` at the same
  time); 15:07:45 through the service, Wi-Fi at **40** (the wireless row for 150-200 Mbit/s,
  while its rates read 360-432 Mbit/s), Ethernet 35, so `Ethernet 3` preferred by the metric with
  no tie. Three Wi-Fi metrics (30, 35, 40) within 20 minutes; the metric again behind the rate
  shown. 15:09:29 through the service: Wi-Fi back at **30** (1 201 Mbit/s), preferred by the
  metric, Ethernet 35.
- **In short (the measurement behind a description sentence, owner 2026-12-04):** Wi-Fi's
  automatic metric read **30, 35 and 40 within 20 minutes** (14:47-15:07 UTC), and **the preferred
  link changed with it**: Wi-Fi at 14:47 (30 against 35); a tie at 35 won by Ethernet at 14:48 and
  again at **15:06**; **Ethernet by the metric at 15:07** (Wi-Fi 40); Wi-Fi again at 15:09 (30).
  Claude desktop, asked at 15:09, called Wi-Fi the link "until that's fixed" (CLIENTS.md, Phase 10
  item 1): right for its moment, wrong as a lasting answer. So `disk_net_activity`'s description
  and its schema's `metric` text now say that automatic metrics follow each link's speed, that
  Wi-Fi's changes from moment to moment, and that the preferred link is true at the time of the
  reading (`WP_DESC_ROUTE_CHANGES`, checked by `test_prompts`; not a playbook rule).

**For the tools** (Phase 10 item 1): `speed_duplex` would have answered the "is it forced?"
question at once: `{"setting": "auto", "max_offered_mbps": 2500}` beside
`link_rx_bits_per_s` 100 000 000.

## 2m. The next `cuepkg.exe`'s command line cannot be read under the permission rules (Phase 10, Issue #43, 2026-12-04)

**Asked** (Issue #43): an opt-in way to get the command line of the next process started with a
given name, for `cuepkg.exe`, which lives about 0.23 s and starts every 2.15 s. Owner's conditions:
the front-end only, the limited right (`PROCESS_QUERY_LIMITED_INFORMATION`) only, bounded by the
window, never the service.

**Measured** (owner's PC, unelevated, `--dump nextproc name=cuepkg.exe`, 3 rounds of 10 s per
interval; the text of a command line is never printed, only stage, error, length and hash):

| Interval | CPU, share of one core | Starts caught | Command lines read |
|---|---|---|---|
| 25 ms | 22.5 % | 14 of 14 | 0 |
| 50 ms | 11.0 % | 14 of 14 | 0 |
| 100 ms | 7.6 % | 14 of 14 | 0 |
| 200 ms | 3.9 % | 14 of 14 | 0 |

- **Catching works:** 56 of 56 starts seen; within each round consecutive starts were 2.12-2.18 s
  apart, never about 4.3 s, so none was skipped. The latest sighting was 169 ms after the start at
  200 ms polling, 78 ms at 100 ms.
- **Reading does not:** all 56 reads were refused when opening the process, error 5 (access
  denied), in about 13 microseconds each. The parent of every `cuepkg.exe` was pid 22648,
  `iCUEUpdateService.exe`, hosting the `iCUEUpdateService` service in session 0 (`process_detail`
  through the service). A process a service starts runs under the service's account, and an
  unelevated program cannot open it, even with the limited right.

**Verdict:** under the owner's rules the case in #43 can never be answered. Issue #43 closed as
not possible under the permission rules; no tool added. Not taken: a watcher limited to programs
started in the owner's own session (no real case for it, and about 7.6 % of one core at 100 ms
polling), and letting the service read command lines (reverses a deliberate DESIGN decision).
`--dump nextproc` stays, to re-run the measurement. Details: COLLECTOR_NOTES 33.

## 2n. The 100 Mbit/s link: the driver has not changed since August (Phase 10, item 6, 2026-12-04)

**The question** (FINDINGS 2l, the owner's theory): did Windows Update replace the Realtek
adapter's driver in the week before the link dropped from 2.5 Gbit/s to 100 Mbit/s?

**Measured** (owner's PC, unelevated, 18:32 UTC; `--dump driver` from the device properties,
Learn's `DEVPKEY_Device_*` through `CM_Get_DevNode_PropertyW`; oracles `Get-NetAdapter` and
`Get-PnpDeviceProperty`, all agreeing):

| `Ethernet 3`, Realtek Gaming 2.5GbE Family Controller #3 | Value |
|---|---|
| Driver provider, version, file | Realtek, 10.80.20.407, `rt640x64.sys` |
| Driver date (the INF's DriverVer) | 2026-04-07 |
| **Last installed** (`DEVPKEY_Device_InstallDate`) | **2026-08-22 14:36:34 UTC** |
| First installed | 2025-05-15 01:28:32 UTC (when Windows was set up) |

Learn says the last-install time "changes for each successive update of the device driver",
naming Windows Update as one such update. The System log reaches back 51.7 days (35 007 events,
at its 20 MB limit) and, over the last 30 days, holds no Windows Update, UserPnp or Kernel-PnP
event naming Realtek, `rt640x64` or a network driver (Windows Update's 19, 20, 43 and 44 events
are there in their hundreds, for other updates).

**Verdict:** **the driver was not replaced**: the same Realtek driver has been installed since
2026-08-22, about 3½ months, through the week the link was still at 2.5 Gbit/s. With the
setting ruled out in 2l (auto-negotiation; 2 500 offered), what is left is the cable, the port,
the device at the other end, or the negotiation itself. The event log alone could not have
said this: the install is older than the log's reach.

**For the tools** (item 6a, contract pending): the last-install time beside the driver's
version answers "did the driver change?" in one call, from a source that outlives the event
log. Built-in Windows drivers all carry the date 2006-06-21 whatever their version (12 of the
15 network devices here): a convention, not their age.

**Addendum (2026-12-04, the instance-ID survey; confirmed by the owner through the installed
server):** the Realtek driver itself logged **two "Hardware IO error" events** (provider
`rt640x64`, event id 2) at **2026-11-29 15:33:35-36 UTC**, five days before this investigation.
Claude desktop found them on its own (CLIENTS.md, item 6 re-check); a first query by guessed ids
had missed them. A hardware I/O error from the adapter's own driver fits a fault in the cable,
the port, the device at the other end or the network chip, not a driver change. Whether 15:33 UTC
on Nov 29 is when the link fell to 100 Mbit/s is the owner's to say.

**Addendum (Phase 12, item 2, 2026-12-05): the 2026-11-29 timeline, corrected, and a full power
removal.** Earlier answers (and the Phase 12 client round) read the 10:26 event of 11-29 as a resume
from sleep. The System log's power events (`--dump boot`, measurement M4, `build\p12-batch4.md`;
local time, UTC-5) say otherwise:

| Local time, 11-29 | Event |
|---|---|
| 10:20:36 | full start (Kernel-General 12) |
| 10:26:06-10:26:48 | Shut down with Fast Startup (User32 1074 power off; Kernel-Power 42 asked S5, done S4), then **a Fast Startup power-on at 10:26:48** (Power-Troubleshooter 1, T6/E5) |
| 10:33:00-10:33:36 | sleep (Kernel-Power 42 S3), then **a resume from sleep at 10:33:36** |
| **10:33:35-36** | **the Realtek driver's two "Hardware IO error" events** (`rt640x64`, id 2): the same second as the wake from sleep, 7 minutes after the Fast Startup power-on |
| 10:35:39-10:36:04 | a restart (no User32 1074), full start at 10:36:04 |
| between 10:36:14 and 10:38:51 | **the unexpected shutdown**: recorded at the next full start, 10:38:51 (Kernel-Power 41 at 10:38:56, EventLog 6008 at 10:39:03) |

The hardware I/O errors coincide with a wake from sleep that followed a Fast Startup power-on.
**A lead, not a cause**: the log shows the order of events, not what caused the adapter's errors or
the shutdown.

**A full power removal (the owner, 2026-12-05 13:45 local):** a full shutdown (Shift + Shut down), the
PC's power removed for 30 seconds, then started. `Ethernet 3` came back at **2 500 Mbit/s in both
directions** (it had been at 100 since 2026-11-29); its default route metric went from 35 (tied with
Wi-Fi) to 20 (preferred, not tied); the driver is unchanged. So **the cable and the router port were not
the cause**: the adapter was held in a state that restarts, sleep and Fast Startup did not clear and a
full power removal did. Why it did is not measured here. Whether it recurs after a later sleep or Fast Startup is not known
yet. This start is a new full start at about 13:41 local; `uptime_s` read 261 s at 13:45.

## 2o. The 100 Mbit/s link: no loss and lower latency than Wi-Fi (Phase 11, item 1a, 2026-12-04)

**The question** (engineering team): with `Ethernet 3` still linked at 100 Mbit/s after the
2026-11-29 "Hardware IO error" events (2l, 2n), does it lose packets or add latency compared
with `Wi-Fi 2`, towards the gateway and towards the internet?

**Measured** (owner's PC, unelevated, 2026-12-04 22:12 UTC; `--dump ping target=1.1.1.1
count=4`, each request bound to the interface's own address; oracle `ping -n 10 -S` with the
interface's address, summary lines only; COLLECTOR_NOTES 35). Both interfaces reach the same
gateway address. Times are Windows' RoundTripTime, whole milliseconds; the dump's call time,
by the steady clock, in brackets.

| Bound to | Gateway: min / median / max, loss | 1.1.1.1: min / median / max, loss |
|---|---|---|
| `Ethernet 3` (100 Mbit/s), dump | 0 / 0 / 0 ms, 0 % (0.5-0.6 ms) | 11 / 11 / 12 ms, 0 % |
| `Ethernet 3`, oracle | min 0, avg 0, max 1 ms, 0 % | min 11, avg 11, max 12 ms, 0 % |
| `Wi-Fi 2`, dump | 1 / 1 / 5 ms, 0 % (1.5-5.6 ms) | 12 / 12 / 13 ms, 0 % |
| `Wi-Fi 2`, oracle | min 1, avg 1, max 4 ms, 0 % | min 12, avg 14, max 26 ms, 0 % |

**Verdict:** at light load the degraded link loses nothing and is faster and steadier than
Wi-Fi, to the gateway and to the internet. Whatever happened on 2026-11-29 limits its speed,
not its latency or its reliability. Its speed under load is a throughput question (tier 3, not
in this phase) and is not measured here. The pings were 32-byte requests a few hundred
milliseconds apart: a link that drops packets only under load would not show it in this test.
