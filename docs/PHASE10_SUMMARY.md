# winperf-mcp Phase 10 summary

Phase 10 (v0.10.0), as of Dec 4, 2026

## At a glance

Phase 10 shipped as v0.10.0 on 2026-12-04: one new tool, new fields on three tools, one item measured and not built, and a privacy mask on event text. `schema_version` stays 6, because every change is a new field, a new input or a defect fix.

The scope was "client-found usability": every item came from something a client (Claude desktop or Antigravity) could not do on the owner's PC. The owner replaced the planned optional extensions (HTTP transport, AMD/Intel GPU, installer) with this list on 2026-12-04; they move to an unscheduled later phase. Network test and measure stays next, as Phase 11.

The work ran as eight pull requests, #45 to #52, one per item plus a wrap-up. Each contract change went to the owner before it was built, each item was checked against an independent Windows oracle on the owner's PC, and each was re-asked in Claude desktop. CI is green on `main` at f8966c1, tagged `v0.10.0`.

## What shipped

Six planned items and one added by the owner, each in its own pull request, in this order.

| PR | Issue | Change |
| --- | --- | --- |
| #45 | #42 | `disk_net_activity`: `default_route` per interface (combined metric, `preferred`, `tied`; on a tie Windows' own pick via `GetBestInterfaceEx`), `default_route_elsewhere`, and `speed_duplex` on wired rows (auto or forced, fastest speed the driver offers) |
| #46 | #37 | New tool `find_processes`: a pid by file name, newest first, at most 40 rows and 20 000 characters |
| #47 | #38 | `history metric=processes` lists 10 rows and 5 runs by default (about 12 100 characters down to about 7 900), with `max_rows` and `max_runs` |
| #48 | #43 | Next process's command line: measured, not built; Issue closed. `--dump nextproc` kept; one sentence added to `process_detail` |
| #49 | #39 | `history`: processes running before the service started are named in full with their parent; `name_cut` otherwise; `parent_pid` null when unknown (was 0) |
| #50 | item 6 | `disk_net_activity` rows gain `driver` (provider, version and its four numbers, date, `installed_utc`); `recent_events` gains `event_ids`, a 30-day lookback for narrow queries, `messages_of` and `log_reach` |
| #51 | owner | Device instance IDs masked in event message text |
| #52 | wrap-up | Version 0.10.0, phase docs, a CI test fix |

New developer dumps: `--dump route`, `--dump nextproc`, `--dump driver`, and measurement options on `--dump events`.

## The 100 Mbit/s link investigation

The owner's 2.5GbE Realtek adapter linked at 100 Mbit/s, and the cause is physical, not the driver or a setting. Several Phase 10 items grew out of this case, and the tools built for it answered it (FINDINGS 2l and 2n).

- **Not forced:** the driver's Speed & Duplex setting is auto-negotiation, and the driver offers 2 500 Mbit/s.
- **It changed the routing:** at 100 Mbit/s Windows gives the Ethernet link an automatic metric of 35, the same as Wi-Fi, so the two default routes tie. At 2.5 Gbit/s it would get 20 and win outright.
- **The driver did not change:** Realtek 10.80.20.407 was last installed on 2026-08-22, more than three months before the drop, so the theory that Windows Update replaced it does not hold. The System log reaches back only 51.7 days, so the event log alone could not have shown this; the device's install date could.
- **The driver reported a fault:** two `rt640x64` event 2 "Hardware IO error" events at 2026-11-29 15:33 UTC.

What remains is the cable, the port, the device at the other end, or the network chip.

## Verification

Every item matched its oracle on the owner's PC, and the MSVC `/W4 /WX /sdl` build passed all three presets (release, debug, asan) before each push.

| Area | Oracle | Result |
| --- | --- | --- |
| Default route | `Get-NetRoute`, `Find-NetRoute` | Agree; the tie lookup sent 0 packets in 600 calls (pktmon, filtered to the two documentation addresses) |
| Speed & Duplex | The driver's registry key | Auto, 2 500 offered; read unelevated |
| `find_processes` | `Get-Process` | Matches; worst case 19 555 characters under the 20 000 budget |
| `history` defaults | Live answers at idle and during a build | About 12 100 characters down to 7 900; worst case 6 029 tokens (limit 6 100) |
| Next-process watcher | Start times of a process that starts every 2.15 s | 56 of 56 caught; 22.5 % of a core at 25 ms polling, 7.6 % at 100 ms; every read refused |
| Exit-only names | A 26-character spinner across a service restart | Full name, pid and parent; it would have read `spinner-longna` |
| Driver facts | `Get-NetAdapter`, `Get-PnpDeviceProperty` | 15 devices equal on every field; 5.7 ms for all; nothing refused unelevated |
| Event drill-down | `Get-WinEvent` | 30-day query by 8 event ids in 60-63 ms (PowerShell 190 ms); 277 = 277 Windows Update installs; worst `messages_of` answer 10 867 characters |
| Instance-ID mask | Survey of 31 491 real messages | Live PCI ID masked through the service; 600 000 fuzz runs clean |

## Privacy and permission decisions

No new access right was taken in Phase 10, and two outputs were narrowed.

- **Command lines stay in the front-end** (Issue #43). A program started by a service runs under the service's account, which an unelevated program cannot open even with the limited query right. The alternatives were turned down: a watcher limited to the user's own session had no real case, and letting the service read command lines would reverse a DESIGN decision.
- **Device instance IDs are masked** in event messages, in `sample_message`, `messages` and `--dump events`. The enumerator and device part stay; the instance part (a USB serial, or a network or Bluetooth address) becomes `*`, and so does a standalone 12-hex-digit run in the device part (classic and LE Bluetooth). Enumerators match in any case except ROOT, so the WMI namespace `root\cimv2` stays. It is the same class as drive serials and the access point address, which the server never reports.
- **No addresses from the route lookup:** `default_route` never reports a gateway, source address or the documentation address used to ask Windows.
- **Driver facts open no device:** read from device properties with `CM_Get_DevNode_PropertyW`, no WMI.
- **Event queries stay numbers-only:** event ids join the level and age in Windows' query; provider names are still compared after reading, never placed in it (DESIGN 7).

## Client re-checks

Claude desktop answered every re-check question correctly, but in item 6 it reached its answer without using the new `driver` field. Antigravity was out of quota and runs after 2026-12-10.

| Item | Question asked | Outcome |
| --- | --- | --- |
| Default route | Which link carries my traffic? | Right after a description sentence was added saying the preferred link can change between calls |
| `find_processes` | Phase 9's three unanswered questions | All answered, in 2, 14 and 2 calls |
| `history` defaults | Phase 8's three questions | Answered in 2, 3 and 1 calls; the extra call came from a different burst, not the defaults |
| Exit-only names | When did the long-named spinner stop, and what started it? | Right: time, pid, parent PowerShell and its VS Code origin |
| Driver facts | Did Windows Update change my Ethernet driver? | Right conclusion from the event log; never called `disk_net_activity`, so it did not cite `installed_utc` |
| Event drill-down | Which updates did Windows install last month? | Mostly right; stated that only the newest 30 of 277 were readable |

Full answers and call counts are in CLIENTS.md.

## CI and engineering lessons

Two CI failures in the phase were both timing races in tests, not product bugs, and both tests now check what they protect rather than one ordering.

- **`spinner_e2e` (PR #47):** the test ran 40.33 s against a spinner that lived 40 s, so the thread was gone when the test read it. The spinner now lives 120 s.
- **`pipe-limits.ps1` case 5 (PR #51):** after an over-limit frame, the client sometimes reads the reply's 4-byte header before the service's disconnect discards the rest. The case now accepts "reply cut off" as well as "closed, no reply"; a full reply still fails. Note: #51 was merged before its re-run went green.
- **The debug build catches what release misses:** MSVC raised C4701 (possibly uninitialized variable) only in the debug preset, once, before the push.

Lessons for later phases:

- **A tool's route matters as much as its data.** The driver question was answered from the event log, and the field built for it went unread.
- **Ask what a log covers before reading its silence.** The event log could not see a driver installed three months earlier; `log_reach` now says how far back each log goes.
- **Survey real text before writing a mask.** Of about 1 200 `word\word\word` matches in 30 days of logs, all but 40 were file and registry paths.
- **Measure before building on a hope.** Item 4 caught every start and could read none of them.

## Not built, and why

These were considered and left out on purpose; each would need a new reason to come back.

- **A watcher for the next process's command line:** its one real case is a service's child, which an unelevated program cannot read, and watching costs about 7.6 % of a core at 100 ms polling.
- **Process-creation auditing (event 4688 with command lines):** it changes the installed system's audit policy and puts every command line in the Security log.
- **A 30-day lookback with `providers` alone:** providers are matched after reading, so it would read every event (21 466 in 30 days here, past the 20 000 limit); putting provider names in Windows' query would break the DESIGN 7 rule.
- **Folding repeated messages in `messages_of`:** 21 of 30 Windows Update messages were the same title, but Claude desktop still answered correctly; it waits until a client wastes calls on it.
- **Driver facts for GPUs and disks:** the reader works for any device, but each new field adds to every answer, so it waits for a question that needs it.
- **Unloading the GPU vendor library:** Phase 9 measured that it returns no memory.

## Open items and next phase

Phase 11, network test and measure, is next; nothing from Phase 10 blocks it.

- **Antigravity checks**, after its quota returns on 2026-12-10: the Phase 10 re-checks and the owed iCUE re-ask, recorded in CLIENTS.md. Not a release gate.
- **Candidates, not scheduled:** a routing hint so driver questions reach `disk_net_activity`'s `driver` field; folding repeated messages in `messages_of`.
- **Known slip, left as is:** the squash subject of item 2 on `main` (b9d0b64) reads "(#<PR number>)". Rewriting it would need a force push to `main`.

Detailed records: STATUS.md (Phase 10 summary and decisions log), CHANGELOG.md (v0.10.0), TOOLS.md, FINDINGS.md (2l, 2m, 2n), COLLECTOR_NOTES.md (32-34) and CLIENTS.md in the repository.
