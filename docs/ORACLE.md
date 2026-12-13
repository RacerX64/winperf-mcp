# Oracle comparisons and tolerances

Written **before** any comparison was run (Phase 2, 2026-11-26), so the limits are not
tuned to whatever the first run happened to produce. If a limit has to change after a
run, the change is recorded below with the measured numbers and the reason.

## Why numbers differ at all

Two tools never sample at exactly the same instant, and Windows itself updates some
counters only at clock interrupts (about every 15.6 ms). So each figure gets a tolerance
that allows for:

- **Window misalignment.** The oracle and `--dump` run the same window length but start a
  few milliseconds apart.
- **CPU-time granularity.** Process and thread CPU times can lag by one clock tick at each
  end of a window: up to ±2 × 15.6 ms. Over a 3 s window that is about ±1% of one core.
- **Point-in-time values.** Memory and handle counts move continuously; two reads a few
  milliseconds apart differ for busy processes.

## The oracle

`tests/oracle/` uses PowerShell, never at run time (DESIGN.md D6). For process figures it
reads the PDH `Process` counter set through .NET (`PerformanceCounterCategory.ReadCategory`,
the whole set in one call), which is a different Windows path from the
`NtQuerySystemInformation` call the server uses. Rates are computed by .NET's
`CounterSample.Calculate`, i.e. by Windows' own formula for each counter type:

| Our field | Oracle counter |
|---|---|
| `cpu_pct_of_one_core` | `\Process(*)\% Processor Time` (already "of one core") |
| `private_ws_bytes` | `\Process(*)\Working Set - Private` |
| `commit_bytes` | `\Process(*)\Private Bytes` |
| `handles` | `\Process(*)\Handle Count` |
| (matching key) | `\Process(*)\ID Process` |

How the windows are lined up: the dump reports its window's start and end as raw FILETIME
values (`window_start_filetime`, `window_end_filetime`), and every PDH sample carries its
own FILETIME timestamp. The script prints both windows and the skew at each end. If either
end differs by more than 100 ms (`-MaxSkewMs`), the CPU comparison is not made for that
attempt; the script shifts its readings by the measured skew and retries, up to three
times. If no attempt lines up, the run is **inconclusive** (exit code 2), not passed.

Which processes are compared: those we report as `steady` that appear, by PID, in all four
PDH readings. Processes are matched by the PDH `ID Process` counter, never by instance name
(PDH instance names such as `chrome#3` are renumbered when processes exit). A PID that
appears twice in one PDH reading is ambiguous and skipped.

**Steady and bursty (CPU only).** The oracle also reads the counters one third and two
thirds into the window. A process is *steady* when the rate in each third is within the CPU
limit of its whole-window rate; otherwise it is *bursty*. Bursty processes are listed with
both values but not judged, because no two tools can agree on a load that changes faster
than they can line up their windows.

## Tolerances

| Figure | Pass if | Applies to |
|---|---|---|
| Spinner `cpu_pct_of_one_core` | 90 ≤ value ≤ 102 | the spinner, 3 s window |
| Spinner `hottest_thread_pct` | 90 ≤ value ≤ 102 | the spinner |
| Spinner `cpu_pct_total` | within ±10% of `100 / logical_processors` | the spinner; N read from the OS by the test, not from our output |
| Process `cpu_pct_of_one_core` | \|ours − oracle\| ≤ max(2.0, 10% of oracle) | the spinner, and every steady process |
| `private_ws_bytes` | \|ours − oracle\| ≤ max(1 MiB, 2%) | every matched process |
| `commit_bytes` | \|ours − oracle\| ≤ max(1 MiB, 2%) | every matched process |
| `handles` | \|ours − oracle\| ≤ max(10, 2%) | every matched process |
| Window | `window_ms_actual` within [requested − 10, requested + 100]; `spinner_e2e` measures once more when the first is over the upper limit (never under the lower), and the second must be within (C6, owner 2026-12-03; COLLECTOR_NOTES 28) | every dump |
| System `cpu.total_pct` | \|ours − oracle\| ≤ 3.0 points | oracle `\Processor Information(_Total)\% Processor Time`, same window |
| System `memory.available_bytes` | \|ours − oracle\| ≤ max(64 MiB, 2%) | oracle `\Memory\Available Bytes` |
| System `memory.commit_bytes` | \|ours − oracle\| ≤ max(64 MiB, 1%) | oracle `\Memory\Committed Bytes` |
| System `memory.commit_limit_bytes` | \|ours − oracle\| ≤ 0.1% | oracle `\Memory\Commit Limit` |
| System `memory.total_bytes` | ≥ 95% of oracle and ≤ oracle | oracle `Win32_ComputerSystem.TotalPhysicalMemory` (via `Get-CimInstance`, test only) |

| Cores: count | `core_count` = logical processors (Node's count) | `stdio_e2e` |
| Cores: required fields | `total/user/kernel/dpc/interrupt_pct` present and in 0–100 on every core | `stdio_e2e` |
| Cores: two paths agree | \|PDH `_Total` % Processor Time − `GetSystemTimes` total\| ≤ 3 points, same 2 s window | `stdio_e2e`, in-dump `cross_check` |
| System: memory lists | \|standby + free/zero − `available_bytes`\| ≤ max(64 MiB, 2%) | `stdio_e2e` (GetPerformanceInfo documents available = standby + free + zero) |

| Events: groups exist | every group we report exists in the oracle (same log, provider, id) | `compare_events.ps1`, oracle `Get-WinEvent` over exactly [query time − minutes_back, query time] |
| Events: count | \|ours − oracle\| ≤ max(2, 1%) per reported group | same (edge events at the window start) |
| Events: newest time | `last_utc` within 1 ms of the oracle's newest `TimeCreated` | same |
| Events: newest level | equal | same |
| Events: sample message | identical after the server's cleaning rules for ≥ 90% of groups where either side has a message | same; providers whose message resources fail to load differ |
| Events: shape | groups ≤ `top_n`; no control or invisible characters in messages; ≤ 300 characters | `stdio_e2e` |

System memory moves by tens of megabytes per second on a busy machine, hence the 64 MiB
floor. The `total_bytes` bound is one-sided so that a different definition of "total"
(installed versus usable by Windows) shows up as a failure only if ours is larger.

### GPU (Phase 4; proposed 2026-11-28, **before any comparison**; approved by the owner 2026-11-28)

Three oracles, and what each can and cannot show:

| Oracle | What it shows | What it cannot |
|---|---|---|
| `Get-Counter` on the same `\GPU Engine(*)` counters, same window | that our summing and parsing are right | anything about the counters themselves: same source, so it **only checks our arithmetic** |
| Task Manager, Performance → GPU and the Details tab's GPU column | the definition: its Utilization is the busiest engine (checked 2026-11-28: 26% = max(3D 25%, Video Decode 26%)) | a number over our window: it shows the last one-second instant, so a fluctuating load cannot be averaged by eye |
| `nvidia-smi` sampled every 500 ms over the same window (`-lms 500`, timestamps), averaged | an independent source (the driver, not Windows' scheduler) | the same definition: NVIDIA's GPU utilization is the share of time "one or more kernels was executing", i.e. the graphics/compute engine, and video decoding is a separate engine with its own figure |

So each NVIDIA figure is compared with the engine it measures, not blindly with
`busiest_engine_pct`:

| Figure | Pass if | Load |
|---|---|---|
| ours vs `Get-Counter`, every engine and process | \|ours − oracle\| ≤ 0.5 points | both loads (same source; the margin is rounding and a few ms of window offset) |
| `busiest_engine_pct` vs `nvidia-smi utilization.gpu` | \|ours − oracle\| ≤ 15 points | the 3D load (WebGL demo), where 3D is the busiest engine |
| `VideoDecode` engine `pct` vs `nvidia-smi utilization.decoder` | \|ours − oracle\| ≤ 10 points | the 4K video |
| per-process `gpu_pct` vs Task Manager's GPU column | same busiest engine type; value within ±10 points of a reading taken during the window | both loads; a sanity check, not a measurement |
| `dedicated_used_bytes` vs Task Manager "Dedicated GPU memory" | within 0.1 GiB of its figure (Task Manager writes GiB as "GB") | both |
| vendor `temp_c`, `fan_pct`, `power_w`, clocks vs `nvidia-smi` (`temperature.gpu`, `fan.speed`, `power.draw`, `clocks.gr`, `clocks.mem`) | temp ±2 °C, fan ±5, power ±max(5 W, 10%), clocks ±5% | idle and load |

Why these margins: `nvidia-smi` samples every 1/6 s to 1 s depending on the product, our
window is a scheduler time integral, and the two definitions differ (kernel or decoder busy
versus engine time-slices). 15 points for the 3D engine and 10 for the decoder, whose
definition is closer, catch a wrong engine or a summing error while allowing for that.
Field names and definitions confirmed from `nvidia-smi --help-query-gpu` on the owner's
machine (2026-11-28): `utilization.gpu` "one or more kernels was executing on the GPU",
`utilization.decoder` "... on the Decoder Engine", both over "between 1 second and 1/6
second depending on the product"; `power.draw` "for the entire board ... average power draw
over 1 sec" on Ampere and newer, "accurate to within +/- 5 watts", which is why the power
margin has a 5 W floor (changed from a flat 10% before any comparison, same day);
`fan.speed` the *intended* speed in percent of the maximum noise-tolerance speed, "may
exceed 100%".

## Running the comparisons

Unattended: no prompts; exit code 0 pass, 1 a limit exceeded, 2 inconclusive. Each writes a
report to `build\oracle-processes.txt` / `build\oracle-system.txt`. Defaults use the
release build; pass `-Exe` and `-Spinner` for another one.

```
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_processes.ps1
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_system.ps1
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_events.ps1
```

Local only for now (owner's decision, 2026-11-26); written so a manual CI job can call them.

A comparison run passes when every judged figure is within its limit: the spinner, every
steady process's CPU, and the memory and handle counts of every matched process. The only
processes left out of the memory and handle checks are the two measuring instruments, the
oracle's own PowerShell and the winperf-mcp dump, whose memory changes while they measure.

Why the spinner's lower bound is 90 rather than 98: the CI runner is a shared virtual
machine, and a spinner can lose a few percent to other load. The upper bound allows the
two clock-tick lags described above.

### A starved CI runner (Phase 13, step 0; owner, 2026-12-07)

`spinner_e2e` failed on CI six times in about 306 build jobs (2026-11-26 to 2026-12-07), each
time on a 2-processor runner whose second processor was largely taken by something else:
Windows servicing (`TiWorker.exe` 36 and 44 % of one core), an antivirus update
(`svchost.exe` 89 % with `MsMpEng.exe` and `MpSigStub.exe`), a busy `svchost.exe` (48 %). The
failures came at five different stages (the spinner's share, the window twice, the spinning
thread's life, the helper's start, the MCP child's 30 s), so no single timer explains them. In
the five with a reading, the idle share of the whole machine in the test's first window was
0 to 24.2 %; with only the spinner on two processors it is about 37 to 50 %.

The rule (`tests/e2e/spinner_retry.mjs`, run by `tests/e2e/spinner_run.mjs`):

- **On CI only** (`GITHUB_ACTIONS=true`, which GitHub sets in every step). On the owner's PC
  the whole test is never run twice: the local three-preset build is the gate.
  `spinner_retry_rule` tests that the path is off without the variable.
- **Only on the reading, never on the failure alone:** the run failed *and* the idle share
  printed for its first window was under **30 %**. A missing reading allows nothing. A
  failure on a machine that was not starved fails at once.
- The test then waits until one 3 s window shows 30 % idle or more, for at most 2 minutes,
  and runs once more, whole, with the same limits. If the machine stays starved, or the
  second run fails, the test fails.
- Each retry is one line in `build\<preset>\spinner_retries.txt`, naming the reading, the
  busiest other processes and the checks that failed. CI shows it as a warning on the run
  and in the run's summary.
- **The idle share is printed on every run, pass or fail**, and kept in
  `build\<preset>\spinner_reading.txt`, which CI prints in the step "Spinner reading".
- **The 30 % line is provisional.** After about 30 CI runs the readings go to the owner with
  a proposed line. **More than about one run in ten retrying is a finding for the owner**,
  not something to tune.
- What it accepts: a fault that shows only under load, and only sometimes, passes on the
  second run. It still appears as a warning naming the failed check; the same check
  recurring in the warnings is the signal to investigate.

C6's second window measurement (table above) is unchanged and applies on every machine.

## Collector cost

Recorded from `cost_ms` / `cost_us` in the dump output (CPU time of our own process for
the whole dump, excluding the time it sleeps through the window):

| Machine | Collector | Processes / threads | cost | Date |
|---|---|---|---|---|
| owner, i7-13700F, 24 logical, debug build | `processes`, 2 s, unelevated | 471–473 / 10 968–10 978 | 31 ms (31 250 µs) | 2026-11-26 |
| same, elevated | `processes`, 2 s | 475 / – | 31 ms | 2026-11-26 |
| same, release build | `processes`, 3 s (spinner test) | 481 / 11 402 | 31 ms (31 250 µs) | 2026-11-26 |
| same, debug build | `system`, 2 s | – | 0 ms (below one 15.6 ms tick) | 2026-11-26 |
| same, debug build | `system`, 2 s, with the PDH memory lists | – | 188 ms (187 500 µs) | 2026-11-26 |
| same, debug build | `cores`, 2 s, 14 PDH counters × 24 cores | – | 156 ms (156 250 µs) | 2026-11-26 |

Opening a PDH query and adding counters is the expensive part (`system` went from 0 to
188 ms when it gained one). Per-call cost at this level is acceptable for `--dump`, not
for an MCP tool called repeatedly: Phase 3 tools keep their PDH queries open between
calls (docs/STATUS.md).

Each snapshot call took 5.3–5.5 ms (`snapshot_call_ms_*`). The cost reading is coarse:
31 250 µs is exactly two 15.625 ms ticks, because `GetProcessTimes` (used for `cost_ms`)
only advances at the Windows clock tick. So "31 ms" means "between about 16 and 47 ms",
for debug and release alike; the two builds cannot be told apart at this resolution.
A finer measurement (thread cycle counts, or averaging many dumps) is a Phase 2 to-do.

## Results

| Date | Run | Result |
|---|---|---|
| 2026-11-26 | `spinner_e2e`, owner's machine, debug build, 24 logical | `cpu_pct_of_one_core` 98.49, `hottest_thread_pct` 98.49, `cpu_pct_total` 4.104 (expected 4.167 ± 10%), `window_ms_actual` 3014: **pass** |
| 2026-11-26 | `spinner_e2e`, debug build, after the Idle fix | 100 of one core, 4.167 total, window 3016: **pass** |
| 2026-11-26 | `spinner_e2e`, release build | 99.84 of one core, 4.16 total, window 3021: **pass** |
| 2026-11-26 | `spinner_e2e`, asan build | passed (numbers not captured) |
| 2026-11-26 | `spinner_e2e`, CI run 45902664985, release, 2 logical, spinner at normal priority | 78.69 of one core, 39.344 total: **fail** (contention; see "Changes" below) |
| 2026-11-26 | `spinner_e2e`, CI run 45905083920, 2 logical, spinner at high priority | debug 99.89 / 49.947, asan 99.35 / 49.676, release 99.33 / 49.667: **pass** (also passed, numbers not logged: run 45903469248, two attempts) |
| 2026-11-26 | `compare_processes.ps1`, owner's machine, release build, 24 logical, unelevated | aligned on attempt 3 (skew 59/62 ms); spinner 98.13 ours vs 98.52 oracle; 463 steady processes, 0 outside the CPU limit; 12 bursty (ours and oracle still within 0.6 of each other); 475 processes × 3 memory/handle figures, 0 outside the limits: **pass** |
| 2026-11-26 | `compare_system.ps1`, same | aligned on attempt 1 (47/62 ms); CPU 9.78 vs 9.12; available, commit within a few MB; commit limit and total exact; `accounted_pct` 100.11: **pass** |
| 2026-11-26 | `--dump cores`, owner's machine, debug | 24 cores, `degraded` empty (all 14 counters present); `cross_check` PDH 8.50 vs GetSystemTimes 8.46 |
| 2026-11-26 | `stdio_e2e` memory lists, debug / release | pass (debug reading: standby + free/zero 5.636 GB vs available 5.668 GB, 32 MB apart) |
| 2026-11-26 | `stdio_e2e` memory lists, asan | **fail**: 5.397 GB vs 5.576 GB, 179 MB apart (limit 112 MB). Cause: the PDH query was opened *after* the second GetPerformanceInfo read, so 100+ ms of setup separated the two readings while memory was moving fast (83% in use). Fixed by opening the query before the window; limit unchanged |
| 2026-11-27 | `compare_events.ps1`, owner's machine, release build, 120 minutes, System + Application, all levels | 58 events, 15 groups: all 15 exist in `Get-WinEvent`; counts, newest times and levels all match; 15/15 messages identical after cleaning: **pass** |
| 2026-11-27 | `stdio_e2e` (events, cores at 2 s), debug / asan / release | pass; debug three times in a row |
| 2026-11-27 | `system_snapshot` hard faults under a file-reading load (`Get-FileHash` over E:, a USB SSD), 10 s window, release build, vs Resource Monitor | ours: `hard_faults_per_s` 1 550.3, `pages_input_per_s` 47 080.3, the reading `powershell.exe` at about 192 MB/s in `top.io`. 47 080 pages × 4 KiB = 193 MB/s: the counters account for the process's reads exactly. Resource Monitor's Hard Faults/sec chart peaked off its 100 scale and counts process page faults, not the file cache's reads, so it is not the same quantity. Conclusion: Page Reads/sec includes cached file reads, as its explain text says; descriptions corrected so a model does not call this paging: **pass, with the meaning recorded** |
| 2026-11-27 | `--dump access`, release build, unelevated vs elevated (Phase 3 acceptance: `image_path` coverage) | unelevated: 309 of 482 processes opened with `PROCESS_QUERY_LIMITED_INFORMATION`, `image_path` for all 309 (64% of processes); 172 refused with error 5 (165 in session 0), pid 0 error 87. Elevated: 485 of 486 opened, `image_path` for 480 (99%): the 5 others are minimal processes (error 31), plus pid 0. Details: COLLECTOR_NOTES section 7 |
| 2026-11-27 | `compare_events.ps1` after `text_clean` (Phase 3: Unicode 18.0.0 Cf, C1 controls, strict UTF-8), release build, 120 minutes | 150 events, 17 groups: all exist; counts, newest times and levels all match; 16/17 messages identical (94%, limit 90%). The one difference: `Application/RemotePCService/0`, ours `null` (provider message text not loadable) vs oracle empty string; both mean "no message", not a cleaning difference: **pass** |
| 2026-11-26 | `compare_elevation.ps1`, debug build | 469 processes compared, 0 fields present in only one run, `degraded[]` empty in both: **pass** |

## Side effects of the oracle itself

Reading the whole PDH `Process` set through .NET (`compare_processes.ps1`) makes Windows
load every registered counter provider. On the owner's machine one of them (`WmiApRpl`)
fails to open, and Perflib logs warning **1008** in the Application log each time
(9 entries between 22:52 and 22:55 on 2026-11-26, exactly the minutes the processes
oracle ran). This is the test instrument, not the server: winperf-mcp only adds the
specific counters it needs. Anyone reading the event log after an oracle run should
expect these.

## Changes to these limits

- 2026-11-26, **before the first comparison run** (owner's specification for the oracle
  scripts): CPU limit applied to the spinner and steady processes, bursty processes
  reported separately (was: processes with oracle ≥ 5); memory and handle limits applied
  to every matched process with no "moving" exemption, and the 95% pass rule replaced by
  "every judged figure"; windows lined up by timestamp with a 100 ms skew limit; PID
  matching through `ID Process`. No limit values changed.

- 2026-11-27, cores cross-check: the **test window** changed from 500 ms to 2000 ms; the
  3-point limit did not change. A 500 ms run failed at 5.3 points. Measured on the owner's
  machine, 5 runs each:

  | Window | PDH − GetSystemTimes (points) | Read offsets |
  |---|---|---|
  | 500 ms | +1.11, −2.06, −2.21, −0.12, +0.05 (and +5.32 in the failed run) | 0.29–1.76 ms |
  | 2000 ms | +0.12, −0.18, −0.56, −0.13, −0.45 | 0.27–0.58 ms |

  The two sources are read within 2 ms of each other, so alignment is not the cause; the
  difference has no consistent sign, so it is not a difference of definition; and it
  shrinks about four-fold when the window grows four-fold. That is clock-tick granularity
  (about 15.6 ms per processor at each end of the window), which a 500 ms window cannot
  average out. The comparison is only meaningful over a longer window.

One CI observation that did **not** change a limit:

- 2026-11-26, CI run 45902664985 (release job, runner with **2** logical processors):
  spinner at 78.69% of one core, 39.344 `cpu_pct_total`. The measurement was
  self-consistent (hottest thread = process total; total = 78.69 / 2); the spinner
  simply did not get a whole core, because other work ran on a 2-processor machine. The
  previous run on the same runner type passed. Response: the spinner now runs at high
  priority so the test's setup ("one thread owns one core") holds, and a failing run
  prints the other busy processes from the same window. Limits unchanged.

## disk_net_activity (Phase 4)

Tolerances, recorded on 2026-11-28 before any comparison was made. Task Manager samples
once per second and its graph is read by eye, while the tool averages over its whole
window, so these tolerances are loose and checks against it are sanity checks only.

- **Network rx/tx** against Task Manager's Ethernet receive/send during a steady
  download: within ±15% of Task Manager's reading for the same seconds. Task Manager
  shows Mbps; the tool's bytes/s × 8 / 10^6 converts.
- **Disk** against Task Manager's disk page during a file copy: read and write speed
  within ±15%; active time against `busy_pct` within ±15 points; average response time
  against `latency_ms` within ±1 ms or ±50%, whichever is larger (a copy's latency moves
  fast).
- **Get-Counter** on the same `\PhysicalDisk(*)` counters only checks our arithmetic.

### disk_net_activity results (2026-11-28, owner's PC, release build through Claude desktop)

Each tool reading is a window average. Each Task Manager reading is the single second
shown when the screenshot was taken, right after the call. That timing difference is why
the limits above are loose.

- **Network, browser download, 5 s window:** Ethernet 3 rx 92.6 MB/s = 741 Mbps. Task
  Manager's graph ran 450–850 Mbps over the same seconds, and the owner read 700–850
  Mbps. Against the middle of the owner's range (775 Mbps) that is −4%: **pass**. Task
  Manager's network figures are decimal megabits.
- **Disk C:, copying a 5 GB file five times (10 s window):**

  | | Tool | Task Manager | Result |
  |---|---|---|---|
  | Write | 623.8 MB/s = 594.9 MiB/s | 594 "MB/s" | **pass**, 0.2% |
  | Read | 711.3 MB/s = 678.3 MiB/s | 592 "MB/s" | **pass**, +14.6% |
  | Busy / active time | 100% | 100% | **pass** |
  | Latency / average response time | 5.4 ms | 6.8 ms | **pass**, −21% |

  - Task Manager's disk "MB/s" are **MiB/s** (2^20 bytes): the write figures agree to
    within 0.2% only in those units. The tool reports bytes per second.
  - The read figure is the closest to its limit. A copy's reads run ahead of its writes
    early on, so a single late second reads lower than the window average.
- **Disk C: during the download (low load):** this is not a pass. Write 87.7 MB/s (window)
  against 145 MB/s (one later second), which the graph shows swinging 60–150 MB/s. Latency
  0.68 ms against Task Manager's 3.0 ms, a gap too large to put down to timing alone. Task
  Manager does not say where its response time comes from. Under heavy load the two agree
  (above), so the gap is recorded rather than explained.
- **Disk D: (HDD) during the copy:** 10.7% busy and 13 ms latency, against Task Manager's
  16% active time. That is within the busy limit, though nothing was deliberately loading
  D:.
- **Per-process I/O is not disk traffic.** During the download, chrome.exe wrote 81.9 MB/s
  and NortonSvc.exe read 81.5 MB/s (scanning), while C: received 43–88 MB/s of writes.
  During the copy, powershell.exe's 664 MB/s each way matches the disk.

### Disk latency at light load (Phase 5; written 2026-11-28, **before any comparison**)

Phase 4 left one gap open: during a browser download, C: read 0.68 ms in
`disk_net_activity` against 3.0 ms in Task Manager, while the two agreed under a heavy
copy. Three sources, and what each one measures:

| Source | Definition | Where it is timed |
|---|---|---|
| ours: `latency_ms` | `\PhysicalDisk(*)\Avg. Disk sec/Transfer` over the window: total time of the I/Os that completed, divided by their number (PERF_AVERAGE_TIMER, so a mean **per I/O**). `read_latency_ms` and `write_latency_ms` are the same for reads and writes only. | the partition manager (partmgr.sys) timestamps each request on its way down and on completion: below the file system and any filter driver (Microsoft's "Measuring disk latency with Windows Performance Monitor" and "Disk performance internals" blog posts, read 2026-11-28) |
| Task Manager: "Average response time" | **not documented by Microsoft.** A third-party support answer (Paessler, 2020) says it is the plain mean of the average read time and the average write time, not weighted by how many of each there were. Not confirmed. | unknown; shown per second |
| `tests/diskload` (new) | the program's own mean time per I/O, at a fixed light rate, one I/O in flight, cache bypassed | around each `ReadFile` / `WriteFile` with `QueryPerformanceCounter`: in the application, so it includes the file system and filter drivers (antivirus) above the partition manager. It reads no counter, which makes it independent |

Why a light load can split them: if most I/Os in a second are fast writes and a few are
slow reads, the per-I/O mean (ours) is close to the write time, while an unweighted
mean of the two averages sits halfway to the read time. Under a long copy, reads and
writes are similar and the two definitions agree, which fits what Phase 4 saw.

Procedure: `diskload` at 50 I/Os per second for 60 s, in `read` mode and then in `mix`
mode, with nothing else heavy running. During each run: `disk_net_activity` (5 s
windows, about ten calls), a `Get-Counter` log of C:'s `Avg. Disk sec/Read`, `sec/Write`,
`sec/Transfer`, `Disk Reads/sec` and `Disk Writes/sec` every second, and ten Task Manager
readings of C:'s "Average response time", each with the second it was read.

Tolerances:

| Comparison | Pass if | What it shows |
|---|---|---|
| ours vs `Get-Counter` `sec/Transfer`, same window | \|ours − oracle\| ≤ max(0.05 ms, 5%) | our arithmetic only (same counter) |
| ours vs `diskload`, `read` mode | 0.5 × diskload ≤ ours ≤ diskload + 0.05 ms, per 5 s window; "ours" is `read_latency_ms` (see below) | ours measures real per-I/O latency; it may be lower than the application's figure (filters above the disk), never clearly higher |
| a candidate definition vs Task Manager | for at least 8 of the 10 readings, \|candidate − Task Manager\| ≤ max(0.2 ms, 15%), with the candidate computed from the `Get-Counter` log for the same second | that candidate is Task Manager's definition |

**Clarification, 2026-11-28, before any `diskload` figure was read:** in `read` mode the
program issues only reads, while other programs keep writing (the first log showed 15-90
writes/s from the rest of the system). So the `diskload` row compares `read_latency_ms`,
not `latency_ms`, which mixes those writes in. This was decided after the first per-second
`Get-Counter` log (below) and before `diskload`'s own figures or any tool reading; both
fields are reported either way.

First attempt (2026-11-28 18:16-18:17 UTC, `read` mode): only the `Get-Counter` log was
captured; no `disk_net_activity` reading, no `diskload` output and no Task Manager
reading, so nothing could be judged. What the log showed, for the record: over the 59
steady seconds, C: `sec/Read` 0.11-0.20 ms (about 0.13 typical) at 49-66 reads/s;
background writes 8-290/s at about 0.02 ms (with spikes to 0.7). At this load (b), the
unweighted mean, comes out *lower* than (a), because the writes are the fast kind. So (b)
alone cannot explain a Task Manager figure of 3 ms. The run is repeated with
`tests\oracle\disk_latency_run.ps1`, which captures all four sources together.

Second attempt (2026-11-28 18:24-18:26 UTC, `read` mode, `disk_latency_run.ps1`, build
0.4.0 + Step 0 changes): `diskload` 7 500 reads, mean 0.206 ms, max 5.6 ms; ten `--dump
disknet` 5 s windows; the Task Manager prompts were answered with Enter only, so **the
Task Manager comparison is still open**.

| Window (UTC start) | `read_latency_ms` | `diskload` mean, same seconds | diskload row | `latency_ms` | `Get-Counter` sec/Transfer, I/O-weighted | arithmetic row |
|---|---|---|---|---|---|---|
| 18:24:41 | 0.131 | 0.201 | pass | 0.101 | 0.106 | pass |
| 18:25:34 | 0.191 | 0.236 | pass | 0.148 | 0.311 | **fail** (see below) |
| 18:25:46 | 0.141 | 0.210 | pass | 0.080 | 0.075 | pass |
| 18:25:53 | 0.143 | 0.184 | pass | 0.115 | 0.112 | pass |
| 18:25:59 | 0.166 | 0.195 | pass | 0.114 | 0.115 | pass |
| 18:26:06 | 0.127 | 0.191 | pass | 0.078 | 0.077 | pass |
| 18:26:12 | 0.138 | 0.193 | pass | 0.076 | 0.076 | pass |
| 18:26:18 | 0.136 | 0.189 | pass | 0.097 | 0.102 | pass |
| 18:26:24 | 0.138 | 0.208 | pass | 0.088 | 0.088 | pass |
| 18:26:30 | 0.147 | 0.212 | pass | 0.078 | 0.076 | pass |

- **diskload: 10 of 10 pass.** Ours is 0.03-0.07 ms below the application's figure every
  time, as expected: the program's time includes the file system and filter drivers above
  the partition manager. So at a light, clean load `latency_ms` measures real per-I/O
  latency, about 0.1-0.2 ms on this NVMe, nowhere near 3 ms.
- **Arithmetic: 9 of 10 pass.** The failing window starts at 18:25:34.8, right after the
  `--dump` process itself started. The log's 18:25:35 second (1.0 ms per transfer, reads at
  1.5 ms, 187 reads/s) holds that start-up burst, which falls just before our window opens
  (the PDH set is opened first, then the window starts). The log's seconds are lined up to
  ±1 s, too coarse to separate them. Recorded as a failure under the written rule, with this
  explanation; the limit is not changed. Side note: a `--dump` run's own start-up shows on
  the disk for about a second.
- The diskload alignment is also ±1 s (its per-second lines against the window's start).

Third attempt, the one that counts (2026-11-28 18:29-18:33 UTC, `read` then `mix`, ten
readings each, Task Manager typed in at each prompt). Task Manager shows one decimal, so
its readings are 0.1-0.4 ms to ±0.05.

| | `read` mode | `mix` mode |
|---|---|---|
| `diskload` (application side) | reads 0.210 ms mean | reads 0.210, write-through writes 0.160 ms mean |
| ours `read_latency_ms` / `latency_ms` | 0.118-0.149 / 0.079-0.108 | 0.129-0.221 / 0.059-0.157 |
| Task Manager "Average response time" | 0.1-0.2 (eight readings 0.2) | 0.2-0.4 (six readings 0.3) |
| ours vs `diskload` | **10 / 10 pass** | **10 / 10 pass** |
| ours vs `Get-Counter` (arithmetic) | **10 / 10 pass** | **10 / 10 pass** |
| candidate (a) per-I/O mean vs Task Manager | 10 / 10 within the limit | **2 / 10** |
| candidate (b) unweighted mean | 10 / 10 | **2 / 10** |
| candidate (c) mean over kinds present | 10 / 10 | **2 / 10** |

**Result: none of the candidates is Task Manager's definition.** In `read` mode all three
fall within the 0.2 ms floor of the limit, so that run cannot tell them apart; in `mix`
mode, where Task Manager read 0.2-0.4 ms against 0.05-0.13 ms for every candidate, all
three fail. Task Manager's figure ran 2 to 4 times every counter-based mean of the same
second, and above even the application's own timing in `mix` mode. That is the same
direction and about the same ratio as Phase 4's 3.0 vs 0.68 ms. Microsoft does not
document how Task Manager computes it, and these runs do not reveal it.

What is established: our `latency_ms` and `read_latency_ms` are the partition manager's
per-I/O mean, they agree with `Get-Counter` (20 of 20), and they sit just below an
application's own timing of the same I/Os (20 of 20), which is what a per-I/O latency
measured below the file system should do. **Decision recorded:** the tools keep the
per-I/O mean, and TOOLS.md and the `disk_net_activity` description say that Task
Manager's "Average response time" uses an undocumented definition that reads several
times higher at light load. Not a tolerance change; the difference stays recorded as
unexplained.

Candidates for Task Manager, all computed from the per-second log: (a) `sec/Transfer`
(ours, per second); (b) (`sec/Read` + `sec/Write`) / 2, unweighted; (c) the same, over
only the kinds that had I/Os that second. If one candidate passes, TOOLS.md says which
definition each tool uses and the model is told that Task Manager's figure can be
higher at light load. If none passes, both definitions are documented as they are and the
difference stays recorded as unexplained. Either way the tool keeps the per-I/O mean,
which is what "how long does one disk request take" means, unless the owner decides
otherwise.

### drive_health (Phase 5; written 2026-11-28, **before any comparison**)

Sources:

| Oracle | Path | Independent of ours? |
|---|---|---|
| `smartctl -a` (smartmontools, elevated), **primary** | sends its own NVMe Get Log Page / ATA SMART commands through pass-through IOCTLs it opens itself | yes, for the health values: a different program and a different request path (it reads the log itself; we ask the Windows storage stack's protocol-specific property) |
| `Get-PhysicalDisk \| Get-StorageReliabilityCounter` (elevated), **secondary** | the Windows Storage Management API (a WMI provider) | **probably not**: it is part of the same Windows storage stack and very likely asks the same driver for the same log. It checks our parsing and units, not the drive. Recorded as a sanity check only |

Tolerances, per disk and field (both oracles read within a minute of the tool):

| Field | Pass if |
|---|---|
| `model`, `firmware` | equal to smartctl's Model Number / Device Model and Firmware Version (after trimming spaces) |
| `bus`, `media` | consistent with smartctl's device type (NVMe, SATA, USB bridge) and rotation rate (`Solid State Device` or rpm) |
| NVMe `percentage_used`, `available_spare_pct`, `spare_threshold_pct`, `media_errors`, `unsafe_shutdowns`, `error_log_entries`, each `critical_warning` bit | equal (counters that move only on rare events) |
| NVMe `power_on_hours` | within 1 (an hour can turn over between reads) |
| NVMe `data_read_bytes`, `data_written_bytes` | within 0.1% of smartctl's Data Units Read / Written × 512 000 bytes (the drive keeps writing between reads) |
| `temperature_c` | within 2 °C of smartctl's Temperature (NVMe composite; SATA attribute 194) |
| SATA `predict_failure` | false exactly when smartctl says "SMART overall-health self-assessment test result: PASSED" |
| USB disks | equal where we report a value; a `null` with a `degraded[]` entry naming the bridge is a pass (D13 sends no pass-through commands); a value that disagrees is a failure |
| secondary: `Temperature`, `Wear`, `PowerOnHours` from the reliability counter | within 2 °C, equal to `percentage_used`, within 1 h; a difference is recorded, and only decides anything if smartctl is unavailable for that disk |
| unelevated run | the same values, or `null` with a `degraded[]` entry naming the refusal |

### services_overview and wmi_activity (Phase 5; written 2026-11-28, **before any comparison**)

`services_overview` (filter=all) against `Get-Service` and `Win32_Service`, read seconds
after it (`tests\oracle\services_oracle.ps1`, unelevated and elevated):

| Check | Pass if |
|---|---|
| the set of service names | equal to `Win32_Service` elevated; unelevated, any missing ones are listed and counted |
| `state` | equal to `Win32_Service.State` for every service, except one that `Get-Service` and `Win32_Service` themselves disagree on (it changed during the read) |
| `start_type` | equal to `StartMode` (Auto/Manual/Disabled/Boot/System), with `delayed_auto` exactly where `DelayedAutoStart` is true |
| `pid` | equal to `ProcessId` (null where it is 0) |
| `executable` | equal to the program part of `PathName`, with the same splitting rule (startup_split_command); case-insensitive |

`wmi_activity` against `Get-WinEvent` on the same channel and time range: counts per client
pid (failures, subscriptions) and per host pid (provider loads) equal; events written
between the two reads are the only allowed difference (each pid within its new events).

### Phase 5 results (2026-11-28, release build)

**drive_health against smartctl 7.5** (`drive_oracle.ps1`; this run was unelevated, as the
envelope's `elevated: false` shows; tool readings at 19:43:34.9 and 19:43:36.2 UTC with
smartctl between them):

| Disk | Fields compared | Result |
|---|---|---|
| 1, MSI M450 NVMe | model, firmware, percentage used 2, spare 100 / threshold 5, media errors 0, unsafe shutdowns 17, error-log entries 0, critical warning 0, power-on hours 9 834, temperature 62 °C | **all equal** |
| | data units read / written: 69 841 306–314 vs 69 841 312; 41 817 263–275 vs 41 817 264 | **pass** (the oracle falls between the two tool readings) |
| 0, WDC HDD (SATA) | model, firmware, temperature 39 = attribute 194's 39, PASSED ↔ `predict_failure` false | **all equal** |
| 2, 3 (USB) | smartctl could not open them unelevated (error 5); ours: identity, then `null` + "the USB bridge does not pass ... through" | **pass by the written rule**; whether the bridges pass anything elevated is still to be seen (an elevated run) |

Secondary, `Get-StorageReliabilityCounter` (it worked in this window, unlike the first
probe): disk 1 temperature 62 (equal), **Wear 0 against percentage used 2** (a
difference: recorded, not used, since smartctl decided), power-on hours null; disk 0
temperature 39 and power-on hours 9 788 (smartctl 9 788, equal); disk 3 (JMicron, USB)
temperature 32, Wear 100, power-on hours 22 618, which neither smartctl unelevated nor we
get: the storage stack reaches that bridge some other way. Recorded for FINDINGS.md. The owner
says disk 3 is a USB-to-SATA adapter holding a very old SSD that does not mount.

Elevated run with smartctl (20:19 UTC): disks 0 and 1 again equal. **Disk 2 (Samsung T7
Shield, ASMedia bridge):** smartctl elevated reads its NVMe health log through SCSI
pass-through (temperature 30 °C, 0% used, 1 141 hours, PASSED), which needs a read/write
handle and so is outside D13; ours stays `null` with the bridge reason, as the rule allows.
But ours reports **model "PSSD T7 Shield" and firmware "0"** against smartctl's "Samsung
Portable SSD T7 Shield" and "FXI72P2Q": for a USB disk, Windows' device descriptor holds the
enclosure's SCSI identity, not the drive's. Under the written rule ("equal where we report
a value") that is a **fail**; the tool now marks USB identities `identity_from: "usb_bridge"`
(TOOLS.md section 10) instead of presenting them as the drive's. **Disk 3 (JMicron):**
smartctl elevated fails too ("IOCTL_SCSI_PASS_THROUGH_DIRECT failed, Error=1117", an I/O
device error): the old SSD behind it does not answer, which fits the owner's report that it
does not mount.

Earlier elevated run (20:16 UTC): `drive_health` gave the same answers as unelevated (D13 holds);
smartctl was not on the elevated window's PATH, so `drive_oracle.ps1` now finds it in
`Program Files\smartmontools\bin` and names its files `-user` / `-admin`.

**services_overview against Win32_Service and Get-Service** (`services_oracle.ps1`):
`top_n` stops at 200 and there are 314 services, so 200 were compared in each run.

| Run | state | start type | pid | executable | names |
|---|---|---|---|---|---|
| unelevated | 200 / 200 | 199 / 200: `LSM` auto vs `StartMode` "Unknown" (the oracle could not read it unelevated; elevated it agrees) | 200 / 200 | 200 / 200 | the 114 past the cut not compared |
| elevated | 200 / 200 | 200 / 200 | 200 / 200 | 200 / 200 | same |

Not a full pass on its own: the last 114 services were not compared (see the dump comparison below). **Owner's decision
(2026-11-28):** the tool keeps `top_n` at 200; the full comparison uses `--dump services`,
which lists every service (its own limit is 2 048) through the same collector
(`svc_cfg_read`) the tool uses. `services_oracle.ps1` now saves it as
`build\oracle-svc-dump-<label>.json`, and the set, state, start type, pid and executable
checks run on the dump's list; the tool's 200 rows are checked against the same oracles as
above. **The oracle therefore covers the collector for all services and the tool's own
output for the 200 it returns.**

**Full comparison through `--dump services`** (20:30 UTC unelevated, 20:38 UTC elevated;
the dump's `elevated` field confirms each window; an earlier "admin" run at 20:36 was in an
unelevated window and was discarded, and the script now refuses a label that does not match
the window):

| Run | names | state | start type vs Get-Service | start type vs Win32_Service | pid | executable |
|---|---|---|---|---|---|---|
| unelevated | 314 = 314 = 314 | 314 / 314 | 313 / 313 | 310 / 313: `LSM`, `NetSetupSvc`, `PlutonQcService` are "Unknown" in Win32_Service (it cannot read them unelevated) | 314 / 314 | 313 / 313 |
| elevated | 314 = 314 = 314 | 314 / 314 | 314 / 314 | 314 / 314 | 314 / 314 | 314 / 314 |

Unelevated, the collector is refused one configuration (`McmSvc`, `config_refused` 1), so it
has no start type or executable there; that service is left out of those two columns, as
the written rule allows. All 15 `delayed_auto` services are exactly those where
`DelayedAutoStart` is true. Get-Service on PowerShell 5.1 has no delayed value, so its
"Automatic" is compared with both `auto` and `delayed_auto`. **Pass, for every service, in
both runs.**

**cost-run** (`scripts\cost-run.mjs`, idle, 10 calls each, CPU ms): startup_items 31
first / 31 median (budget 150 / 50), with tasks 78 / 78; services_overview 46 / 46 (120 /
60); drive_health 0 / 0 (100 / 30); wmi_activity 31 / 31 (100 / 60). **All within budget.**
The same run showed Issue #14's new reason live: "PDH marked % Processor Time invalid on 1
of 24 processors: 0,19 PDH_CSTATUS_INVALID_DATA ..." (cpu_core_activity, 1 s window).

**wmi_activity against Get-WinEvent** (`tests\oracle\wmi_oracle.ps1`, 2026-11-28, unelevated;
`--dump wmi minutes_back=60` at 22:07:52.146 UTC, then Get-WinEvent on the same channel from
exactly 60 minutes before that to the moment it ran):

| Check | Ours | Get-WinEvent | Result |
|---|---|---|---|
| events by id | 5857: 19, 5858: 30, 5859-5861: 0 | 5857: 19, 5858: 30 | equal |
| events newer than our read | | 0 | none to allow for |
| provider loads per host pid (5857, `ProcessID`) | 10 pids: 7384 × 10, nine others × 1 | the same 10 pids and counts | **10 / 10 equal** |
| failures per client pid (5858, `ClientProcessId`) | 8960: 18, 8456: 11, 49928: 1 | the same | **3 / 3 equal** |
| subscriptions (5859-5861) | 0 | 0 | equal; none in the window, so this count is checked only by the unit test |
| caps | `hosts_cut` false, `clients_cut` false, `hit_limit` false, 0 unreadable, 0 without a pid | | nothing cut |

**Pass.** The tool's own output is this collector's summary limited to running hosts and
`top_n` clients (TOOLS.md section 11), so the dump comparison covers the counts it shows.

### startup_items against Task Manager (Phase 5; `--dump startup`, 2026-11-28)

Rule written in the design before the run: every Task Manager row found with the same
Enabled/Disabled, and every enabled Run / folder / packaged entry of ours found in Task
Manager. Matching by name turned out to need Task Manager's own naming (the program's
file name without its extension, for Run and folder entries), learned from this run.

| Group | Task Manager rows | Ours | Same state |
|---|---|---|---|
| Run keys and Startup folder | 19 | 20 (+ EPSDNMON, a 2-character command, which Task Manager hides) | **19 / 19** |
| RunOnce | 0 (not listed) | 2 | n/a |
| Packaged | 12 rows (Spotify's two tasks are one row) | 13 | **10 / 13**: HP Display Center and both Teams tasks have `State` 2 but are Disabled in Task Manager |

Result: **the Run / folder half passes; the packaged half failed** on three entries with
`State` alone. With the `ShowNotification` rule found afterwards (COLLECTOR_NOTES 15) all
13 agree, but that rule was derived from these same entries; an independent check is a
state change made in Task Manager and read back.

**Independent check (2026-11-28 20:16 UTC):** Terminal (`StartTerminalOnLoginTask`, State 0
before) set to Enabled in Task Manager, `startup_items` read: `enabled: true`; set back to
Disabled, read again: `enabled: false`. **Pass** for a state the rule was not fitted on.

### Cost: GPU columns in top_processes (2026-11-28)

These measurements decided whether `top_processes` fills its GPU columns on every call
(design section 4: "the measurement decides"). Readings are `cost_ms` from live calls
through Claude desktop, at 1 s windows, with the `gpu` slot already open:
- `gpu_activity`: 15, 15, 15 ms. That covers both GPU samples, the read of about 715
  engine and 114 memory instances, the summary and an NVML reading.
- `top_processes`, before the change: 31, 31 ms.
- Budget: `top_processes` ≤ today + 30 ms. Adding at most `gpu_activity`'s whole cost
  (15 ms) fits, so the columns are filled on every call.

`cost_ms` is process CPU time, which Windows counts in clock ticks of about 15.6 ms, so
single readings are coarse. The ten-call budget run at the end of Part B re-measures
`top_processes` with the columns in place.

### Cost: system_snapshot with the Phase 4 sections (2026-11-28)

Measured with live calls through Claude desktop, the first call right after a server
restart:
- **First call: 281 ms**, against a budget of ≤ 600 ms. This call opens the `system`,
  `disks` and `gpu` sets and reads DXGI and NVML.
- **Later calls: 31, 46, 31 ms**, against a budget of ≤ 70 ms; before Phase 4 it was
  ≈ 45 ms.

Both are within budget. The 1 s and 2 s windows show the same costs, and `cost_ms`
moves in ~15.6 ms steps.

### gpu_activity results: WebGL Aquarium (2026-11-28)

**Timing.** `captured_at_utc` is when the call starts, just before the window; it is not
the end of the window. That was confirmed by the vendor reading, which is taken right
after the window: it matched nvidia-smi's sample 5 s after `captured_at_utc` exactly, in
both runs. The windows below are therefore `captured_at_utc` + 0–5 s. A first draft of
this entry, written before the timing was checked, used the 5 s before
`captured_at_utc` instead.

nvidia-smi logged once a second (`--query-gpu ... -l 1`).

**Run 1: 1000 fish.** Window 11:27:57.6–28:02.6 local. nvidia-smi `utilization.gpu`
samples in the window: 16, 19, 42, 40 and 14%, a mean of 26.2%.

| | Tool | nvidia-smi | Limit | Result |
|---|---|---|---|---|
| `busiest_engine_pct` (3D) vs `utilization.gpu` | 19.8% | 26.2% (mean) | ±15 points | **pass**, −6.4 |
| `dedicated_used_bytes` vs `memory.used` | 3867 MiB | 3863–3919 MiB | ±0.1 GiB | **pass** |
| `temp_c` | 46 °C | 45.8 °C (11:28:02.0) | ±2 °C | **pass** |
| `power_w` | 14.7 W | 14.65 W | ±max(5 W, 10%) | **pass** |
| `clock_core_mhz` / `clock_mem_mhz` | 450 / 810 | 450 / 810 | ±5% | **pass** |

**Run 2: 30000 fish.** Window 11:30:08.0–13.0 local. nvidia-smi samples in the window:
13, 10, 10, 13 and 43%, a mean of 17.8%.

| | Tool | nvidia-smi | Limit | Result |
|---|---|---|---|---|
| `busiest_engine_pct` (3D) vs `utilization.gpu` | 22.7% | 17.8% (mean) | ±15 points | **pass**, +4.9 |
| `dedicated_used_bytes` vs `memory.used` | 3868 MiB | 3857–3918 MiB | ±0.1 GiB | **pass** |
| `temp_c` | 47 °C | 46.6 °C (11:30:13.1) | ±2 °C | **pass** |
| `power_w` | 18.7 W | 18.73 W | ±max(5 W, 10%) | **pass** |
| `clock_core_mhz` / `clock_mem_mhz` | 1650 / 9001 | 1650 / 9001 | ±5% | **pass** |

- Neither load was heavy or steady. The Aquarium is limited by the display's refresh
  rate, so even 30000 fish kept the card at 10–45% per second. The card moved between
  power states inside each window (core 210–2610 MHz, 11–34 W).
- The utilization check therefore covers the low and middle range only. The tolerance
  has not been tested near 100%; a fixed heavy load is Issue #11's job (`gpuload`).
- `utilization.decoder` was 0% in both runs, and the tool showed VideoDecode 0.0%.

### gpu_activity / system_snapshot with `--gpu-vendor off` (2026-11-28)

The server was started by Claude desktop with `--gpu-vendor off` added to its args, and
called live:
- `gpu_activity`: `vendor: null` on the RTX 4060 Ti; engines, memory and processes all
  present; `degraded: []`. Switching the vendor library off is not a failure. **Pass.**
- `system_snapshot`: `gpu[0].vendor: null`, every other section filled, `degraded: []`.
  **Pass.**
- The first `gpu_activity` call cost 218 ms, the same as with NVML loaded. That call
  opens the `gpu` PDH set, which is where the cost lies.

### Cost budgets: ten calls per tool (2026-11-28, `scripts/cost-run.mjs`)

Run with the release build on the owner's PC. Each tool gets a fresh server, so its first
call opens its own PDH sets. Then come nine more calls, each with a 1 s window. "Later" is
the median of those nine, and the verdict uses it. `cost_ms` moves in ~15.6 ms steps.

| Tool | First (idle / WebGL) | Budget | Later median (idle / WebGL), max | Budget | Result |
|---|---|---|---|---|---|
| `system_snapshot` | 250 / 250 | ≤ 600 | 46 / 46, max 62 | ≤ 70 | ok |
| `cpu_core_activity` | 140 / 156 | ≤ 250 | 0 / 0, max 15 | ≤ 15 | ok |
| `gpu_activity` | 203 / 187 | ≤ 400 | 15 / 15, max 31 | ≤ 40 | ok |
| `disk_net_activity` | 187 / 218 | ≤ 250 | 31 / 31, max 31 | ≤ 47 (was 25) | ok after the change below |
| `top_processes` | 171 / 203 | — | 31 / 31, max 46 | ≤ 61 | ok |
| `process_detail` | 171 / 203 | — | 31 / 31, max 46 | — | (no budget) |

- **The `disk_net_activity` miss.** Its later calls cost two ticks (31 ms), the same as
  `top_processes`, against a budget of 25 ms, which is one tick at this resolution. The
  difference is the two process snapshots behind its per-process I/O list, which
  `top_processes` also takes. The budget in the design did not allow for them.
  **Decision (owner, 2026-11-28):** the later-call budget moves to ≤ 47 ms (three ticks),
  the same allowance as the other tools that take two process snapshots. The output is
  unchanged.
- During the WebGL run, one `cpu_core_activity` call out of ten had one `degraded[]`
  entry. Its reason was not captured: the script now prints the reasons. A live call
  straight afterwards had none.

### Per-process GPU against Task Manager (2026-11-28)

A 4K YouTube video in Chrome. Task Manager's Processes tab had the GPU and GPU engine
columns, with the Chrome group expanded. Its per-process values are single-second
instants, as noted above.

| Process | Task Manager | Tool | Limit | Result |
|---|---|---|---|---|
| Chrome's video process (pid 44008) | 30.8%, Video Decode | 29.1% (`top_processes` `sort_by=gpu`, 3 s); VideoDecode (`gpu_activity`) | same engine type, ±10 points | **pass**, −1.7 |
| the same, another second | 20.2%, Video Decode | 17.7%, VideoDecode (`gpu_activity`, 3 s) | same | **pass**, −2.5 |
| Desktop Window Manager | 1.0%, 3D | 0.9–2.8%, 3D | same | **pass** |

- Task Manager's collapsed "Google Chrome (97)" row showed 30.8%, the same as its busiest
  member. That is the rule `top_processes` uses for a grouped row.

### Elevated end-to-end pass (2026-11-28)

`stdio_e2e` and `cost-run` were run from an elevated PowerShell (`IsInRole(Administrator)`
True), release build:
- **e2e:** all scenarios passed.
  - `process_detail` on five service-hosting `svchost` processes gave their image paths;
    unelevated, the same five are refused with error 5 and a `degraded[]` reason.
  - `--dump access`: the limited right opened 506 of 507 processes. The one refusal was
    error 87, presumably the System Idle Process. 501 image paths came back; the other 5
    failed with error 31, presumably Windows' own pseudo-processes. The dump's summary
    counts errors but does not name the processes, so neither is confirmed.
- **Costs:** the same as unelevated, all within budget.
- In 3 of the 10 one-second `cpu_core_activity` calls, one processor's `% Processor Time`
  was marked invalid by PDH. The tool reported it as its contract says (that core's
  `total_pct` null, one `degraded[]` entry). COLLECTOR_NOTES 11 has more.
