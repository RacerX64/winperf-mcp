# Status

Updated at the end of every phase. This is the handoff note between conversations.

## Current

- **Phase 0 complete** (2026-11-26): design and governance; repository `RacerX64/winperf-mcp` (private).
- **Phase 1 complete** (2026-11-26): all acceptance items met; PR #1 green in CI.
  PR #1 squash-merged to `main`, tagged `v0.1.0`.
- **Phase 2 complete** (2026-11-27): every acceptance item met and every ROADMAP item
  built and verified on the owner's machine. PR #3 squash-merged to `main` (6bb44e1),
  tagged `v0.2.0`.
- **Phase 3 complete** (2026-11-27): the first four MCP tools, verified in Claude desktop
  and Antigravity; branch `phase-3-tools`, PR and tag `v0.3.0` (see the last commands of
  the phase).
- **Phase 4 complete** (2026-11-28): `gpu_activity`, `cpu_core_activity`,
  `disk_net_activity`, and GPU / disk / network fields in the first tools; verified in
  Claude desktop and Antigravity and in one elevated pass. Branch `phase-4-gpu-disk-net`,
  PR and tag `v0.4.0` (see the last commands of the phase).
- **Phase 5 complete** (2026-11-28): `startup_items`, `services_overview`, `drive_health`,
  `wmi_activity`, the `diagnose_slow_pc` prompt and the guidance rules; every acceptance
  item met; a real "my PC is slow" scenario diagnosed in Claude desktop and Antigravity.
  Branch `phase-5-slow-pc`, PR and tag `v0.5.0` (see the last commands of the phase).
- **Phase 6 complete** (2026-11-30): the startup service, the named pipe and the stdio
  proxy (part 1, PR #19), and the history sampler and `history` (part 2, branch
  `phase-6-history`); every acceptance item met on the owner's PC. Two PRs (decision A10),
  tag `v0.6.0` after the second (see the last commands of the phase).
  **Next: Phase 7** (gated ETW capture). Its first item is the D7 exception for process
  start/stop events, decided with the evidence in FINDINGS 2b. (Renumbered 2026-12-03: that
  first item became the whole of Phase 7, and trace capture is Phase 8.)
- **Phase 7 complete** (2026-12-03): exact process starts and exits by ETW in the service
  (DESIGN.md D20), in `history` (schema 4, `metric=processes`, with `name` for one process)
  and `server_info`; `--process-events on|off`; every acceptance item met on the owner's PC
  and in Claude desktop and Antigravity. Branch `phase-7-etw`, PR #28, tag `v0.7.0` (see the
  last commands of the phase). Issues filed: #29-#33.
  **Next: Phase 8** (gated ETW capture: `trace_capture`, `driver_attribution`). **Step 0 is
  Issue #29** (sleep labelling and the wake). The design starts from `build\p7-trace-design.md`,
  a draft that has not been reviewed.
- **Phase 8 complete** (2026-12-03): a consolidation release, `v0.7.1`, branch
  `phase-8-consolidation`: Issue #29 and `history` schema 5 (runs with `exits_nonzero`, the
  period ending at `complete_through_utc`, UTC from the nearest reading); every acceptance item
  met on the owner's PC and in Claude desktop and Antigravity. The trace tools were reviewed and
  **deferred** (`trace_capture` no-go; `driver_attribution` no-go for now, with a trigger for
  revisiting; ROADMAP "Deferred"). PR and tag `v0.7.1` (see the last commands of the phase).
  **Next: Phase 9** (`v0.9.0`): opt-in command lines (#4), network link facts (tier 1),
  unloading the GPU vendor library when idle (#31), in that order. Issue drafts to file:
  `build\issue-stop-name-cut.md` (exit-only rows' 14-character names).
- **Phase 9 in progress** (from 2026-12-03): four items, one pull request each, in the order 1,
  4, 2, 3 (item 4, file versions, added by the engineering team); `v0.9.0` after the last.
  **Item 1 (opt-in command lines, Issue #4) built and checked** on branch
  `phase-9-command-lines`: the route measured, the NUL rule, `include_command_line` on
  `process_detail`, both clients re-checked (CLIENTS.md). Decisions: `build\p9-batch1.md` and
  the log below. **Merged: PR #36** (squash, 9a37af3). Issues filed: #37 (find processes by
  name), #38 (`history metric=processes` default size), #39 (exit-only rows' 14-character
  names). **Item 4 (file versions) built and checked** on `phase-9-file-versions`: the
  application manifest (decision A), the five fields (batch 4), local fixed drives only; checked
  against .NET and Properties; both clients re-checked. **Merged: PR #40.** **Item 2 (link
  facts) built and checked** on `phase-9-link-facts`: `--dump link`, four WLAN queries without
  location (never `current_connection`), `radio_off`, the `wifi` object and both link speeds in
  `disk_net_activity`, `schema_version` 6; measured with desktop-app location allowed and
  denied, unelevated and in the service; both clients re-checked. **Merged: PR #41**
  (6ff0519); Issue filed: #42 (which link carries the traffic). **Item 3 (Issue #31, unloading
  the GPU vendor library)** measured on `phase-9-gpu-unload`: the memory does not return, so
  #31 is closed and D9 reworded (batch 3, G1-G4). The wrap-up's iCUE scenario found a
  description gap (rule 7, FINDINGS 2k), fixed and re-asked before the tag. Antigravity not run
  (quota until 2026-12-10).
- **Phase 9 complete** (2026-12-04): opt-in command lines (#36), file versions and the
  application manifest (#40), network link facts with `schema_version` 6 (#41), the GPU vendor
  library unload measured and not built (#31 closed), rule 7; `v0.9.0` (see the last commands of
  the phase). **Next: Phase 10** (optional extensions: Streamable HTTP, AMD and Intel GPU
  details, installer and signed release), with Issues #37, #38, #39, #42 and #43 (the
  next-process command line) as candidates. Antigravity's re-run of the iCUE question is owed after
  2026-12-10.
- **Phase 10 in progress** (from 2026-12-04): **scope changed by the owner** to "client-found
  usability": Issues #42 (the default route, and whether a maximum link speed can be reported),
  #37 (a pid by name), #38 (`history metric=processes` default size), #43 (the next process's
  command line), #39 (exit-only 14-character names), and item 6 (driver facts and event
  drill-down, proposal first), in that order, one pull request each; `v0.10.0` after the last.
  The optional extensions move to an unscheduled later phase; network test and measure stays
  Phase 11 (ROADMAP). **Item 1** on branch `phase-10-default-route`: `default_route` (A1 revised
  (a), Windows' pick on a tie; the lookup measured to send no packet), `default_route_elsewhere`,
  `speed_duplex`; FINDINGS 2l (the 100 Mbit/s link negotiated, not forced; the degraded link ties
  the route; the preferred link moves with Wi-Fi's metric), COLLECTOR_NOTES 32; a description
  sentence that the answer holds at the time of the reading; release 77/77, debug 77/77, asan 76/76;
  Claude desktop re-checked twice (CLIENTS.md). Build `8b46b912a09c6168`. **Merged: PR #45**
  (316c855). **Item 2** on branch `phase-10-find-by-name`: `find_processes` (a pid by name, newest
  first, 40 rows and a 20 000-character budget, `matches` and `rows_shown`), pointed to from
  `top_processes`, `process_detail` and `history`; verified against `Get-Process`; Claude desktop
  answered all three of Phase 9's unanswered questions (2, 14 and 2 calls). **Merged: PR #46**
  (b9d0b64; the squash subject says "(#<PR number>)": the merge command was given with a placeholder
  left in it; not rewritten, since that would mean a force-push to `main`). **Item 3** on branch
  `phase-10-history-default`: `history metric=processes` lists the newest 10 rows and the largest 5
  runs by default, `max_rows` and `max_runs` for more, `truncated` only for the 30-entry cap; the
  default answer about 7 900 characters (was about 12 100); Phase 8's questions answered in 2, 3
  and 1 calls. **Merged: PR #47** (a6985c1; CI's release job failed once in `spinner_e2e`, a timing
  race unrelated to it, and passed on re-run). **Item 4** (#43) on branch
  `phase-10-next-cmdline`: **closed as not possible under the permission rules, no tool added**
  (owner's (a)). `--dump nextproc` measured watching for `cuepkg.exe`: every start caught (56 of
  56) at 25-200 ms, about 7.6 % of one core at 100 ms, but all 56 command-line reads refused at the
  open (error 5): `cuepkg.exe` is started by `iCUEUpdateService` and runs under a service account
  in session 0 (FINDINGS 2m, COLLECTOR_NOTES 33). The dump is kept to re-run the measurement;
  `process_detail`'s `include_command_line` text now says a process started by a service refuses
  the read unelevated. **Merged: PR #48** (3c9a5db); #43 closed with the comment naming both
  alternatives. **Item 5** (#39) on branch `phase-10-exit-names`: a process running before the
  service started and then exiting is named in full, with its parent, from the last process
  snapshot; otherwise a 14-character name carries `name_cut: true` (present only when true) and
  `name` matches it on 14 characters; events' `parent_pid` null when unknown (was 0). Worst case
  unchanged (6 029 tokens; 5 449 with every row cut). Verified with a 26-character spinner across
  a service restart (full name, pid and parent; it would have read `spinner-longna`), and Claude
  desktop answered when it stopped and what started it correctly (CLIENTS.md). Build 8bd9d70,
  PR #49. **Merged: PR #49** (d3e55e3). **Item 6** on branch `phase-10-driver-events`: FINDINGS 2n
  (the Realtek driver was last installed 2026-08-22, so Windows Update did not replace it before
  the link dropped); `disk_net_activity` rows gain `driver` (provider, version and its numbers,
  date, `installed_utc`); `recent_events` gains `event_ids` (in Windows' query), a 30-day lookback
  for narrow queries (24 hours otherwise, clamped), `messages_of` (one group's messages under a
  12 000-character budget) and `log_reach`; `--dump driver`. Build 6e02170. **Merged: PR #50**
  (7113b7b). **Device instance IDs masked** in event messages (owner's decision after item 6's
  re-check; the survey of 30 days of logs first): **Merged: PR #51** (4c674bc; CI's service job
  failed once in `pipe-limits.ps1` case 5, a race, and passed on re-run; the merge went in before
  the re-run).
- **Phase 10 complete** (2026-12-04): the default route and Speed & Duplex (#45), `find_processes`
  (#46), `history` defaults (#47), the next-process command line measured and not built (#48),
  exit-only names (#49), driver facts and event drill-down (#50), instance IDs masked (#51);
  version 0.10.0 and `v0.10.0` from the wrap-up PR (Phase 10 summary below). **Next: Phase 11**
  (network test and measure, ROADMAP). Antigravity's checks of the Phase 10 items and the owed
  iCUE re-ask run after 2026-12-10, recorded in CLIENTS.md, not a release gate.
- **Phase 11 in progress** (from 2026-12-04): tier 2 only (latency and loss; tier 3 not in this
  phase), `v0.11.0`. The Phase 10 summary reached `main` first (PR #53, e982b46). **Item 0** on
  branch `phase-11-driver-hint`: a routing sentence in `recent_events`' description (engineering
  team's wording, 239 characters in `tools/list`) and a matching route in the prompt
  (`build\p11-batch0.md`); release 80/80, debug 80/80, asan 79/79; build 521be9b0c7c10914; Claude
  desktop re-asked Phase 10's driver question and reached `disk_net_activity` in 2 calls, citing the
  install date (CLIENTS.md). **Merged: PR #54** (6b76b1a). **Item 1** on branch `phase-11-ping`:
  measured first with `--dump ping` (front-end only, unelevated: the engineering team ruled the
  service out, M3; `build\p11-batch1.md`): ICMP works unelevated, Norton silent, binding to an
  interface's address sends through that adapter, unbound requests cannot be credited on a tied
  route, the source lookup sends nothing, Windows waits at least ~500 ms (COLLECTOR_NOTES 35);
  FINDINGS 2o (the 100 Mbit/s link has no loss and lower latency than Wi-Fi). The owner approved
  `build\p11-batch2.md` with changes: DESIGN **D21** (with the single-host rule for `--ping-public`
  and the one accepted place the address shows), the flag `--enable-ping` / `--ping-public` (no
  default address), `network_latency` (IPv4, bound per interface, round-robin, 1-5 requests, a
  10 s deadline, `ok` only when every request was answered, `partial_loss`, no interface = an
  answer). Built: release 84/84, debug 84/84, asan 83/83 (new: `network_latency`, `imports_check`,
  a lint rule); build c78d4392b9608145. Checked: within 1 ms of `ping -S` on every minimum and
  median; 1 099 characters on this PC, 3 280 worst case; no echo request from any other tool
  (pktmon, ICMP only, against a baseline); Claude desktop answered "Wi-Fi, wired or provider?" in 2
  calls, `network_latency` first (CLIENTS.md). The flag stays on in the owner's Claude desktop
  configuration (BUILDING.md has the undo). **Merged: PR #55** (b1f02e9; CI green before the merge).
- **Phase 11 complete** (2026-12-04): the routing hint for driver questions (#54) and
  `network_latency`, the first tool that sends traffic, behind `--enable-ping` (#55, DESIGN D21);
  version 0.11.0 and `v0.11.0` from the wrap-up PR (Phase 11 summary below;
  `docs/PHASE11_SUMMARY.md`). **Next:** not scheduled. Tier 3 (throughput) stays in ROADMAP
  Phase 11 with its decisions open; the optional extensions stay unscheduled. Antigravity's checks
  of Phases 10 and 11 and the owed iCUE re-ask run after 2026-12-10 (CLIENTS.md), not a release gate.
- **Phase 12 in progress** (from 2026-12-05): fixes from client testing (ROADMAP Phase 12), five
  items, one pull request each; `v0.12.0`. The plan and the `winperf-diagnostics` skill reached
  `main` first (PR #58). **Item 1** on `phase-12-event-pages`: `messages_of` pages of up to 50
  folded rows, an opaque cursor on the record number, `messages_covered`; `schema_version` 7
  (`build\p12-batch1.md`, `-batch2.md`; M1, M2 against `Get-WinEvent`); worst answer 11 189
  characters; build b0e8310fef0cceab; Claude desktop followed `next_cursor` for the first time.
  **Merged: PR #59** (7b71847). **Item 2** on `phase-12-uptime-boot`: `running_s`,
  `last_power_on`, `last_start_from_off` by a fixed rule from the System log, kept between calls
  (`-batch3.md`, `-batch4.md`; M3-M6; 23 power-ons checked by hand); build ee515291d08ab7b0.
  **Merged: PR #60** (a50dbf4). **Item 3** on `phase-12-event-privacy`: account names and
  addresses masked in event text, A1-A4 and B1-B3 (`-batch5.md`, `-batch6.md`; survey M7,
  oracle `--dump masks`), and the message-format handle cache fixed; build 4cb613923c3566b5.
  **Merged: PR #61** (03ba7f0). **Item 4** on `phase-12-question-marks`: the direction marks
  around dates removed from event text at word edges (`-batch7.md`, `-batch8.md`; M9, M10, M11);
  build e810c1d898a71c48. **Merged: PR #62** (ea96fb5). **Item 5** measured only (M12,
  `-batch9.md`). CI green before every merge; release 89/89, debug 89/89, asan 88/88.
- **Phase 12 complete** (2026-12-05): event pages and folding with `schema_version` 7 (#59),
  uptime and the kind of power-on (#60), account names and addresses masked (#61), the "?"
  around dates (#62), the 30-day severity lookback measured; version 0.12.0 and `v0.12.0` from
  the wrap-up PR (Phase 12 summary below; `docs/PHASE12_SUMMARY.md`). **Next: Phase 13**
  (distribution: design, then build; ROADMAP), with two decisions carried from Phase 12: masking
  the PC's name (A5) and the 30-day severity lookback (item 5). Antigravity's checks of Phases
  10-12 and the owed iCUE re-ask run after 2026-12-10 (CLIENTS.md), not a release gate.
- **Phase 14 complete** (2026-12-15): the first public release. `v0.14.0` is published,
  marked Latest and Immutable, from the public repository `RacerX64/winperf-mcp`; the
  download was checked as a stranger gets it. One stated known limit: `messages_of` in
  Claude desktop. Summary below, and in full in `docs/PHASE14_SUMMARY.md`.
  **Next: Phase 15** (the announcement; ROADMAP). 0.14.1 was published on 2026-12-17 (its
  summary is below). Then Phase 16 (other AI assistants).
  The record of the phase, as it went. **Built, not finished (2026-12-13).** Everything that
  can be built and tested in the private repository is merged, pull requests from #92,
  version 0.14.0 in the tree. (On 2026-12-13: no tag, no release, the repository private.)
  What is ahead is done by the owner at a keyboard, from `build\p14-plan.md` (in the owner's
  working folder; read by the design reviewer): the new repository from this tree as one
  commit (step 2), CI there (3), made public (4), the environment and its secrets (5),
  `v0.14.0-rc1` and the first laptop session (6), `v0.14.0` (7), the gate on the second
  laptop (8), publication (9), the signed-out download (10). The Phase 14 summary below says
  what was built, what no run has shown yet, and what the next conversation needs.
  **Since then (to 2026-12-14): steps 2 to 6 are done.** The public repository
  `RacerX64/winperf-mcp` holds the tree as one commit (ebfa7a2); the private one is archived
  as `winperf-mcp-private`. CI is green there, the environment `signing` holds the five
  secrets, and `v0.14.0-rc1` was signed and drafted (run 49281966815). The rc was tested on
  the second laptop (the plan's B1 to B7), and what that showed is in the pull request from
  the branch `phase-14-rc1-results`.
  **Later the same day: steps 6.7, 7 and 8 are done.** Pull request #1 merged (`main` at
  77d1f9d); `v0.14.0` tagged on it, signed and drafted (run 49376955895); the gate ran on
  the second laptop on the draft's own files, and the design reviewer's verdict is that it
  is passed. 0.14.0 was published on 2026-12-15 with one stated known limit: in Claude desktop
  `recent_events` refuses `messages_of`, because the laptop's Claude desktop added the schema's
  default for `logs` to the call (corrected with 0.14.1: seen on that install only, and
  inferred from the program's log lines; `docs/CLIENTS.md`). No code changed after the tag; the fix is 0.14.1's
  first item (ROADMAP).
  **Published 2026-12-15** (step 9): the owner wrote the publisher's line and the known
  limit into the notes by hand and published; the release is marked Latest and Immutable.
  **Step 10 done 2026-12-15**, on the laptop, in a private browser window, signed out of
  GitHub: the checksums agree and the signer is the publisher. Edge still warns and needs
  "Keep", then "Keep anyway"; Chrome says nothing. The plan is finished.
- **Phase 13 complete** (2026-12-11): distribution. The program's own set-up commands
  (`--register-client`, `--unregister-client`, `--list-clients`, `--diagnostics`,
  `--verify-install`, `--uninstall-user`; DESIGN D22 to D24), the service's two new defaults (the
  signed-in person is allowed; process events off), the front-end's own log, the installer (D25),
  releases signed by CI for a tag, and three runs on a second laptop with Smart App Control on.
  Pull requests #73 to #89, one per item; version 0.13.0 and `v0.13.0` from the wrap-up PR
  (Phase 13 summary below; `docs/PHASE13_SUMMARY.md`). `schema_version` stays 7; one field added
  to `server_info`. The repository is still private and 0.13.0 is for the owner's own testing.
  **Next: Phase 14** (the first public release; ROADMAP): its gate is the full second-laptop
  plan with the signed installer, including the seven things Phase 13 left untested on a real
  PC. The laptop keeps its standard test account, Claude desktop and Antigravity for that run.
  Issue to file if not yet filed: `build\p13-issue-flakes.md` (two tests that fail under load in
  CI). Antigravity's checks of Phases 10 to 12a and the iCUE re-ask are still owed (CLIENTS.md).
- **Phase 12a complete** (2026-12-07): this PC's name masked in event text (#65), the owner's
  names out of the repository's files and a local privacy scan (#66), profile folders and SIDs
  masked in paths and command lines (#67), PRIVACY.md (#68), 30 days of errors without event ids
  and rule 8 (#69), the service log and the installer's output masked (#70); version 0.12.1 and
  `v0.12.1` from the wrap-up PR (Phase 12a summary below; `docs/PHASE12A_SUMMARY.md`). **Next:
  Phase 13** (distribution: design, then build; ROADMAP), with its installer items 6 and 7, and
  going public. Antigravity's checks of Phases 10-12a and the owed iCUE re-ask run after
  2026-12-10 (CLIENTS.md), not a release gate.
  The record of the phase, item by item:
  Phase 12a (from 2026-12-06): privacy and small fixes before distribution
  (ROADMAP Phase 12a), four items, one pull request each; `v0.12.1`; code only. **Item 1** on
  `phase-12a-pc-name`: this PC's name masked in event text, rule A5 (`build\p12a-batch1.md`,
  `-batch2.md`). Survey M1: the name only in event text (179 places in 30 days, 4 positions; 0 in
  480 calls of every other tool), so DESIGN's `system_snapshot` line was stale. The owner's
  condition, measured (M2, M2b): a whole-word rule would hide product names on a PC named OFFICE,
  WINDOWS, SERVER and others (up to 8 504 messages); the name positions with a path guard hide 0 and
  keep 179 of 179. Built: `eventlog_pcname.c` (A5, after A1, A2, A4; the order tested), A1's path
  guard (it masked `Microsoft Office\*\...` on a PC named OFFICE: 195 messages), the fully qualified
  name, `--dump masks` `pc_name`, a disguised lookalike fixture, `fuzz_privacy` (two idempotence
  defects with the address masks found and fixed before the build). Release 90/90, debug 90/90,
  asan 89/89; oracle 179 masked, 0 left, lookalikes 4/4, nothing longer; build c78a3c3d1c505920;
  Claude desktop re-checked cold (CLIENTS.md). `schema_version` stays 7. The first survey run
  printed a fragment of the name (a cut window); reports cleared, scripts fixed. **Merged: PR #65**
  (86f9a01; CI green: asan, debug, release, service).
  **Name cleanup** (owner's decision after item 1's final scan; branch `phase-12a-name-cleanup`):
  the owner's names were in two tests and four docs, and in 126 of 143 commits. The files now use
  invented names; `scripts\privacy-scan.ps1` (local, reads the names at run time, counts only) is
  run before each push (CONTRIBUTING.md); going public uses a fresh repository from the cleaned
  tree, a noreply author address, `build\` out (ROADMAP, a decision for that phase). Twice while
  surveying, a word-level slip printed part of a name in Claude's own tool output (not in any
  file): word-level masking is now the rule for anything shown from the owner's files.
  **Merged: PR #66** (0eeacfe). **Item 2** on `phase-12a-profile-paths`: rule P1, the event-text
  masks on paths and command lines (`build\p12a-batch3.md`, `-batch4.md`). Survey M6: 166
  profile-folder places through the tools, and one task's full SID in `startup_items` since Phase 5
  (a standing-rule defect). Built: `core/privacy_text.c` (mask, clean, cut), raw copies kept by the
  collectors, `collector_ops.pc_names`, masked fields in `process_detail`, `startup_items`,
  `services_overview`, `wmi_activity` and `--dump wmi`; `startup_items`' `entry` input masked, all
  matches listed with `entry_note` (C5); `--dump pathmasks`. The oracle found two rule defects,
  fixed: A2 read Chrome's `User Data\Crashpad` as an account, and A5 missed the name after
  `/user:`. Release 92/92, debug 92/92, asan 91/91; build 791d654bf5bfe149; oracle 153 folders and
  the SID masked, 0 other hits, distinct values and programs unchanged, nothing longer; no answer
  longer, cost unchanged (the first size run compared builds a minute apart; side by side,
  `process_detail` is 378 characters shorter over 62 calls). Claude desktop re-checked cold
  (CLIENTS.md). `schema_version` stays 7. **Merged: PR #67** (cc0911e).
  **Item 3** on `phase-12a-privacy-md`: `PRIVACY.md`, drafted from DESIGN section 7 and checked
  against the code; approved with the engineering team's edits (the service's footprint and its
  removal, the assistant chooses the options, names the user chose, the logs read, no lookups
  and no location, the measured history reach). Uninstall checked in `svc_install.c`: it removes
  the service and its key, both folders and the logs, a leftover ETW session and the permission;
  only Windows' own System log records and the user's front-end copy remain. Two findings: the
  service log holds the user's SID (with D2's installer output, now **item 5**), and process
  events on by default (a Phase 13 installer decision, ROADMAP). **Merged: PR #68** (9376d25), after
  one asan failure in `stdio_e2e` (a service host exited mid-test, unrelated to the docs) passed on
  re-run; no PR in this phase merged with a check failing.
  **Item 4** on `phase-12a-rare-device-error`: survey M13 (30 days at error: 412 events, 29 groups;
  `nvlddmkm` 153 16th, `rt640x64` 2 20th; neither in 24 hours). Batch 5 approved: C6 (30 days at
  error or critical without ids) and C7 (rule 8 in the description and the prompt), ordering
  unchanged. Found while testing the read limit: `providers` does not narrow the reading (compared
  after reading), so the read-limit reason names `logs`, `event_ids` and `minutes_back`. New
  `test_recent_events_rare` (both sides of the line; a 25 000-error log against the 20 000 limit);
  the fake reader stops at the limit like the real one. The CI race in `stdio_e2e` fixed as its own
  commit. Release 93/93, debug 93/93, asan 92/92; build 55ee5b7aeefb08e6; description +338
  characters, `tools/list` +372. Claude desktop without the skill found both device groups
  (CLIENTS.md). `schema_version` stays 7.
  **Merged: PR #69** (4f6bde4). **Item 5** on `phase-12a-logs-and-install` (added by the engineering
  team from item 3): survey M15 found one personal item in any log, the allowed user's full SID in
  `service.log` (39 lines, one per service start); no PC name, account name, profile path or e-mail
  in 3 700 front-end log lines. Batch 7 approved (L1-L7): the SID keeps its RID; logged inputs and the
  client's name get the event-text masks (mask, clean, cut, mask); the installer's output says who
  may connect in words, accounts `*\*`, SIDs by RID, Windows' own accounts by name, and notes when
  the command ran as an administrator other than the signed-in user (the over-the-shoulder case:
  today the administrator is allowed; Phase 13 item 7). New `svc/svc_names.c`, `test_svc_names`,
  `test_args` and `fuzz_privacy` checks. Found on the way: `privacy-scan` read tracked files only, so
  item 2's new test reached main with two invented addresses outside its allow-list (fixed; the scan
  now reads new files too); `build-all.ps1` printed the profile path (now `%LOCALAPPDATA%`). Release
  94/94, debug 94/94, asan 93/93; build cdeead8083511cfd. Oracle M16: the PC name, the account name
  and a full SID 0 times in the outputs of install (update and fresh), `--process-events`,
  `--etw-access` and uninstall, and in `service.log`'s new lines. `schema_version` stays 7.
  **Merged: PR #70** (075c5fd). CI green before every merge in the phase; #68's one asan failure
  (a service host exiting mid-test) passed on re-run before it merged. The wrap-up's (#71) first
  release run failed in `spinner_e2e` on a starved 2-core runner (CI run 47823825954; the MCP child
  killed at 30 s before it answered); no source change involved (summary, open items).
- **0.14.1, built and not yet released (2026-12-15).** A patch release in the public
  repository, three pull requests, version 0.14.1 in the tree with the fourth:
  #6 `recent_events` answers `messages_of` beside a `logs` that a client added at its default,
  a test that sends every input's default to every tool, a debug log line with a call's
  lists and objects, and a gap in the log line's masking closed (0.12.1 to 0.14.0);
  #7 `server_info` and `history` tell a service that is installed and not running from one
  that is not installed (`service.registered`, `service.windows_state`);
  #8 the bundle (`.mcpb`): the option `--bundle`, the packing script, a release of five
  files with the MCP Registry's `server.json`, the tag-only job `release_bundle`.
  `schema_version` stays 7. **Not yet shown by any run:** `messages_of` answered in the
  client that sent the defaults; installing the bundle in an AI app; the three tag-only
  jobs with the bundle. **Next:** `v0.14.1-rc1`, its session on the second laptop, a
  documents pull request with what was seen, the final tag, the gate, publication by the
  owner. Publishing to the MCP Registry is a step of its own after that, by hand.
  **2026-12-16 and 17: two release candidates and the laptop.** `v0.14.1-rc1` (run
  49791952906) ran the three tag-only jobs with the bundle for the first time, green. A look
  on the owner's PC with the rc's signed program started as a bundle starts it led to one
  change of the skill's bundle bullet (pull request #10), so `v0.14.1-rc2` (run
  49825615684, green) is the candidate the laptop saw. The session held: five files and
  their checks; the bundle alone; 0.14.0 to rc2 with the service; the service's state read
  from a standard account after a restart; the installer on top of a bundle; removal, the
  laptop clean. **Not shown: `messages_of` beside `logs` in a real client**, because the
  laptop's Claude desktop no longer added `logs` on 2026-12-16; the fix rests on the test.
  The changelog says what was seen in place of its two "Not yet shown by any run"
  sentences. **Next:** the workflow started by hand on `main` and its dry run for v0.14.1,
  read; the final tag; the gate on the laptop (G1 to G4, the final skill's zip in place of
  rc2's); publication by the owner; the download signed out.
  **Published 2026-12-17: `v0.14.1`,** on dc578f4, marked Latest and Immutable, five files.
  The summary is below ("0.14.1 summary"). **In the MCP Registry since 2026-12-17:**
  `io.github.RacerX64/winperf-mcp` version 0.14.1, published by the owner's hand with
  `mcp-publisher` v1.8.34; the registry's record equals the release's `server.json`
  (`docs/BUILDING.md`). Nothing of 0.14.1 is open.

## Practical notes (working on the owner's PC)

Gathered 2026-12-04 from every phase's lessons; read these before the first command of a phase.

**Shell and build**
- The owner's shell is Windows PowerShell 5.1: one command per line, no `&&` and no `&`. Scripts
  are pure ASCII (5.1 reads a BOM-less script as ANSI) and `.ps1` files keep CRLF.
- Build in a developer shell (`Enter-VsDevShell`, BUILDING.md); `scripts\build-all.ps1` does
  configure, build and test for `release`, `debug` and `asan` and writes `build\build-all.log`.
  Build `release` first: `/analyze` finds what GCC does not.
- **Stop at the first compiler error.** A failed build leaves the previous exe in place, so a
  `ctest` after it tests old code.
- LNK1235 ("corrupt or invalid COFF symbol table") on `wp_mcp.lib` or `wp_base.lib`: rerun the
  build line once before investigating. LNK1168: a client holds the exe (below).
- MSVC-only failures recur: C4310 on `(char)0xC3`, C4701 on a flag-guarded local, C6011 on an
  unchecked `malloc`, C6262 on large stack arrays, C4996 on `getenv`. Files stay under 420 lines
  (the lint).
- Norton scans new `.exe` files; `build\` is excluded on this machine.
- A new tool is named in more places than the registry: `svc_policy.c`'s route table,
  `test_schemas`' count, the playbook's routing step, `tests/e2e/stdio_e2e.mjs`'s expected
  `tools/list`, and the tool lists of `scripts/cost-run.mjs` and `scripts/memory-per-tool.mjs`
  (Phase 10: the e2e list was missed once and failed the build).

**Clients and the service**
- Clients run the installed copy (`build-all.ps1 -Install`, `%LOCALAPPDATA%\winperf-mcp`), never
  `build\`. Quit them first: a running client locks the copy. Claude desktop cannot stop one
  server from its settings, so it must be quit, and that also cuts Claude's link to the PC until
  it is started again: give the install steps before asking for it.
- After a rebuild, reinstall the service too (`--install-service` from an elevated terminal): a
  different build makes every call run in the front-end, and `history` unavailable
  (`version_mismatch`, D17). Check `server_info` before a client re-check.
- Claude desktop (Microsoft Store) keeps its config in
  `%LOCALAPPDATA%\Claude-Data\claude_pzs8sxrjxfjjc\`; "restart" does not restart it: quit from
  the tray and check `Get-Process claude*`. Its chats and Claude's own calls from a linked
  session reach the same server: leave Claude's calls out when reading `claude.log`.
- Antigravity rewrites its own config (keys sorted, arguments sometimes dropped): check it before
  editing. Its quota runs out; record its checks later rather than holding a release.
- Models describe their own calls loosely: measure on the server side (the log).

**Claude's side of the work**
- Claude cannot compile or run on Windows; it gives commands and waits for output. Its shell on
  the PC is a Linux VM that sees the repository folder only, not Windows processes.
- The owner makes every commit and push. The VM cannot delete files in the folder, so git
  commands that rewrite files or take locks (commit, checkout, pull) fail there: Claude edits
  files and gives the git commands. Files for a later commit wait under `build\` and are moved in
  with `Move-Item`.
- Send each revision of a file under a new name or check its checksum: remote tools can serve a
  cached copy.
- The VM's `/tmp` does not survive; keep any check-build script small and re-creatable.
- Some file transfers turn a written `\u` escape into the character itself (Phase 12: a regex in a
  PowerShell script, a Python edit): write non-ASCII bytes as `\x` escapes, or build the backslash
  in code, and check the file is pure ASCII before sending it.
- Event-log oracles format every event in the period (`--dump masks`): the tool formats only what
  it shows, so a fault in formatting can hide there (Phase 12's handle cache).
- Oracle scripts never print a network name, a hardware address or an IP address; a hand filter
  once let addresses into the chat.
- Git from the VM: read-only commands only, each with `GIT_OPTIONAL_LOCKS=0`. Without it even
  `git status` leaves `.git\index.lock`, which the VM cannot delete, and the owner's next commit
  fails or complains (Phase 13). Never `git stash`, `checkout` or anything that writes.
- A CI job stopped by GitHub's own time limit keeps no log. Every job has `timeout-minutes`, and
  the installer test stops and shows any setup still running after five minutes (Phase 13).
- The installer's Pascal is compiled only by CI. No line of an included `.pas` file may begin
  with a square bracket, comments included. `unins000.exe` starts a copy of itself and ends:
  wait for its `/RESULT` file. `CreateCustomForm` scales the size it is given.
- A page of steps for the owner to follow on another PC is checked like code: each "you should
  see" against what the script really prints (Phase 13's re-run plan had two that were wrong).

**From Phase 14 (2026-12-13)**
- MSVC's `/analyze` warns (C6387) when a handle is compared with only one of its two "no
  handle" values: test both `NULL` and `INVALID_HANDLE_VALUE` after an open.
- A test must not hold the text of a path the CI rule skips (`docs/` and the like):
  `ci_paths` reads the tests. A quotation counts, in a test and in a workflow step alike:
  installer text that names a path under `docs\`, quoted to check it, failed `ci_paths`
  (2026-12-14). In a script test the name is put together from two halves; in a workflow's
  pattern a dot stands for the slash; each with a comment saying why. And no semicolon in a
  CMake script test's problem text: CMake reads it as the end of a list item.
- Before asking the owner for a build, run in the sandbox every script test the change can
  reach, `ci_paths`' rule included, not only the tests that were written for it; and say
  which were run and which need the owner's build folder (2026-12-14: one build lost to
  this).
- **Before fixing what a client sends, read what it sends, from the client's own log.** Pull
  request #1 made `null` and empty lists count as not given, on a guess that Claude desktop
  sends them; a reproduction then showed only that the code refuses such calls, which was
  never in doubt. The gate showed the same refusals on the fixed build. The file in Claude
  desktop's log folder, on the laptop, held the program's own log lines, not the app's
  request: seven inputs where the app's window showed three, `logs` among them, written as
  `[..]` (2026-12-14; corrected 2026-12-15, when the same version of the app from the
  Microsoft Store sent no defaults on the owner's PC). To see a call's lists and objects,
  start the program with `--log-level debug` (since 0.14.1).
- An ordinary PowerShell window can open in `C:\Windows\system32` (opened from the search
  box on the test laptop). The sign of an elevated window is the state script's line "this
  window is elevated", or the diagnostics file's "ran not elevated", not the folder.
- `scripts\privacy-scan.ps1` skips the GitHub owner's name only when the folder has its
  `origin`: in a new folder, add the remote before the first scan, or the owner's name is
  counted in every file that has it.
- `gh api --template` prints a large number in scientific notation (an account id came out
  as `1.193385e+07`). Use `--jq`.
- Git "unable to write file .git/objects/...: Permission denied", several times in a row,
  while many new files are added: repeat the same command, with `git count-objects` between
  to see it move, and prove the result by the tree's hash (`git write-tree`). Cause unknown.
- The masking step of the laptop's script replaces account names and the PC's name. It
  does not know a name a person types into a note: every masked file is read by the owner
  before it leaves the laptop, and again before anything is quoted from it.
- A second session on a test PC starts from what the first one left: files in Downloads
  under the same names, notes under the same names, a skill in an account. Read the plan
  against that before the session, and put the first session's things aside by renaming.
- A pull request that changes only documents starts no CI run: say so when the work is
  planned, and do not promise a log.
- The words "Not yet shown by any run" may stand in this file and in a phase's summary, never
  in the current version's section of `CHANGELOG.md`: a release's notes are made from that
  section, `draft-release.ps1` refuses it for a release, and every full CI run makes the
  notes as a dry run (CONTRIBUTING).
- A check must not be able to match the text it is checking: search for a heading as a whole
  line, in its own capitals (CI run 49118302049).
- A script that ctest runs through Windows PowerShell must not use `Get-FileHash` or another
  script-defined command of PowerShell's utility module: on CI's runner it "is not
  recognized" there, though it works on the owner's PC and in a step that starts 5.1 directly
  (run 49135683789). Use the .NET class.
- PowerShell: `"$name: text"` does not parse; write `"${name}: text"`. A step that only a
  tag runs is parsed by nothing until then: read it for this.
- PowerShell 5.1's `Compress-Archive` writes entry names with backslashes; and PowerShell 7
  packs other bytes than 5.1 around the same file. A release's zip is written entry by entry
  by 5.1.
- Neither Claude nor the design reviewer runs anything in the repository folder between the
  owner's `git add` and the end of the push (a git object could not be written once during a
  commit, cause unknown; if it happens again, note the time and which conversations were
  connected).
- A comment-only change to a script still starts a full CI run: let it ride on the next
  change, and say so.
- Wording is the design reviewer's: a sentence found untrue against the code is brought back
  with what the code does and a proposed correction, before it is built.

**Measuring**
- Measure the answer, not only the worst case; measure a cost before designing on it.
- A Windows notice is not the event, and Windows' event order differs between runs: test on the
  real PC.
- QPC counts through sleep and hibernate: compare against the unbiased interrupt time before
  calling anything late.
- Check a timestamp's meaning against an independent clock before lining up oracle samples.
- `cost_ms` moves in 15.6 ms ticks: a budget under one tick cannot be judged.
- The whole Windows-free part of the tree builds with gcc on Linux (the schemas embedded by
  `cmake -P cmake/embed_schemas.cmake`), so most unit tests can be run in Claude's sandbox
  before the owner's build. It does not replace that build: MSVC's `/analyze` found what gcc
  did not (C6054 in 0.14.1's first pull request).
- **Windows PowerShell 5.1 writes a byte order mark into a started program's input when the
  console's code page is UTF-8**, at the moment it starts the program; writing bytes to the
  stream afterwards does not avoid it. The program then refuses the first message. The
  runner's code page is UTF-8 (inferred from CI run 49652969746), the owner's PC's is not, so
  a script that passed on the PC failed in CI. Give a started program its input from a file
  (`scripts\package-bundle.ps1`, `tests\oracle\compare_installs.ps1`), and try a script once
  after `chcp 65001`.
- A long line pasted into a PowerShell window can arrive as two lines, and the second half
  then runs as a command of its own. Keep lines for the owner short (2026-12-15).
- **An edit made by a script is read in the page afterwards, the whole section, before it
  is called done.** In 0.14.1 a script cut `docs\ROADMAP.md` at the first of two "To decide:"
  bullets: 72 lines of Phase 14 were repeated and the paragraph the edit was meant to
  correct stayed. It was reported as corrected, accepted by description and search, merged,
  and found two days later (2026-12-17).
- **Read each app's version at the start and at the end of every session on a test PC, and
  write both down.** Claude desktop on the laptop read 19.9903.1 on 2026-12-15, 19.28495.1
  on the morning of 2026-12-17 and 19.39161.0 that afternoon: it updates itself, and a
  session can straddle an update. The session of 2026-12-16, where its behaviour had
  changed, and the gate of 2026-12-17 did not record which version they ran.
- **A note for a test PC is opened by a command that names its folder**
  (`notepad C:\wp-test\notes\<name>.txt`), not saved through Notepad's dialog: at the gate
  the owner's notes went to Downloads, the mask script found none of them, and they were
  masked in a second pass (2026-12-17).
- **A release candidate and the release have the same build id when only documents changed
  between them.** The program file's SHA-256 tells them apart, not the build id
  (0.14.1's gate plan first said the build id would change).
- **Before a `gh` or `git` command that changes or deletes something, the folder is
  checked** (`git remote -v`, or the prompt). The archived private repository's folder and
  the public one's sit side by side; on 2026-12-17 a delete was run in the wrong one and
  found nothing.
- **At a consent page the owner stops and says what it lists before pressing Authorize,**
  and the page for such a step puts that stop on a line of its own. The same for any step
  that cannot be undone or that grants access to an account. On 2026-12-17 the registry's
  consent page was not read before authorizing; its listing was read afterwards and the
  authorization revoked.
- **`mcp-publisher` is checked by Sigstore, not by `gh attestation verify`,** which finds
  nothing for it (HTTP 404). The rule for this tool: a named release at least a day old;
  three SHA-256 readings that agree; then the release's `.sigstore.json` bundle verified
  with Sigstore's own verifier, requiring the identity of the registry's `release.yml` at
  the tag and GitHub Actions as issuer, before anything is unpacked (`docs/BUILDING.md`).
- On an update, the installer's screen for the AI apps shows greyed boxes and "Already set
  up. Nothing to do.": that is right, and the install goes on with Next. A page for a test
  PC says so (the owner stopped there for a while, 2026-12-16).

## 0.14.1 summary (published 2026-12-17)

A patch release in the public repository: seven pull requests (#6 to #11 and the wrap-up),
two release candidates, the final tag. `schema_version` stays 7; no tool's output changed
shape.

**What it holds.** `recent_events` accepts `logs` beside `messages_of` when it includes the
group's log or is the schema's default (#6), with a test that sends every input's default to
every tool, a debug log line that shows a call's lists and objects, and a gap in the log
line's masking closed. `server_info` and `history` tell a service that is installed and not
running from one that is not installed (#7). The bundle (#8): the option `--bundle`, the
packing script, a release of five files with the MCP Registry's `server.json`, the job
`release_bundle`. The pages and the version (#9), the skill's bundle bullet (#10), what the
laptop showed (#11).

**How it was released.** `v0.14.1-rc1` (run 49791952906) ran the three tag-only jobs with
the bundle for the first time. A look on the owner's PC changed one bullet of the skill, so
`v0.14.1-rc2` (run 49825615684) was the candidate the laptop saw, on 2026-12-16 and 17. The
documents pull request replaced the changelog's two "Not yet shown by any run" sentences;
a run started by hand on `main` (50077493210) showed the release script's dry run for
v0.14.1 complete; the final tag (run 50084142861) left the draft. The gate ran on the
laptop on the draft's files, then one short visit for the final bundle; the owner published
by hand, and checked the download.

**Shown on a real PC.** The five files and their checks, twice. 0.14.0 to the candidate and
the candidate to the release, with the service, signed over signed. The service's state
read from a standard account after a restart, and the assistant's words with the new skill.
The bundle installed in Claude desktop by two routes, its program the signed one, removed
without a trace; the installer on top of a bundle.

**Not shown.** A `messages_of` call with `logs` beside it answered in a real client: the
laptop's Claude desktop had stopped adding `logs` by 2026-12-16, and the fix rests on the
test. A newer bundle over an older one: the same version was not installed over itself,
and a higher version was not tried. Both are in the ROADMAP.

**What went wrong on the way; most have a practical note above:** a script's byte order
mark under a UTF-8 console (a failed CI run); a commit left out of a push; a script edit
that damaged a ROADMAP section and was reported as done; the laptop page's wording at the
installer's greyed boxes; the apps' versions not written down, twice; notes saved to the
wrong folder.

**Open.** Nothing of the release itself: it was published to the MCP Registry on
2026-12-17 (`docs/BUILDING.md`). The ROADMAP's candidates from the session remain. (The drafts of the two release candidates were deleted, rc1's before the
laptop session and rc2's after publication; their tags stay.)

## Phase 14 summary (complete 2026-12-15; in full: `docs/PHASE14_SUMMARY.md`)

The work was relayed between the owner and the design reviewer. Each pull request was
merged only after the design reviewer's answer, and one that changed more than documents
only after the owner's three presets and a green CI run whose log was read. A failed run
was never run again: its log was read first (three failed CI runs, each recorded in its
pull request).

| Item (starter prompt) | State |
|---|---|
| 1. Pages for strangers | done: README (#98), the guide (#99), SECURITY.md and issue forms (#100). The labels for adding the skill are in the guide, from the rc's session. Owed from the gate: the measured table's numbers |
| 2. GitHub Releases | built: the skill's zip (#104), `SHA256SUMS.txt`, notes and a dry run (#105), the draft job and the environment (#106). **First run 2026-12-14**, in the public repository: `v0.14.0-rc1`, run 49281966815, green, the draft read back |
| 3. The bundle | decided: 0.14.1 (ROADMAP; `build\p14-batch6.md`) |
| 4. Updates | documented (the guide, section 8). A signed-to-signed update was done at the gate: the rc's setup, then 0.14.0's over it; the build id changed for program and service, and both apps read "already set up" |
| 5. Phase 13's leftovers | done: the history message (#93), the silent exit code (#96), the actions (#94), the test switch (#95), five secrets (#106). The two tests that fail under load print their reasons (#92); not cured |
| 6. Going public | done 2026-12-13 (the plan's steps 2 to 5): one commit, CI green, public, two rulesets, the environment `signing`, private vulnerability reporting, immutable releases |
| 7. The gate | passed 2026-12-14 on 0.14.0's own files (the design reviewer's verdict), with one known limit stated in the pages: `messages_of` in Claude desktop |
| Added: the uninstaller's result and the screens' wording | done (#101, #102, #103) |
| Added: what the rc's laptop session showed | the pull request from `phase-14-rc1-results`: an input sent as `null` counts as not given; four installer texts; the notes' sentence and refusal; the pages |

**Tests:** 110 in release and debug, 109 under ASan (105/105/104 at the phase's first pull request). New:
`installer_words`, `installer_results`, `uninstaller_results`, `skill_zip`, `release_files`.
The installer job has 14 parts.

**Not shown by any run, in one place:**
- What a tag does: shown by `v0.14.0-rc1`, except three things (`docs\BUILDING.md`, "Still
  not shown by any run").
- On a real PC, still: the "Still not tested on a real PC" list of
  `docs\PHASE13_SUMMARY.md`, and from this phase: the advice under a `LEFT:` line for the
  record or an empty folder; the administrator step failing for real; screen 2's second
  layout, the box (at Text size about 150% the laptop kept each choice's text under it, and
  nothing was cut off, in the rc's session and at the gate); **hand removal of a kept entry,
  both ways** (Antigravity's Delete, and the written file steps for Claude desktop): at the
  gate only one entry was kept, Antigravity's was already gone after the uninstall, and no
  `winperf` entry was found in Claude desktop's file when it was opened, so neither route
  was followed.
- Seen at the gate on 0.14.0's own files (2026-12-14): the uninstaller's sentence "Usually
  the app was running: close it completely first." under a `LEFT:` line, with Claude
  desktop running; the result's line about the skill in each of its three cases; a
  signed-to-signed update; Windows' administrator prompt on an update and when the service
  is removed (the owner: the same publisher; not written out further). Not noted at the
  gate: the uninstaller's first-window sentence, and the label of Claude desktop's control
  for removing a left entry.
- The skill's sentence for the first minutes after Windows starts was observed once, not as
  a condition: asked while the service read `STOPPED`, Claude desktop said the service was
  not installed, did not say to ask again, and did not say to run the installer; it then
  retried by itself and answered through the service.
- Antigravity without the service: at the gate its own model was "unavailable" after nine
  retries, though the tool calls had answered. After an update of Antigravity it answered
  on a retry. Cause not established. With the service it answered everything, the twelve
  owed questions among them.
- Seen on the laptop with the rc (2026-12-14): the uninstaller's texts in a run with
  windows; a `LEFT:` line for an entry, with Claude desktop running; the skill added from
  the released zip; Windows' prompt on a first install with the service; an Intel
  adapter's fields; that Inno Setup calls the exit-code function in a run with windows.
- The sentences on what each install can see were read against the rc's comparison of the
  two installs on the laptop ("more of them, not all"). The table's numbers are the gate's.
- In no CI run: the Pascal's two new branches for the skill's line (set up before; moved
  now), and an entry left because an app is running.

**Found and recorded, not changed in 0.14.0** (ROADMAP): `history` covers another signed-in
person's programs (first candidate after the release); the service decides by session, not
by owner; a silent uninstall keeps no reason for a failed administrator step; a real unpack
failure is untested; the `--no-service` history sentence is wrong for a bundle's user.

**Owed and not a release gate:** of Antigravity's checks of Phases 10 to 12a, the twelve
questions of the plan's section B10 were answered at the gate, with the service
(2026-12-14); four stay owed on the owner's PC, the iCUE re-ask among them.
The issue for the two tests that fail under load, if not yet filed
(`build\p13-issue-flakes.md`, with this phase's readings: two starved-runner retries of
`spinner_e2e` and two readings near the 30% line on 2026-12-13; a third retry within seven
days, or one in a tag's run, goes to the design reviewer).

**For the next conversation:** `build\p14-plan.md` is finished, every step done; Phase 15
needs its own plan. The work is in the new folder since step 2
(`D:\download\winperf-mcp`, the public repository's clone). Both folders have to be connected
to the chat: the old one keeps its history and its `build\`, where the plan, the logs and
the laptop's notes are. **The skill was re-read by the design reviewer
against this phase's changes and changed in the wrap-up pull request (#107)**, in three
places: the installer's choice by its exact label, and what to do when `history` fails
anyway; Windows' own programs, more with the service, not all; and a rule for a PC shared
by several people. **The skill's Phase 13 change was seen on the laptop with the rc** (the
plan's B5.3: a question without the word winperf called the tools first, and not
`history`). The rule for a shared PC stays untested: one person uses the laptop.

## Phase 13 summary

Goal (owner, 2026-12-07; ROADMAP Phase 13): people other than the owner can install the server,
connect it to their AI assistant, test it and report back. One pull request per item; `v0.13.0`.
Decisions: `build\p13-batch0.md` to `p13-batch7-rerun.md`, `build\p13-screens.md`,
`build\p13-signing-plan.md`, and the design reviewer's answers between them. Evidence that is in
no pull request's description: `build\p13-evidence.md`. The full summary, with the verification,
the laptop runs, the slips and the lessons: `docs/PHASE13_SUMMARY.md`.

**What was built:** CI's rules and the "never" lints (#73); the research (#74); the allowed user
and process events off (#75); the configuration editor (#76); registration (#77, #79, #83, D22);
the diagnostics file (#78, D23); the front-end's log (#80, D24); `--verify-install` and
`--uninstall-user` (#81); uninstalling the service from the installed copy (#82); the
write-restricted token reported, `--start`, `--wait-on-error` (#84); the installer (#85, D25); the
bundle test, recorded (#86); signing in CI (#87); the fixes from the laptop's signed run (#88) and
from its re-run (#89). `schema_version` 7 throughout.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl /analyze`, release / debug / asan | all passed before each push with program source in it (105 / 105 / 104 at the end) |
| Registration | a failure injected at each step; a planted secret in no output; add then remove gives back the bytes (an empty file comes back as `{}`) |
| Diagnostics file | one of each kind of personal detail planted, none in the file; a new log message cannot be added without deciding its kind |
| Installer, CI | 13 parts; no network connection; layout at three text sizes; both Copy buttons masked; a silent run ends by itself |
| Signing | tags `v0.13.0-rc1` and `v0.13.0-rc2` signed; every signature checked; the self-test shows each refusal on every run |
| Second laptop (Smart App Control on, 150% display, standard account) | unsigned: blocked at the first double-click; signed rc1: the full plan runs, five things to fix; signed rc2: all eight changed items pass |
| CI | green on #73-#89 before each merge, the log read first |

**Still not tested on a real PC** (each is in the Phase 14 gate, ROADMAP): hand-removal of a kept
entry by the file steps; the uninstaller's [Copy this text]; Antigravity's Delete on an entry
whose command was changed; a first install with the service on the final build; SmartScreen's
words; a PC with Smart App Control off or in evaluation; the message when unpacking fails after
the service was removed.

**Known defects carried forward:** a silent install that ends NOT FINISHED can exit with code 0
(the `/RESULT` file's first line is the answer; ROADMAP); `history` without the service names a
developer document (reworded in Phase 14); `logfile_win` and `stdio_e2e` have each failed under
load in CI and passed on the next run (`build\p13-issue-flakes.md`).

**The skill's lines that Phase 13 made wrong.** `skills\winperf-diagnostics\SKILL.md` is the
design reviewer's, and the design reviewer updated it in the wrap-up pull request to cover the
four below: `server_info` is read first and `history` is not called when `service.state` is not
running; the process-event routes fall back when `service.process_events.state` is not running;
no past measurements without the service; "run the installer again" as the user's step. **The
updated skill is untested on an install without the service until the Phase 14 laptop run.**
What was wrong, as found:
- "Is the PC healthy / slow right now?": it calls `history` without looking first. The
  installer's first choice has no service, and `history` then fails (seen in Claude desktop on
  the laptop, 2026-12-11). `server_info`'s `service.state` says whether the service is there.
- "Sluggish while idle" and "Something keeps starting and stopping": both start from
  `history metric=processes`. Since 0.13.0 a new install has process events off, so on most
  testers' PCs there is nothing to read. The skill does not say so, or what to tell the user
  (run the installer again, choose the background service and tick "Record when programs start
  and stop").
- "Was it slow at a past time?": "about an hour, and it resets when the service restarts" does
  not cover the PC with no service, where there is no history at all.
- "What these tools cannot do", "Changing anything": the steps it has the assistant give are
  Windows steps. For "the service is not installed" the step is now "run the installer again";
  nothing in the skill says that, and the tool's own message still names `docs/BUILDING.md`.

**What not to build next, and why:**
- **A second install route now** (MSI, MSIX, winget, a bundle beside the installer): one route is
  tested end to end on a real PC; each further one needs the same.
- **An update check or self-update:** the installer and the program make no update check and
  contact no server for one. (Corrected 2026-12-13, Phase 14: this line said "contact no
  server", which is not true of the program once its one optional network test is switched
  on. The decision is unchanged.)
- **Turning Smart App Control off, instructions for it, or any exclusion:** a fixed rule.
- **Editing the OpenAI app's configuration:** it has not been shown to connect.
- **Masking what the screens show:** a real path is one the person can open; the Copy buttons
  mask and a sentence says what Ctrl+C does.
- **Forcing an exit code by ending Setup with a Windows call:** it skips Setup's clean-up; decide
  it with the route that needs the code.
- **Setup undoing its own changes itself for "Remove":** the uninstaller does it and is tested.
- **Reading or editing Windows' restart list:** the program never touches it; a restart removes
  the one leftover file.
- **Retrying a failed test in CI:** a real loss would be hidden.
- **A switch to make the third message box appear, now:** proposed for Phase 14.
- **A GitHub environment approval for signing, now:** it belongs with the public repository.

**Lessons for later phases:** an installer's script is first compiled by CI, so give every job a
time limit before the first hang; test a silent run with the fewest switches a script might
pass; a stand-in in a test must do what the real thing does; a test switch must act where a
person acts; wait for the result, not for the process that was started; a 150% display and a
standard account are found on a real PC; where Smart App Control is on, an unsigned build does
not run at all; what a person copies is what the screen shows; a test plan can be wrong, so
check each "you should see" against what the script prints.

**Last commands of the phase** (after the wrap-up PR merges; the tag's run signs, so its
federated credential is created first and deleted afterwards, BUILDING.md "Signing a release"):
```
git switch main
git pull
git tag -a v0.13.0 -m "Phase 13: distribution"
git push origin v0.13.0
```

## Phase 12a summary

Goal (owner, 2026-12-06; ROADMAP Phase 12a): privacy and small fixes before distribution, four
items, one pull request each, code only; item 5 added by the engineering team from item 3;
`v0.12.1`. Decisions: `build\p12a-batch1.md` to `p12a-batch8.md` and the engineering team's
answers between them. The full summary, with the verification, the client re-checks, the slips and
the lessons: `docs/PHASE12A_SUMMARY.md`.

**What was built:** A5, this PC's name in five name positions of event text (#65); the name
cleanup and `scripts\privacy-scan.ps1` (#66); P1, the event-text masks on every path and command
line a tool shows, and `entry_note` (#67); `PRIVACY.md` (#68); 30 days at error or critical
without ids and rule 8 (#69); the service log's SID, logged inputs, the client's name and the
installer's output masked (#70). `schema_version` 7 throughout.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl /analyze`, release / debug / asan | all passed before each push (94 / 94 / 93 at the end) |
| A5 | 179 masked, 0 left; pretend names OFFICE, WINDOWS and others: 0 false positives (M2b) |
| P1 | 153 folders and 1 SID masked; 0 other hits; no value or program merged (`--dump pathmasks`) |
| 30 days at error | both sides of the line tested; the read limit with 25 000 errors; on the PC 412 events, 159 ms |
| Logs and installer | the PC name, the account name and a full SID 0 times in every output (M16) |
| CI | green on #65-#70 before each merge |
| Clients (CLIENTS.md) | Claude desktop re-checked items 1, 2 and 4 cold (item 4 without the skill) |

**What not to build next, and why:**
- **Rewriting logs from before 0.12.1:** it changes evidence; uninstall already deletes them.
- **Masking names the user chose:** no shape tells them from product names.
- **Masking program names in log lines:** they are what the tools report.
- **`providers` in Windows' query:** changes what a 30-day call reads; no PC measured hits the limit.
- **Reordering event groups, or a list of the groups cut:** other answers rely on the order;
  `top_n` 50 reaches them.
- **The driver's service name in `disk_net_activity`:** network adapters only; rule 8 suffices.
- **A finer A4 rule for git remotes:** it would unmask `name@host` in event text.
- **A "masked" flag per field:** clients read `*` correctly; it adds size everywhere.
- **The privacy scan in CI:** it would store the names (the owner's rule).
- **The allowed-user and process-events defaults, now:** Phase 13 installer items 6 and 7.

**Lessons for later phases:** search new files as well as tracked ones before a push; developer
scripts print paths too; test the advice a tool gives, not only what it does; compare builds side
by side at the same moment; a re-check without the skill is the test of a description; mask after
a cut as well as before.

**Last commands of the phase** (after the wrap-up PR merges and CI is green on `main`):
```
git switch main
git pull
git tag -a v0.12.1 -m "Phase 12a: privacy and small fixes before distribution"
git push origin v0.12.1
```

## Phase 12 summary

Goal (owner, 2026-12-05; ROADMAP Phase 12): fixes from client testing, five items in a fixed
order, one pull request each; item 5 measured and reported only; `v0.12.0`. Not in this phase:
distribution (Phase 13), stored history, the daily report, trace tools, tier 3. Decisions:
`build\p12-batch1.md` to `p12-batch9.md`, the engineering team's answers in between, and the
decisions log below. The engineering team's summary: `docs/PHASE12_SUMMARY.md`.

**What was built:**
- **Item 1, `recent_events` pages (PR #59, `schema_version` 7):** identical messages folded into
  one row with `count` and `first_utc`; pages of up to 50 rows within about 12 000 characters; an
  opaque `next_cursor` on the event record number, parsed strictly; `messages_covered`; a page ends
  after 5 000 events formatted and always makes progress; a cleared log noticed. `--dump eventpage`.
- **Item 2, uptime and the kind of power-on (PR #60):** `host.running_s`, `last_power_on` and
  `last_start_from_off` from the System log by a fixed rule (`unknown` for anything else), null
  with a `degraded[]` reason when the log cannot say; kept between calls (a 36 ms read). The
  description says why uptime counts through Fast Startup and sleep. `--dump boot`.
- **Item 3, account names and addresses in event text (PR #61):** rules A1-A4 and B1-B3 after the
  SID and instance-ID masks, before the cut; accepted limits A5 (the PC's name alone), B4 (host
  names) and "from"/"to" (DESIGN section 7). `--dump masks`, the oracle. Fixed on the way: the
  message-format handle cache closed cached handles once full (19 311 of 30 985 messages null in
  the oracle; 330 after).
- **Item 4, the "?" around dates (PR #62):** U+200E, U+200F and U+061C removed from event text
  before the masks where a neighbour is not a letter or digit; a DESIGN section 7 exception.
- **Item 5, a 30-day lookback at error or critical severity:** measured, not built (below).

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl /analyze`, release / debug / asan | all passed before each push (89 / 89 / 88 at the end); one `/analyze` C6385 in a test caught in item 1 |
| Event pages | every page of four groups joined with no gap or overlap (`Get-WinEvent`, M2); worst answer 11 189 characters; memory flat (a per-event scratch arena) |
| Power-ons | a hand-checked list of 23 in 30 days; the clock jitter 16.3 ms against a 1 000 ms threshold (M5); a call that reads +40 ms (front-end) / +60 ms (service), a kept call nothing measurable (M6) |
| Masks | `--dump masks` over every event of 30 days: 1 066 messages changed, none longer, the 685 non-address dotted values unchanged, every IPv4 mask a Time-Service peer; a fixture of 108 real versions |
| Marks | 4 717 in 30 days, all U+200E, all at word edges (M9, M10); 4 747 dropped and 0 kept in the rerun (M11) |
| Robustness | `fuzz_privacy`: never longer, idempotent, UTF-8 kept valid; two idempotence defects found and fixed |
| A 30-day error lookback (M12) | 419 events, 29 groups, 141 ms against 90 ms for 24 hours, no new worst case; the Ethernet errors of 2026-11-29 rank 20th of 29 |
| CI | green on #59-#62 before each merge |
| Clients (CLIENTS.md) | Claude desktop re-checked every item cold; Antigravity owed after 2026-12-10 |

**What not to build next, and why:**
- **A time-based cursor (`before_utc`):** 30 or more events share one millisecond on this PC.
- **Folding by a skeleton with numbers blanked:** it hides KB numbers, versions, error codes and
  pids, which are often the answer.
- **Cursor state in the server:** it contradicts the stateless design and the one-call rule.
- **`uptime_s` counted from the last power-on:** it would change a field's meaning; it matches
  Task Manager's Up time, and the new fields explain it.
- **The Fast Startup setting or Kernel-Boot 27's `BootType`:** undocumented; the log's sequence
  is the better evidence.
- **A list of power-ons in `system_snapshot`:** `recent_events` with those event ids gives it.
- **Masking every IPv4-shaped number:** 335 versions against 104 addresses in 30 days.
- **Masking the user's name everywhere, or whole providers:** a name list cannot be known on
  another PC; the rest of those messages is the useful part.
- **Masking host names, or "from"/"to" as address words:** nothing tells a host name from a
  product name, and both words precede versions; no address followed them in 30 days.
- **Removing every invisible character, or changing `text_clean` for all callers:** overrides,
  isolates, zero-width and tag characters hide or reorder text; names elsewhere keep the marker.
- **The 30-day severity lookback, now:** measured only, as agreed. Cheap, but rare device errors
  sort below noisy ones (20th of 29 groups); how a client finds them is Phase 13's decision.
  Changing the group ordering: not recommended, other answers rely on it.

**Lessons for later phases:**
- **An oracle that formats everything finds what the tool hides:** the handle-cache bug showed
  only when every event of 30 days was formatted.
- **Fuzz for idempotence where masks interact:** masking twice must change nothing; it found two
  defects the unit tests did not.
- **Count a refinement before building it:** the word-edge rule was checked on all 4 717 marks.
- **In a text pipeline, removal runs before the masks:** otherwise it can expose what a mask
  would have caught.
- **`server_info` before every re-check:** one re-check found the service on the previous build.

**Last commands of the phase** (after the wrap-up PR merges and CI is green on `main`):
```
git switch main
git pull
git tag -a v0.12.0 -m "Phase 12: fixes from client testing"
git push origin v0.12.0
```

## Phase 11 summary

Goal (owner, 2026-12-04; ROADMAP Phase 11): network test and measure, **tier 2 only** (latency
and loss), `v0.11.0`; tier 3 (throughput) not designed or built. Item 0 first (a routing hint),
then item 1 (the ping tool) in a fixed order: measure, bring the D7 exception and the contract,
build. Decisions: `build\p11-batch0.md` to `p11-batch2.md`, the owner's and the engineering team's
answers in between, and the decisions log below.

**What was built:**
- **The Phase 10 summary on `main` first (PR #53):** it had been committed to a branch only.
- **Item 0, a route to driver facts (PR #54):** one sentence in `recent_events`' description (the
  engineering team's wording, 239 characters in `tools/list`) and one prompt line; Claude desktop
  then answered Phase 10's driver question from `disk_net_activity` in 2 calls.
- **Item 1, `network_latency` (PR #55, DESIGN D21):** measured first with `--dump ping`, in the
  front-end only (the engineering team ruled the service out before a probe was built); then the
  exception and the contract approved with changes; then built. ICMP echo, IPv4, each request
  from one interface's own address, to its gateway and to the owner's `--ping-public` address
  (no default); round-robin, 1-5 requests, at most 4 interfaces, a 10 s deadline; `ok` only when
  every request was answered; never an address. Gated by a new `gate` bit in the tool registry,
  the pattern for any later flagged tool. A lint rule and an import-table test keep every other
  path from sending.
- **The investigation (FINDINGS 2o):** the 100 Mbit/s link has no loss and lower, steadier latency
  than Wi-Fi to the gateway and to the internet: the 2026-11-29 fault limits its speed only.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, release / debug / asan | all passed before each push (84 / 84 / 83 at the end); one `/analyze` C6385 (a median index) caught and fixed before item 1's first push |
| Measurement (`--dump ping`) | unelevated works; Norton silent; binding verified with pktmon counters (4 and 4 bound, the adapters' own); the source lookup sends nothing (1 200 calls, zero counters); Windows waits at least ~500 ms |
| Oracle | within 1 ms of `ping -S` on every minimum and median, both interfaces, gateway and 1.1.1.1 |
| Size | 1 099 characters on the owner's PC; 3 280 worst case; `history` unchanged (6 029 tokens) |
| Nothing else sends | no echo request from any other tool (pktmon, ICMP only, against a baseline); `imports_check`; lint |
| The flag | absent and "Unknown tool" when off; listed and `active_tests` when on; 13 refused command lines (`stdio_e2e`) |
| CI | green on #53, #54 and #55 before each merge |
| Clients (CLIENTS.md) | Claude desktop re-checked items 0 and 1 (2 calls each, the intended tool first); Antigravity owed after 2026-12-10 |

**Open, recorded:** Claude desktop's re-check said the tied routes "alone could explain" lag that
comes and goes (unsupported; not built into a rule until a client acts on it). Antigravity's
checks. The owner's Claude desktop configuration keeps `--enable-ping --ping-public 1.1.1.1`.

**What not to build next, and why:**
- **Tier 3, throughput:** a heavy active test needs its own D7 exception, an endpoint whose terms
  allow automated use, byte caps and a metered-connection check; it was not in this phase.
- **Unbound pings (Windows chooses the interface):** with tied routes they went through either
  adapter with no pattern, so their numbers cannot be credited to a link.
- **IPv6 in `network_latency`:** the owner's PC has no IPv6 default route, so nothing could be
  measured or checked against an oracle; build it on a PC that can.
- **A default public address:** no resolver operator offers ICMP echo as a service, and the
  project should not choose a third party for every user.
- **Sub-millisecond times** (the steady-clock call time): finer than Windows' whole milliseconds,
  but it includes the call's own overhead and has no oracle.
- **Pings from the service, or a service probe:** the engineering team's line (M3): the service
  stays as it is, and the front-end needs no help (it works unelevated).
- **Background latency sampling in `history`:** it would send traffic with no call asking for it,
  and `history`'s worst case is at 6 029 of 6 100 tokens.
- **Traceroute:** more traffic to more third parties and more addresses to hide, to answer a
  question (local or provider) the gateway and one public target already answer.
- **More than 5 requests per target:** loss resolution would improve, but the 10 s deadline holds;
  the description tells the model to repeat the call instead.
- **A DNS capture by process** (the DNS client's event log): enabling that log changes the
  installed system; the import table already shows the program cannot look up a name.

**Lessons for later phases:**
- **Measure the claim that decides the feature:** binding to an interface was the main use, and
  only the adapter counters could show it worked (and that unbound did not).
- **One filter per capture:** a capture that adds two filters' counts cannot attribute either; the
  ICMP-only rerun against a baseline gave the answer the first could not.
- **Ask what the platform floors:** Windows' ~500 ms minimum timeout changed the caps' arithmetic.
- **A test's wording can be the contract:** the engineering team's "3 of 4 lost must not read ok"
  became a status and a test.
- **No placeholders in commands:** one `Copy-Item` was given with `<...>` in it; every command after
  it was written out in full.

**Last commands of the phase** (after the wrap-up PR merges and CI is green on `main`):
```
git switch main
git pull
git tag -a v0.11.0 -m "Phase 11: network test and measure, tier 2"
git push origin v0.11.0
```

## Phase 10 summary

Goal (owner, 2026-12-04; ROADMAP Phase 10): client-found usability, six items found by clients
on the owner's PC, one pull request each in the order #42, #37, #38, #43, #39, item 6, then
`v0.10.0`. The owner added the instance-ID mask after item 6's re-check. Decisions: batches 1-5
(`build\p10-batch*.md`), the owner's answers in between, and the decisions log below.

**What was built:**
- **Item 1, which link carries new traffic (PR #45, #42):** `default_route` per interface (the
  combined metric, `preferred`, `tied`; on a tie Windows' own pick through `GetBestInterfaceEx`,
  measured with pktmon to send no packet), `default_route_elsewhere`, and `speed_duplex` on wired
  rows from the driver key (auto, or the forced speed; the fastest offered).
- **Item 2, a pid by name (PR #46, #37):** `find_processes`, newest first, 40 rows and a 20 000
  character budget; pointed to from three tools and the playbook.
- **Item 3, smaller `history` lists (PR #47, #38):** 10 rows and 5 runs by default (about 12 100
  characters became about 7 900), `max_rows` and `max_runs`.
- **Item 4, the next process's command line (PR #48, #43 closed):** measured and not built:
  56 of 56 starts caught, every read refused (a service's child), and the service never reads
  command lines. `--dump nextproc` kept.
- **Item 5, exit-only names (PR #49, #39):** full names and parents from the last snapshot;
  `name_cut` otherwise; `parent_pid` null when unknown (a defect fix).
- **Item 6, driver facts and event drill-down (PR #50):** `driver` on interface rows (provider,
  version and its numbers, date, `installed_utc`); `recent_events` `event_ids`, 30 days for narrow
  queries, `messages_of`, `log_reach`.
- **The instance-ID mask (PR #51):** device instance IDs in event messages keep their enumerator
  and device part; the instance part and any Bluetooth address become `*`.
- **The investigation (FINDINGS 2l, 2n):** the 2.5GbE adapter's 100 Mbit/s link is negotiated,
  not forced; it ties the route with Wi-Fi; the Realtek driver has not changed since 2026-08-22;
  the driver itself logged two Hardware IO errors on 2026-11-29. What is left is the cable, the
  port, the device at the other end or the chip.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, release / debug / asan | all tests passed on the owner's PC for each item (79 / 79 / 78 after item 6; the debug build's C4701 caught once and fixed before the push) |
| Default route | `Find-NetRoute`, `Get-NetRoute` and the lookup agree; 0 packets in 600 lookups (pktmon) |
| `find_processes`, exit-only names | `Get-Process`; a 26-character spinner across a service restart named in full |
| Driver facts | 15 devices equal to `Get-NetAdapter` and `Get-PnpDeviceProperty`; 5.7 ms; nothing refused unelevated |
| Event drill-down | a 30-day 8-id query in 60-63 ms (PowerShell 190 ms); 277 = 277 Windows Update installs; the worst `messages_of` answer 10 867 characters |
| Instance-ID mask | survey of 31 491 messages; 600 000 fuzz runs; the live PCI ID masked through the service |
| CI | green on every PR; two races found and fixed in tests (`spinner_e2e` on #47, `pipe-limits.ps1` on #51) |
| Clients (CLIENTS.md) | Claude desktop re-checked on every item; Antigravity owed after 2026-12-10 |

**Open, recorded:** ROADMAP candidates: repeat folding in `messages_of` (B2; 21 of 30 alike), a
routing line from driver questions to `driver` (Claude desktop did not use it). Antigravity's
checks and the iCUE re-ask after 2026-12-10. Main's item 2 subject reads "(#<PR number>)".

**What not to build next, and why:**
- **A watcher for the next process's command line** (#43's alternatives): its one case is a
  service's child, which an unelevated front-end cannot read; about 7.6 % of a core to watch;
  the service reading command lines reverses a DESIGN 7 decision (it never reads one).
- **Process-creation auditing (event 4688 with command lines):** it changes the installed
  system's audit policy and puts every command line in the Security log.
- **A 30-day lookback for `providers` alone:** providers are matched after reading, so it reads
  every event (21 466 in 30 days here, past the 20 000 limit); putting caller text in Windows'
  query would break DESIGN 7.
- **Repeat folding (B2) before a client wastes calls on it:** Claude desktop read 30 alike
  messages and still answered right.
- **Driver facts for GPUs and disks before a question needs them:** the reader is ready, but
  each new field costs every answer its size.
- **Unloading the GPU vendor library** (Phase 9): it returns no memory.

**Lessons for later phases:**
- **A tool's route matters as much as its data:** Claude desktop answered the driver question
  from the event log and never read `driver`.
- **Ask what a log covers before reading its silence:** the event log could not see a driver
  installed 3½ months ago; `installed_utc` could (`log_reach` now says so).
- **Test what a check protects, not one timing:** both CI races were tests expecting one order
  of two events that Windows does not fix.
- **Survey real text before writing a mask:** most `word\word\word` in event messages were paths.

**Last commands of the phase** (after the wrap-up PR merges and CI is green on `main`):
```
git switch main
git pull
git tag -a v0.10.0 -m "Phase 10: client-found usability"
git push origin v0.10.0
```

## Phase 9 summary

Goal (owner, 2026-12-03; ROADMAP Phase 9): opt-in command lines, program versions (added by the
engineering team), network link facts and the GPU vendor library unload, one pull request each in
the order 1, 4, 2, 3, then `v0.9.0`. Decisions: batches 1, 2, 3 and 4 (`build\p9-batch*.md`) and
the decisions log below.

**What was built:**
- **Item 1, command lines (PR #36, Issue #4 closed):** `process_detail` `include_command_line`,
  read in the front-end with the user's own rights through
  `NtQueryInformationProcess(ProcessCommandLineInformation)` and the limited right alone; never
  in the service. The NUL rule (never more than Task Manager); cleaned, cut at 1 024 characters,
  never logged.
- **Item 4, program versions (PR #40):** five version fields, always in `process_detail` and with
  `include_versions` in `services_overview` and `startup_items`; local fixed drives only; no code
  of the file runs. **The application manifest** (decision A): without it Windows reported its own
  files as 6.2.
- **Item 2, link facts (PR #41), `schema_version` 6:** `medium`, both link speeds (null when not
  connected, a bug since Phase 4), `utilization_pct` per direction, and the `wifi` object from four
  WLAN queries; the network name and access point address never read.
- **Item 3, the GPU vendor library (PR #44, Issue #31 closed):** measured, not built: the memory
  does not return after unloading. D9 reworded; `--dump gpuunload` kept.
- **Rule 7:** a two-snapshot window never sees a brief process; starts and exits are a `history`
  question (`top_processes`, `process_detail`, the playbook).

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, release / debug / asan | all tests passed on the owner's PC for each item (72 / 72 / 71 after item 4) |
| Command lines vs `Win32_Process` | 206 identical unelevated, 373 elevated; none that WMI read and we refused |
| Versions vs .NET and Properties | identical; 75 Windows files read 6.2 without the manifest, 0 differ with it |
| Link facts vs netsh and Get-NetAdapter | Wi-Fi off, disconnected, connected at 6 GHz; location allowed and denied; no prompt; service and front-end identical |
| GPU library unload (50 cycles) | the library and ten modules stay mapped, 21 MiB; no leak; a reload 12-17 ms |
| Size | command line at most +2 091 characters (about 610 tokens); versions about 212 characters a services row |
| Clients (CLIENTS.md) | command lines right whenever the pid was known; versions compared part by part; the 100 Mbit/s Ethernet link found by both; the iCUE loop missed, then found after rule 7 |

**Open, recorded:** Issues #37 (a pid by name), #38 (`history metric=processes` default size),
#39 (exit-only 14-character names), #42 (the default route), #43 (the next process's command
line); Antigravity's iCUE re-ask after 2026-12-10.

**Lessons for later phases:**
- **Finding the pid is half the question.** Command lines worked whenever the client had a pid;
  idle processes could not be found by name (#37).
- **A tool's description must say what its window cannot see.** The iCUE miss was a description
  gap, not a reading error (rule 7).
- **Measure before building on a hope.** Unloading NVML looked like a memory saving and gave
  nothing back.
- **Windows' own files need the manifest** to report true versions; any version check on Windows
  files should start there.

## Phase 8 summary

Goal (the owner's list, 2026-12-03; ROADMAP Phase 8): a consolidation release, v0.7.1 (Issue #29
and `history` usability), then a go/no-go on the gated trace tools. Batch 1 (`build\p8-batch1.md`)
brought three contract decisions and the trace assessment; the owner and engineering decided
(decisions log). Four commits on `phase-8-consolidation`.

**What was built:**
- **Issue #29:** a suspend notice's mark taken only by the resume notice or a gap over 2 s
  (29.1); the first cross-check after a wake held back once unless the session has delivered
  (29.2); every UTC from the nearest system reading (29.3, C1); a stop delivered before its start
  joined to it instead of the start being dropped, the likely cause of the unexplained miss,
  logged when it happens (29.4).
- **`history` schema 5:** runs (three or more with one name and parent name, exact times, at
  most 10 s each; a burst is a run) with count, first and last start, median interval, lifetimes,
  the three most common exit codes, `exit_codes_more` and `exits_nonzero`; at most 8, largest
  first, the rest counted; `coalesce: false` for the rows. For `metric=processes` the period ends
  at `complete_through_utc` while it is given, with `after_complete_through`. One bump for all
  three; limit 6 100 tokens.
- **Split for the 420-line limit:** `core/hist_etw_index.c`, `core/hist_query_events.c`,
  `core/hist_time.c`, `tools/history_events.c`.
- **ROADMAP:** the trace tools deferred with their trigger; Phase 9 set; phases renumbered.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings; 66 / 66, 66 / 66, 65 / 65 (the lint caught `hist_etw.c` at 450 lines once: split) |
| Worst-case size | `metric=processes` with 8 runs and 22 rows, every name at the cap: 6 029 tokens (limit 6 100) |
| `name=cuepkg.exe` on the PC | 30 rows (about 2 570 tokens) → one run of 141 (about 104); unnamed: 5 runs + 19 rows, every process of the 5 minutes, not cut |
| Build loop, 0.7.1 work | 44 739 starts, 0 lost, no miss, no reorder (29.4 neither confirmed nor ruled out) |
| Sleep (90 s) and Fast Startup (187 s), 0.7.1 | correct gap labels; the cross-check held once after each wake; **no loss period** (v0.7.0: 75 s and 210 s); the same service pid through Fast Startup |
| Clients (CLIENTS.md) | both gave the spinner's exact times; both read the `cmd.exe` burst as a run, then asked for its rows with `name` and `coalesce=false`; both answered "what keeps starting processes" from the runs; one understatement (FINDINGS 2i) |
| DPC/ISR at idle (for the trace decision) | DPC about 0.1 %, interrupt about 0.25 % of the machine; busiest processor at most 2.7 % / 2.3 % (ROADMAP "Deferred") |

**Open, recorded:** #29.1's exact morning order is covered by a unit test, not rerun on the PC
(Windows did not repeat it); 29.4 awaits a logged case; #30 (ring reach), #31, #32 (in part
answered by runs), #33; the draft Issue on exit-only names.

**Lessons for later phases:**
- **Measure the answer, not only the worst case.** The 30-row `cuepkg.exe` answer was well within
  every limit and still useless; the live size and coverage told the real story.
- **Give each summary a way back to its rows.** Both clients used `coalesce: false` with `name`
  the first time they needed detail; the description saying how was enough.
- **Read engineering's wording against the code.** "Further distinct codes" would have changed a
  tested field; checking it before building saved a contract change.
- **The workspace `/tmp` does not survive:** keep the Linux check-build script small and
  re-creatable (it is rebuilt in under a minute).

## Phase 7 summary

Goal (the owner's list, 2026-12-02; ROADMAP Phase 7): exact process starts and exits from a
real-time ETW session in the service, the one standing exception to D7 (DESIGN.md D20),
through `history` and `server_info`, checked on the owner's PC and in both clients. Taken
ahead of the gated trace tools, which became Phase 8 (owner, 2026-12-03). Design:
`build\p7-design.md` (not in git; its decisions are in DESIGN.md D18 and D20 and in the
decisions log below), COLLECTOR_NOTES 19-28, FINDINGS 2c-2g, TOOLS.md sections 1 and 12.

**What was built:**
- **Step 0, measured first** (COLLECTOR_NOTES 19-20): the minimum permission
  (`TRACELOG_CREATE_REALTIME` on our own session GUID only); delivery, loss and cost with
  `--dump procevents` (delivery 0.39 us an event; parsing through TDH would cost 12.97 us, so
  fixed offsets per event version); `EVENT_TRACE_INDEPENDENT_SESSION_MODE` (without it 91-95 %
  lost beside another session under a build, with it 0).
- **The session in the service:** `Microsoft-Windows-Kernel-Process` keyword 0x10, start v4
  and stop v2 parsed by a pure, bounds-checked parser with masked real fixtures and a fuzz
  target; unknown versions never read, named once, kept in the ring; a lock-free queue to
  the service thread (D18); the switch as a pure state machine (`core/procev_ctl.c`),
  reloaded by control code 200; stopped on stop, shutdown, uninstall, and by name after a
  crash.
- **In the ring:** one row per process with exact times and exit codes; loss, disabled and
  failed periods with cause codes; a snapshot cross-check, back-dated on failure; liveness
  for `complete_through_utc` (`core/procev_live.c`); late events judged on ETW's own delay
  against the 5 s margin, the queue drained at each `history` call.
- **`history` schema 4:** `process_events` (source, `complete_through_utc` and its reason,
  `last_cross_check_utc`, `oldest_event_utc`, late and lost counts, periods), exact
  `exited_utc` and `exit_code`, `start_source` / `exit_source`, `counts_exact` per bucket;
  `name` (one process's events before the newest-30 cut; checked like an identifier, D12).
  `server_info.data.service.process_events`: the session state from the pipe greeting.
- **`--process-events on|off`** (elevated, prints every change and its undo); on by default
  for a new install, with a DESIGN note to reconsider before distribution.
- **One rule for periodic schedules** (`core/sched.c`): next due from the previous due time.
- **Delays that span a sleep or hibernate** are counted apart (`core/procev_sleep.c`, QPC
  against the unbiased interrupt time), so "late" keeps meaning the margin is short.
- **Memory:** our own allocations and every heap in the 10-minute line; two alarms (24 MiB,
  48 MiB with a GPU vendor library loaded); the private-bytes steps with tool calls were
  default-heap fragmentation, closed 2026-12-02 (COLLECTOR_NOTES 22, FINDINGS 2f).

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings after the C4701 fix; every ctest passes (64 tests in CI run 47126135898; 66 with `hist_name` and `history_schema`) |
| CI (PR #28) | four jobs green; the runner's start and stop versions read; "no spinner_e2e retries" |
| Cost | about 1.0 us an event during a heavy build (gate: 9 us); ETW thread 0.0014-0.0082 % and draining into the ring 0.0006-0.0050 % of one core per 10-minute window (2026-12-03) |
| Delivery | ETW's delay at most 3.04 s at idle and under a build (margin 5 s); 0 late since start in every run, apart from events held through a sleep (counted apart) |
| Liveness | live 600 s of 600 during a build; the only not-live seconds are at the session's start |
| A: 200-process burst | all 200 with `etw` sources; exit codes match; times within 1 ms of `GetProcessTimes` |
| B: session stopped mid-burst | `failed` at "ProcessTrace (ended while running)"; `--process-events on` restarts it; the period closes |
| C: `taskkill /f`, recovery on and off | the leftover session stopped at the next start, or by uninstall |
| D: a second `logman` session | 0 buffers lost |
| Sleep and Fast Startup | the session survives both; gaps as in COLLECTOR_NOTES 27 (one known limitation, #29) |
| Clients (CLIENTS.md) | both give the spinner's exact start and exit (16:07:23.192 / 16:08:23.278 UTC) through `name`; both find five 17 ms `cmd.exe` runs with exit codes 41-45 among 140 starts a minute; both answer "since when" from `server_info` |
| Reach | 16 384 rows: about 2 h at idle, about 3.2 minutes of a heavy build (#30) |

**Found and fixed on the way:**
- The drain ran 2 s apart (scheduled from "now"); now on a fixed grid, with the loop's wait
  honouring the due time.
- `since_utc` moved between greetings and across a clock correction; now recorded once per
  state (P4-2).
- After a Fast Startup, events held through the hibernate counted 50 s "late"; now counted
  apart.
- `seen_samples` 0 (a process only the session saw) broke the published schema's minimum 1,
  and Claude desktop refused the result; the schema now allows 0, and a new ctest
  (`history_schema`) checks every `history` result the unit test builds against the schema.
- Antigravity could not reach the spinner's exact times: two loops on the owner's PC filled
  the newest 30 within a minute (FINDINGS 2g); `name` added (owner's decision (b)).
- `spinner_e2e` failed twice on loaded CI runners; the limit is now set from measurements,
  with one retry (C6, COLLECTOR_NOTES 28).
- MSVC-only: C4701 on a struct read only after early returns.

**Open, recorded:** Issues #29 (sleep labelling, the wake race, older rows' UTC, one
unexplained missing start; Phase 8 step 0), #30 (the ring's reach under churn), #31 (the
GPU vendor library kept loaded), #32 (finding short-lived processes without their name),
#33 (CI actions on the deprecated Node.js 20). The default of "on" for process events is to
be reconsidered before any distribution (DESIGN D20).

**Lessons for later phases:**
- **A checklist of the clients finds what unit tests do not.** The schema bug and the
  newest-30 problem both appeared only when a real client asked a real question on a busy
  PC.
- **Check every published schema with the real output, automatically.** A hand step was
  skipped once and shipped a bug.
- **Windows' event order differs between runs.** The same sleep code passed Phase 6 and
  mislabelled in Phase 7 because Windows changed the time zone 4 ms after the suspend.
- **QPC counts through sleep and hibernate.** Every delay on it can include a sleep;
  measure against the unbiased interrupt time before calling anything late.
- **Before reading a failure as a regression, compare with the last release's code.** P4-1
  was v0.6.0 logic meeting a different order of events.

## Phase 6 summary

Goal (ROADMAP): a startup service, a named pipe, an auto-proxy, a ring buffer and `history`,
checked on the owner's PC. Delivered against the design approved 2026-11-29 (`build\p6-design.md`,
decisions A1-A10 and the owner's additions 1-6 in part 1; B1-B5 in part 2), folded into
DESIGN.md D14-D19 and section 4, TOOLS.md section 12, COLLECTOR_NOTES 17-18, ARCHITECTURE 12.

**Part 1 (PR #19, 2026-11-29):** `--install-service` / `--uninstall-service`; the service
(cut-down LocalSystem, write-restricted SID, delayed start); the pipe (access list, caller
check, 64 KiB / 1 MiB caps, exact version + build id); the proxy with fallback,
`server_info.data.service`, `--no-service`; D16 (other users' processes not opened); D19
(DLLs from System32). `scripts\pipe-limits.ps1`, `scripts\service-state.ps1`,
`--probe-pipe` (debug builds). Part C: reboot both ways, refusal of other accounts,
oversized and stalled frames, fallback, sleep during a call, a second signed-in user; COLLECTOR_NOTES 17.

**Part 2 (this branch):**

- **The sampler cost, measured first** (`--dump sampler`, COLLECTOR_NOTES 18): one tick at
  1 Hz is 6.4 ms of CPU (0.64 % of one core), three quarters of it inside
  `NtQuerySystemInformation`. **B1:** system totals every 1 s, processes every 10 s.
  **B2:** the process interval lengthens to 15, 20 or 30 s when the predicted cost passes
  0.1 % (thread cycles, a 30-minute window, a prediction from the cost per snapshot,
  0.100 / 0.090 % thresholds), `over_budget` at 30 s.
- **The ring** (`core/hist_ring.c`, about 3.0 MB, allocated once), **its sampler**
  (`core/hist_sampler.c`: rates, top lists, starts and exits, gaps), **the controller**
  (`core/hist_budget.c`), **the query** (`core/hist_query.c`), and **the service glue**
  (`svc/svc_history_win.c`). All pure parts unit-tested.
- **`history`** (TOOLS.md section 12; B5): defaults 5 minutes, 10 buckets, top 3; the
  newest 30 events with exact counts; measured sizes held by a test (about 1 900 tokens by
  default, 5 865 at most).
- **Memory limits** (DESIGN.md section 4, in MiB): the history under 12 MiB, the service
  under 24 MiB, less than 256 KiB an hour of growth after warm-up (least squares,
  `core/lsq.c`), all three in the 10-minute log line.
- The service's call log lines carry the arguments (`args_describe`, moved to `tools/args.c`).

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings; 51 / 51 ctest (50 in asan) |
| CPU budget, overnight (8 h 50 min) | the sampler **0.0785 %** of one core by cycles; every 10-minute window 0.074-0.085 %; 60 snapshots per 600 s; the interval stayed at 10 s |
| CPU, idle and busy | 0.083 % idle and 0.100 % beside a build at 10 s (COLLECTOR_NOTES 18) |
| Memory, overnight (no tool calls) | the service 8 916 992-9 814 016 bytes (8.5-9.4 MiB); **+58 KiB an hour ± 18** after warm-up (44 readings, 7.2 h; 95 % upper bound 95) |
| "Top CPU user three minutes ago" | Claude desktop and Antigravity named the spinner at about 100 % of one core; Antigravity gave its start to the millisecond and the exit between two snapshots (CLIENTS.md) |
| Sleep | one `sleep` gap, 12:28:19-12:32:13 UTC; no rate across it |
| Shut down + power on (Fast Startup, boot type 0x1) | the same process (44652), the ring kept, one `sleep` gap |
| Restart (boot type 0x0) | a new process, first reading 2 min 30 s after boot, one `service_started` gap |
| A period reaching back before boot | 30 minutes asked 17 minutes after a reboot: 300 s buckets as asked, one `service_started` gap from the period's start |
| A7: what the sampler catches of WmiPrvSE/TPM | the host always; its callers never by CPU; about 1 in 6 short-lived processes; one WMI caller named by pid (FINDINGS 2b) |

**Memory record** (the engineering team's request, 2026-11-29/30):

- Before the growth check existed: **16 039 936 private bytes at 01:23 UTC after 2 h 48 min**
  (pid 35312), from **one `process_detail` read**, taken while that very call was served.
  An early series of four identical reads 01:33-02:22 UTC: 15 413 248, 15 659 008,
  16 592 896, 15 667 200 (slope +613 ± 913 KiB an hour: inconclusive).
- The log-line run (pid 35476, 2026-11-30 02:33-11:24 UTC, no tool calls): 8.5-9.4 MiB,
  +58 KiB an hour. The ~6 MB between the two processes is a served call's memory plus the
  counter queries tools keep open (D9); these runs cannot separate the two.
- **Not yet measured: the slope with tool calls** (a counter query opened per call and
  never closed would show there). Next run: 30-60 minutes calling every service tool in
  turn, judged by the same log line.

Found and fixed on the way:
- A suspend notice opened the gap, and the PC ran 3 s more: a 1 s `sleep` gap, and the real
  sleep labelled `clock_changed`. A notice now only labels the next gap.
- A period reaching back before the boot was cut at the boot (QPC starts at 0): 5.9 minutes
  of 35.3 s buckets for `minutes_back` 10. The query now shifts its axis.
- The growth check compared the first and latest readings and gave four false WARNs in a
  night whose slope was +58 KiB an hour; now a least-squares slope.
- The snapshot interval ran 10.5 s (scheduled from the late moment); now from the due time.
- `GlobalMemoryStatusEx`'s `ullAvailPageFile` is this process's commit, not the system's
  (Learn): the light read uses `GetPerformanceInfo`.
- `stdio_e2e`'s system check over 300 ms reached 112.75 and 115.23 % beside a build
  (clock-tick accounting); now 2 s, 99.5-100.3 % under load (COLLECTOR_NOTES 3).
- MSVC-only: C4310 on `(char)0xC3` again (Phase 2 lesson), C6011 on unchecked `malloc` in
  tests, C4701 on a flag-guarded local, C4996 on `getenv`.

Open, recorded rather than explained:
- History times from before a hibernation or clock change can be labelled off by the
  correction (4.86 s after a Fast Startup power-on); order, rates and gaps are unaffected
  (TOOLS.md section 12).
- The memory slope with tool calls (above): measured and closed in Phase 7 (Current).
- Issues to file: the per-process name table for `history`'s largest answers (FINDINGS 2a);
  `history` in Claude desktop read a bucket's width as a duration (CLIENTS.md); Issues #20
  and #21 from part 1 stay open.

Lessons for later phases:
- **Measure the cost before designing on it.** The planned 1 Hz process sampling was 6x the
  budget, and the measurement showed that no change of ours could close the gap.
- **A Windows notice is not the event.** PBT_APMSUSPEND came 3 s before the sleep; Fast
  Startup arrives as suspend, clock change, resume. Test on the real PC: unit tests had
  passed on the order assumed.
- **A model reads bucket widths as durations.** Say what a figure is not, in the description.
- **The service's history names things the event log cannot.** It named the screen saver
  behind 722 failed WMI calls once the log gave a pid (FINDINGS 2a).
- **Check the arithmetic both ways.** The team's precision concern was right in mechanism
  but did not bite at a week; measuring it avoided both a needless claim and a needless fix.

## Phase 5 summary

Goal (ROADMAP): read-only answers to "my PC is slow" and "it got slow after boot", checked
against oracles and found in a real scenario. Delivered, against the design approved
2026-11-28 (decisions 1-8, with the owner's changes; build\p5-design.md, folded into
DESIGN.md and TOOLS.md):

- **Step 0 (the Phase 4 review).** `cpu_core_activity` compact by default (`schema_version`
  3), with `throttled` from `% Performance Limit`; disk latency at light load checked
  against a third source (an application's own I/O timing) and documented, not changed;
  Issue #14 fixed (invalid readings say which processors and the PDH status); references to
  "the gpuload Issue" renamed #11.
- **`startup_items`, `services_overview`, `drive_health`, `wmi_activity`** (TOOLS.md
  sections 8-11). D13 extends D11 to device handles: access 0, `FILE_ANY_ACCESS` requests
  only, checked at compile time. Commands are executable-only by default.
- **`diagnose_slow_pc` and the server instructions**, then six rules from the scenario
  (FINDINGS.md section 4), each placed where the owner decided and checked by a test; the
  instructions capped at 2 048 bytes. `startup_items` gained `entry` so rule 5 can ask for
  one command.
- **Clients run an installed copy** (`install\` and `%LOCALAPPDATA%\winperf-mcp`);
  `build-all.ps1 -Install`.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings; 37 / 37 ctest green in each (`scripts/build-all.ps1`) |
| `startup_items` vs Task Manager | 19 / 19 Run and folder entries, 13 / 13 packaged; a toggle checked independently |
| `services_overview` vs Get-Service + Win32_Service | 314 / 314 services: state, pid, program, start type, delayed start, unelevated and elevated |
| `drive_health` vs smartctl 7.5 | NVMe and SATA disks: every field equal. USB: health only through pass-through (outside D13); the enclosure's identity, now marked `usb_bridge` |
| `wmi_activity` vs Get-WinEvent | 10 / 10 hosts, 3 / 3 clients, counts by event id equal |
| `cpu_core_activity` default size | about 790 tokens measured; worst case about 936 with the notable cap at 6 (unit test) |
| Disk latency at light load | ours agrees with the application's timing 20 / 20; Task Manager reads 2-4x higher (undocumented definition): documented |
| Costs (`scripts/cost-run.mjs`) | the four tools within budget (startup 31 ms, services 46, drive 0, wmi 31) |
| Prompt in clients | Claude desktop shows and fetches it (+ > Plugins > winperf); MCP Inspector lists and fetches it; VS Code never asks; Antigravity asks, shows no menu (CLIENTS.md) |
| Scenario: a heavy startup item, from "my PC is slow" | Claude desktop: found first, with one wrong and two overstated claims; Antigravity: found the process, not the entry; after the rules, Antigravity linked the entry and asked for that one command (FINDINGS.md) |

Found and fixed on the way:
- `wmi_activity` masking stopped at an escaped quote (`\"` in WQL) and showed the PC's name;
  it now honours backslash escapes (a test uses the live text).
- `identity_from` added: for a USB disk, Windows reports the enclosure, not the drive.
- `.mcp.json` pointed at `build\debug`, so a running client blocked every debug link
  (LNK1168); clients now run the installed copy. VS Code holds that copy while open.
- `/analyze` C6387 twice (a handle that may be NULL; a search from a pointer that may be
  NULL) and C4057 / C4013; each fixed at the first error.
- The log line for a tool call now carries its arguments, which the scenario check needed.

Open, recorded rather than explained:
- The busy WmiPrvSE (16-72% of one core) has no named caller: successful calls are not in
  the log, and stopping CorsairCpuIdService was inconclusive (FINDINGS.md section 2).
- MCP Inspector's first connection timed out with no request reaching the server.

## Phase 4 summary

Goal (ROADMAP): GPU, per-core, disk and network tools, checked against oracles, verified
in real clients. Delivered, against the design approved 2026-11-27 (with the owner's
changes):

- **`gpu_activity`.** Adapters, engines and processes from the `\GPU Engine` and
  `\GPU * Memory` counters. The busiest-engine rule is Task Manager's own. Adapter names
  come from DXGI, and the PCI location from D3DKMT. NVIDIA temperature, fan, power and
  clocks come from NVML, loaded from System32 only, behind `gpu_vendor.h`.
  `--gpu-vendor off` disables it. A memory value above the adapter's size is reported as
  a counter fault (3.45 TB seen live).
- **`cpu_core_activity`.** Per logical processor: busy, user, kernel, DPC and interrupt
  time, C-states, `perf_pct` and parking, labelled with the physical core and efficiency
  class (`GetLogicalProcessorInformationEx`). Also a summary and a `GetSystemTimes`
  cross-check.
- **`disk_net_activity`.** Disks (`\PhysicalDisk`), the top processes by I/O, physical
  interfaces only (`GetIfTable2`; filter-driver rows repeat the byte counts), and
  endpoints (`GetExtendedTcpTable` / `GetExtendedUdpTable`). By default no address leaves
  the server: each connection gives its scope and port, merged by pid, state, port role
  and port, and scope, with a count (owner's decision). `include_addresses` opts in, and
  addresses are never resolved to names.
- **Existing tools.**
  - `system_snapshot`: `disks`, `net`, `gpu`, `top.gpu`.
  - `top_processes`: `gpu_pct`, `gpu_dedicated_bytes`, `sort_by=gpu`. These are filled on
    every call: the measured cost fits the budget.
  - `process_detail`: `gpu_engines`, `gpu_dedicated_bytes`, `endpoint_count`, `endpoints`
    (at most 20), `include_addresses`.
- **Step 0** (the Phase 3 review):
  - `system_snapshot` split into files; complete wait-reason names;
    `schema_version` 2 (`degraded[]` with `fields`, `top.*` values named with their unit,
    `truncated` only for server caps).
  - SIDs masked default-deny, with a Microsoft-sourced allow-list.
  - A Ninja link pool; `scripts/build-all.ps1`.

| Check | Result |
|---|---|
| MSVC `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings; every ctest green (`scripts/build-all.ps1`) |
| GPU vs nvidia-smi (two WebGL loads) | busiest engine within 6.4 points (limit ±15); memory, temperature, power and clocks within limits (ORACLE.md) |
| GPU per process vs Task Manager (4K video) | 29.1% vs 30.8%, 17.7% vs 20.2%, same engine (limit ±10) |
| `vendor: null` | `--gpu-vendor off`: null, `degraded: []`, in both GPU tools |
| Disk vs Task Manager (5 GB copied five times) | write 594.9 vs 594 MiB/s, read +14.6%, active 100 vs 100%, latency 5.4 vs 6.8 ms: pass |
| Network vs Task Manager (download) | 741 Mbps vs 700–850: pass |
| Costs (`scripts/cost-run.mjs`, idle / WebGL / elevated) | all within budget; first calls 140–250 ms, later 0–46 ms |
| Clients | Claude desktop and Antigravity each answered three plain questions (GPU, pinned core, disk or network) correctly with the new tools (CLIENTS.md) |
| Elevated pass | e2e green; `process_detail` opens service processes; 506 of 507 processes open |
| Tolerances | GPU tolerances approved by the owner 2026-11-28, after being written down before any comparison |

Found and fixed on the way:
- PDH instance names longer than 63 bytes came back empty (GPU names reach 73).
  `copy_instance` is now bounded by length, with a `name_cut` flag.
- `window_us_actual` subtracted QPC ticks as microseconds. `platform_steady_us` now does
  it.
- Fixed arrays of `pdh_item` and the GPU summary went over `/analyze`'s 16 KB stack limit
  (C6262). They are now static or in the arena.
- `/analyze` C28020 on `GetExtendedTcpTable`'s size query. The first call now passes a
  real buffer.
- The connection list at idle was 50 near-identical rows and already truncated. It is
  now merged with a count (owner's decision).
- `captured_at_utc` was undocumented, and was read as the end of the window when it is
  the start. The schemas and TOOLS.md now say so; a first oracle draft built on the
  wrong reading was redone.
- `disk_net_activity`'s later-call budget (25 ms) did not allow for its two process
  snapshots. The owner raised it to 47 ms; the output is unchanged.

Open, recorded rather than explained:
- Disk latency at light load: 0.68 ms against Task Manager's 3.0 ms. They agree under a
  heavy copy (ORACLE.md). **Phase 5:** ours confirmed against an application's own I/O
  timing; Task Manager's definition is undocumented and reads 2-4x higher at light load;
  documented in TOOLS.md and the tool description (ORACLE.md, 2026-11-28).
- Now and then PDH marks one processor's `% Processor Time` invalid at 1 s windows.
  This is handled as designed (null plus `degraded[]`). An Issue is filed to keep the
  CStatus code in the reason (COLLECTOR_NOTES 11).
- The GPU utilization tolerance is confirmed only up to about 45%; a fixed heavy load is
  Issue #11 (`gpuload`).

Lessons for later phases:
- Check a timestamp's meaning against an independent clock before lining up oracle
  samples. The vendor reading matched nvidia-smi only 5 s after `captured_at_utc`.
- `cost_ms` moves in 15.6 ms ticks. A budget under one tick cannot be judged, and two
  process snapshots cost about two ticks.
- The test fake gives each counter set its own results (`fake.pdh_for`). Tools that
  sample several sets in one window need it.
- My calls from a Claude conversation reach the same server as Claude desktop's chats.
  When reading `claude.log`, leave them out.
- Antigravity keeps each tool result as a file and quotes from it; Claude desktop answers
  from the result directly. Both chose the new tools from plain questions.

## Phase 3 summary

Goal (ROADMAP): the first four tools, safe with hostile text and limited rights, verified
in real clients. Delivered: `system_snapshot`, `top_processes`, `process_detail`,
`recent_events` (contracts in TOOLS.md, schemas in `docs/schemas/`), the long-lived tool
context with open PDH queries, the argument and text-cleaning rules shared by every tool,
the install step and client measurements (CLIENTS.md). Design approved 2026-11-27 and
folded into DESIGN.md (D9–D12, §6, §7), ARCHITECTURE.md, PROTOCOL_NOTES §9–§10.

| Check | Result |
|---|---|
| MSVC 19.52 `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings; `ctest` 22/22 each (2026-11-27) |
| Schemas | every tool's real output validated against its `outputSchema` in e2e; MCP Inspector `--strict` clean |
| Untrusted text | Unicode 18.0.0 Cf (170 code points, 21 ranges) + 4 fillers, tested per tool; events oracle 16/17 identical, the 17th null vs empty (oracle now treats them equal) |
| Tool context | failing PDH slot reopened 5 000 times; a leaking arena would run out at 31 |
| `process_detail` access | unelevated: limited right refused by 172 of 482 processes (165 services in session 0); elevated: 485 of 486; `image_path` 64% vs 99%; thread modules need `THREAD_QUERY_INFORMATION` (COLLECTOR_NOTES §7, ORACLE.md) |
| `system_snapshot` | volumes match `Get-Volume`; power plan matches `powercfg`; under a file-reading load `pages_input_per_s` × 4 KiB = 193 MB/s vs the process's 192 MB/s (Resource Monitor's chart measures something else, ORACLE.md); first call about 230 ms, later about 45 ms |
| Spinner | `top_processes` core_peg rank 1 at 99–100; `process_detail` hot thread 100.0, started in `spinner.exe`; `system_snapshot` `top.core_peg` first |
| Clients | Claude desktop (legacy, timeout about 140 s, sequential) and Antigravity 2.36.0 (modern, 180 s, sequential) both found the spinner from "My PC's fans are loud" (CLIENTS.md) |
| Fuzzing | 20 000 inputs per ctest run, with a tool context in half the runs: no failures |

Found and fixed on the way:
- An out-of-range `pid` was clamped like any number, so `pid: -1` described the Idle
  process. Identifiers are now refused instead (owner's decision, D12).
- The System Idle Process topped every CPU ranking (its "CPU" is idle time). It is no
  longer ranked.
- `process_detail` rates were not rounded like `top_processes`. One rounding helper now.
- The `stdio_e2e` svchost check looked in a top-25 list where svchost never appears; it
  now reads the full process list.
- Models misread memory twice: commit above RAM as paging, then file-read hard faults as
  possible paging. The `commit_bytes`, `hard_faults_per_s` and `pages_input_per_s`
  descriptions now say what each means.
- `/analyze` C6011 in `services_win.c` (a first allocation before the loop).
- An uncleared 10 s `Promise.race` timer made `spinner_e2e` take 14.8 s.

Lessons for later phases:
- **LNK1235 "corrupt or invalid COFF symbol table"** appeared several times, always on a link
  that reads `wp_mcp.lib` or `wp_base.lib` right after it was rebuilt, sometimes for one
  program and not another in the same build; rerunning the build always fixed it.
  `build\` is excluded from Norton, so the cause is unknown. Rerun the build line once
  before investigating.
- Clients lock the exe they run: point them at the installed copy (`cmake --install`),
  never at `build\` (LNK1168).
- Claude desktop from the Microsoft Store keeps its config in
  `%LOCALAPPDATA%\Claude-Data\claude_pzs8sxrjxfjjc\`, and "restart" does not restart it:
  quit from the tray and check `Get-Process claude*`. Antigravity rewrites its own config.
- Sandbox work starts from a tarball of the owner's tree (never an older copy), and every
  file sent back is checked by checksum; build `release` first, since `/analyze` finds
  what GCC does not.
- Models describe their own tool calls loosely (Antigravity said "in parallel" for two
  sequential calls): measure on the server side.

## Phase 2 summary

Goal (ROADMAP): trustworthy numbers before any MCP wiring. Delivered: four collectors,
each run as `winperf-mcp --dump <collector> [key=value ...]`, each split into a Win32 half
that reads Windows into plain structs and a pure half that computes from them and is
unit-tested with hand-made input.

| Collector | Windows source | Pure part, tested | Checked against |
|---|---|---|---|
| `processes` | `NtQuerySystemInformation(SystemProcessInformation)`, two snapshots | `proc_delta.c`: identity pid/tid + create time, PID reuse, start/exit mid-window, zero window, wrap | PDH `Process` counters (`compare_processes.ps1`) |
| `system` | `GetSystemTimes`, `GetPerformanceInfo`, `GlobalMemoryStatusEx`, PDH memory lists | `sys_delta.c` | PDH `Processor Information`, `Memory`; CIM total (`compare_system.ps1`) |
| `cores` | PDH `\Processor Information(*)`, 14 counters | `cpu_cores.c` | `GetSystemTimes`, same window (`cross_check`) |
| `events` | wevtapi: `EvtQuery`, `EvtRender`, `EvtFormatMessage` | `eventlog_group.c`: grouping, provider filter, message cleaning | `Get-WinEvent` (`compare_events.ps1`) |

Also: the five Phase 1 review fixes (version checked before capabilities; `wmain` and
UTF-8 arguments; length-aware method names, enforced by lint; the fuzz harness in
`tests/fuzz` with a CI pass; PROTOCOL_NOTES §7), the spinner load and its acceptance
test, window timestamps in every dump, and version 0.2.0.

| Check | Result |
|---|---|
| MSVC 19.52 `/W4 /WX /sdl`, `debug` / `asan` / `release` (`/analyze`) | 0 warnings; `ctest` 13/13 each (2026-11-27) |
| CI `windows-latest` (2 logical processors) | green; last full run before the final push 45931820587 |
| Spinner, owner's machine (24 logical) | 98–100 of one core, 4.10–4.17 total (expected 4.167) |
| Spinner, CI (2 logical) | 99.33–99.89 of one core, 49.67–49.95 total (expected 50) |
| Processes oracle | 465 steady processes and the spinner within the CPU limit; 477 processes × memory, commit, handles within limits |
| System oracle | CPU 9.78 vs 9.12 (limit ±3); memory within a few MB; commit limit and total exact |
| Cores cross-check | PDH vs GetSystemTimes within 0.6 points over 2 s windows |
| Events oracle | 15/15 groups: counts, newest time and level, messages identical |
| Elevated vs unelevated | 469 processes, 0 fields present in only one run; `degraded[]` empty in both |
| Fuzzing | ~1.5 M libFuzzer inputs (Linux) + 20 000 per ctest run + 300 000 per CI run: no failures |
| Collector cost (CPU) | `processes` 16–31 ms; `system` 188 ms and `cores` 156 ms (PDH setup); `events` < 16 ms |

Found and fixed on the way (each with a test or a recorded measurement):
- The Idle process's threads share tid 0 and create time 0, so identity matching paired
  the wrong ones (369 850% "hottest thread"). Shared identities are now left out.
- A negative argument was raised to the minimum without being listed in `clamped`.
- The spinner was starved on CI's 2-processor runner (78.69%). It now runs at high
  priority; limits unchanged.
- The PDH memory query opened after the second memory reading let 179 MB drift between
  them under ASan. It now opens before the window.
- The cores cross-check over 500 ms failed at 5.3 points; measurements showed clock-tick
  granularity (gap shrinks 4× over a 4× longer window, reads < 2 ms apart). The test
  uses a 2 s window; limit unchanged.
- MSVC-only build errors that GCC does not report: C4310 on `(char)0xC3`.
- A PowerShell oracle script with literal non-ASCII characters broke under Windows
  PowerShell 5.1, which reads BOM-less scripts as ANSI. Scripts are now pure ASCII.

Decisions taken in Phase 2 (details in the log below): `--dump` accepts `key=value`
pairs; the elevation acceptance item reworded and `degraded[]` moved to Phase 3; the
oracle rules (steady/bursty CPU, every process held to the memory limits, windows lined
up by timestamp) set before the first run; oracle scripts local only for now.

Lessons for later phases:
- Build failures leave the previous exe in place, so a `ctest` after a failed build tests
  old code. Stop at the first build error.
- Remote file tools can serve a cached copy when a file is re-sent under the same name:
  send each revision under a new name and check its checksum on the owner's machine.
- Windows-only behaviour (signed `char`, PS 5.1 encodings, counter timing on small VMs)
  only shows up on Windows: GCC and MinGW checks are necessary but not sufficient.

## Phase 1 summary

Delivered: `winperf-mcp.exe` serving MCP over stdio with one stub tool, `server_info`.
Dual-era protocol (legacy `initialize` 2025-11-25/06-18/03-26; stateless 2026-07-28 with
`server/discover`). Arena allocator, logging, CMake presets, unit/lint/e2e tests, CI.

| Check | Result |
|---|---|
| MSVC 19.52 `/W4 /WX /sdl`, all presets, `--clean-first` | 0 warnings; `/analyze` clean (release) |
| `ctest` on owner's machine, `debug` / `asan` / `release` | 5/5 each |
| CI `windows-latest`, `debug` / `asan` / `release` | green (PR #1, run 45883431084) |
| MCP Inspector CLI 2.13.0 | legacy handshake; `tools/list`, `tools/call server_info` OK |
| VS Code 1.148 agent host (Copilot Free) | modern 2026-07-28; `server/discover`, `tools/list`, `tools/call` OK |

Before MSVC, the portable code was built with GCC `-Werror` under ASan/UBSan and fuzzed
with 300 000 mutated messages (one bug found and fixed with a regression test). First MSVC
contact needed one fix: `/analyze` C28251 (SAL annotation missing on two definitions).

Deviation from the roadmap wording: VS Code's agent host refused the server from
`.vscode/mcp.json` ("blocked by the managed policy"; no GitHub or Windows policy was set,
and the account's "MCP servers in Copilot" is enabled). The same server in workspace-root
`.mcp.json` (`mcpServers` format, relative paths) works. Both files are committed; see
`docs/BUILDING.md`.

Lessons for later phases:
- The owner's shell is Windows PowerShell 5.1: no `&&`, no `&`; give one command per line.
- Build in a developer shell (`Enter-VsDevShell`, see `docs/BUILDING.md`).
- Norton scans new `.exe` files; `build\` is excluded from scanning on this machine.
- Remote tools cannot write `.github/` or `.vscode/`; the owner copies those files.
- VS Code needs Copilot enabled on the account and a chat message sent before MCP servers
  start.

## Acceptance (Phase 1, from ROADMAP.md)

- [x] MCP Inspector lists and calls `server_info` over stdio.
- [x] VS Code agent mode calls `server_info` (via `.mcp.json`; see deviation above).
- [x] Old-style and new-style request sequences pass scripted tests.
- [x] Malformed, oversized and partial frames produce JSON-RPC errors, never a crash, under ASan.
- [x] A test asserts every stdout line is valid JSON-RPC.
- [x] CI green.

## Machine facts (from `scripts/check-toolchain.ps1`, 2026-11-26)

- Windows 11 Home 10.0.26300, i7-13700F: 16 physical cores, **24 logical**
  (spinner target in Phase 2: ~4.2 `cpu_pct_total`), RTX 4060 Ti, driver 32.0.16.2140,
  `nvml.dll` present.
- Toolchain: Visual Studio Build Tools 2026 18.12 (MSVC 14.52.37025, Windows SDK
  10.0.26100.0, ASan runtime, bundled CMake/Ninja), Git 2.55, gh 2.106, Node 24.20,
  VS Code 1.148 with C/C++ and CMake Tools extensions.
- `.github/workflows/ci.yml` and `.vscode/` files copied into place by the owner.

## Open questions

- Repository visibility long term (private now).
- `server/discover` `supportedVersions`: we list only `2026-07-28`; the spec example lists
  a legacy version too. See PROTOCOL_NOTES.md §5.1. Revisit if a client misbehaves.
- Issue to file: drop `.vscode/mcp.json` (deprecated by VS Code, refused by its agent host)
  once nothing needs it; Phase 1 ships both files.
- Prompts in clients: Claude desktop shows `diagnose_slow_pc`; VS Code, Antigravity and
  Claude Code do not yet. Issue to file: recheck them with each update
  (`build\issue-prompts-recheck.md`).
- Issue to file: whether to mask the user-profile folder in reported paths, across all
  tools (`build\issue-profile-paths.md`).
- Open issues from Phase 3: #4 opt-in command lines, #5 skip queued cancelled requests
  (now with evidence: CLIENTS.md), #6 `group_by` app.

## Decisions log

See `DESIGN.md` §2. Later changes are appended here with date and reason.

- 2026-12-05 (Phase 12), decisions (the engineering team, through the owner):
  - **Scope:** five items in order; item 5 measured and reported only; the skill
    (`skills\winperf-diagnostics\SKILL.md`) is the engineering team's and was not edited; skill
    lines each change makes wrong were reported per item.
  - **Item 1 (`build\p12-batch1.md`, `-batch2.md`):** P1-P5 and P7 approved with conditions (the
    cursor parsed strictly and tested; never past the period; TOOLS says it is opaque and what a
    cleared or wrapped log does; every page makes progress; 1 720 identical events tested); P6:
    `schema_version` 7 by TOOLS' rule (a row's meaning changed); `truncated` only for the read
    limit; the cap N = 5 000 events formatted and a 60 s slack for a cleared log (mine, from M2).
  - **Item 2 (`-batch3.md`, `-batch4.md`):** U1-U5 approved (exact patterns or `unknown`; null
    and `degraded[]` when the log does not reach back; no undocumented source); C1-C3, the result
    kept between calls, with the 1 000 ms threshold measured and tested.
  - **Item 3 (`-batch5.md`, `-batch6.md`):** A1-A4 and B1-B3 approved, with the well-known
    domains listed and tested, the profile-path forms, a strict e-mail shape, and the context
    words host, remote, source, destination, src, dst, `ip=`, `addr=`; A5 and B4 accepted limits,
    A5 to revisit in Phase 13; "from" and "to" left out, recorded with the survey numbers;
    `schema_version` stays 7. The handle-cache fix and `*`-aware idempotence were mine, reported.
  - **Item 4 (`-batch7.md`, `-batch8.md`):** the three direction marks, event text only, before
    the masks; the DESIGN section 7 exception approved with the engineering team's refinement
    (a word edge only, checked first: 0 of 4 717 marks inside a word); `schema_version` stays 7.
  - **Item 5 (`-batch9.md`):** measured, not built; the decision goes to Phase 13.
  - **My choices, told to the owner:** a per-event scratch arena for page formatting; the cursor
    format `v1.<log>.<id>.<hash8>.<record>.<seen>.<time_s>`; the must-not-match fixture holds no
    valid four-part value (one could be an address); `*` counts as part of a word for the marks.

- 2026-12-04 (Phase 11), decisions:
  - **Scope (owner):** tier 2 only; tier 3 not designed or built. The Phase 10 summary reached
    `main` through its own PR (#53) first (engineering team).
  - **Item 0 (`build\p11-batch0.md`):** H1 in the engineering team's wording (driver installs
    appear in the event log only as far back as it reaches; `installed_utc` does not depend on
    it), H2 as proposed; the server instructions unchanged.
  - **M3 (engineering team):** measure the front-end only; the service never sends a packet, in any
    build; no probe unless the front-end failed (it did not).
  - **Batch 2 (`build\p11-batch2.md`), approved with changes:** D21 and D7's last sentence, with
    the single-host rule for `--ping-public` (0/8, 127/8, 224/4 and above refused; private
    allowed) and the one accepted place the address shows (the server's own command line through
    `process_detail include_command_line`); the flag F1-F7 as written; the public address B
    (configured, no default; TOOLS.md presents three operators as examples, with their terms
    quoted, not as a recommended list); `network_latency` with the small-count sentence and "no
    interface" as an answer; statuses `ok` (every request answered), `partial_loss`, `no_reply`.
  - **My choices, told to the owner:** the gate as a `gate` bit on the tool definition with one
    test (`tool_listed`); round-robin order; a 50 ms slack on each request's timeout in the
    deadline check (1 004 ms measured); the capture redone with ICMP alone after the two-filter
    run could not attribute its counts.

- 2026-12-04 (Phase 10, item 1), owner's decisions on batch 1 (`build\p10-batch1.md`):
  - **A1:** `default_route` on every interface row, `{"ipv4": {"preferred", "metric"}, "ipv6": ...}`
    with the combined metric (route plus interface), null when the interface has no default route,
    every tie marked preferred, never a gateway address. **A2:** `default_route_elsewhere` names
    the interface by alias when the preferred route is on an unlisted interface; the alias cleaned
    as untrusted text. **A3:** the description sentence (new connections; open connections and
    local traffic may use either link).
  - **B1:** `speed_duplex` on wired rows from the standardized `*SpeedDuplex` keyword, decoded only
    from Microsoft's published table (0-10, and direct values of 1 000 Mbps and above), anything
    else counted in `offered_unrecognised`. Conditions: read from the registry only, never the
    adapter's device; if the key is not readable unelevated, null with a `degraded[]` reason in the
    front-end, and the owner is told whether the service reads it; the description says a setting
    other than auto-negotiation limits the link to that speed, and that a link below
    `max_offered_mbps` with auto-negotiation points to the cable, the port or the other end;
    tests for auto, forced 100, a value not in the table, no such setting and an unreadable key.
  - **Docs:** a Phase 9 summary (missing from STATUS.md at the phase's end) and a "Practical
    notes" section, as a docs-only commit in item 1's pull request.
  - **A1 revised (a)** (owner, after the measurement found a tie at 35 and `Find-NetRoute` choosing
    Ethernet 3): on a tie, ask Windows with `GetBestInterfaceEx` for 192.0.2.1 and 2001:db8::1;
    `preferred` only on Windows' pick; `tied` on every route at the lowest metric; a failed lookup
    or a pick outside the tied set leaves them all not preferred, with a `degraded[]` reason; no
    IPv6 default route is `ipv6: null` with no entry; the probe address, a gateway or a source
    address never in the output. Learn does not say the lookup sends no packet, so (owner) it was
    **measured first** with `pktmon` (counters only, filtered to the two addresses, a one-ping
    positive control, everything removed afterwards): 0 packets in 600 lookups, the ping counted
    (COLLECTOR_NOTES 32). Had a packet been seen, (b) would have been built.
  - **FINDINGS 2l** (owner): the forced setting ruled out; the metric finding accepted, the open
    point about Wi-Fi's 35 kept, with what the two `--dump route` runs showed since.
  - **The moving route** (owner, after Claude desktop's re-check called a moment's preferred link
    lasting): one sentence in `disk_net_activity`'s description and in the schema's `metric` text,
    in the item 1 commit, checked by `test_prompts` (`WP_DESC_ROUTE_CHANGES`); the measurement in
    FINDINGS 2l; the `diagnose_slow_pc` rules untouched; rebuilt, reinstalled and re-asked.
- 2026-12-04 (Phase 10, item 3, Issue #38), owner's decisions on batch 3 (`build\p10-batch3.md`):
  - **Measured first:** the default `metric=processes` call was 11 977-12 378 characters (about
    3 500-3 620 tokens) at idle and during a build: buckets 17 %, 8 runs 24 %, 21-22 rows 50 %.
  - **H1 (a), fixed defaults:** `max_rows` 1-30, default 10, and `max_runs` 1-8, default 5; the
    defaults do not change with `name` or `coalesce: false`; plain defaults in the schema; rows and
    runs together still at most 30 entries, so the tested worst case (6 029 tokens) is unchanged.
    If Claude desktop's re-check of Phase 8's Q1-Q3 takes more calls than before, the counts come
    back to the owner.
  - **H2:** a cut at the caller's limit, default or given, does not set `truncated`; only the
    30-entry cap does (and the gap list, as before).
  - **H3:** the description sentence for fixed defaults (`WP_HISTORY_DEFAULT_LISTS`).
  - Tests: the defaults; each input at 1 and at its maximum, clamping; `name` with more than 10
    matches returns 10 with `events_total` showing the rest; `coalesce: false` with the default
    `max_rows`; the 30-entry cap with both at their maxima (`truncated`); `truncated` false on a
    default cut; the worst case unchanged. The five measurements repeated, before and after in
    TOOLS.md.
  - **After the re-check** (owner): keep the defaults as built (10 rows, 5 runs); Q2's third call
    came from a second burst, not the defaults. Merge commands are given only after `gh pr create`
    has printed the PR number, with the number filled in.
- 2026-12-04 (Phase 10, after item 6's re-check), owner's decision: **mask device instance IDs**
  in event message text (`sample_message`, `messages`, and `--dump events`): the enumerator and
  device parts kept, the instance part replaced with `*`, always (no telling generated IDs from
  serials); the same class as drive serials and the access point address. A separate small PR
  after item 6 merges and before `v0.10.0`; first a survey of the owner's logs (shapes and counts,
  addresses outside the last part, the pattern and what it must not match). Conditions: a pure
  function in the cleaning stage with a fuzz target; tests for PCI, USB with a serial, USBSTOR, a
  Bluetooth shape, an ID at the end of a message, one cut by the 1 000-character limit, and
  ordinary paths untouched; no schema change; CHANGELOG, TOOLS, DESIGN's privacy list. B2 stays a
  ROADMAP candidate.
- 2026-12-04 (Phase 10, wrap-up), engineering's decisions under the owner's rule:
  - **`pipe-limits.ps1` case 5** accepts "reply cut off" beside "closed, no reply": on PR #51 the
    client read the `too_large` reply's 4-byte header before the service's disconnect discarded
    the rest. Either way no complete reply arrives, which is what the case protects; a full reply,
    more data or an open connection still fails. The script was unchanged since Phase 6; first seen
    on #51, which passed on re-run.
  - **The version bump in its own wrap-up PR**, since the last item had merged; Phase 9 bumped
    inside its last item's PR.
- 2026-12-04 (Phase 10, instance-ID mask), owner's decisions on the survey: **(1)** enumerators
  in any letter case, except ROOT, upper case only (`root\cimv2` stays): the shapes that carry
  serials did not occur in the survey, and a missed serial costs more than a masked path
  fragment; **(2)** `\Enum\` registry paths: masked; **(3)** a standalone 12-hex run in the device
  part masked, for classic Bluetooth (`BTHENUM\Dev_...`) as for BTHLE; "standalone" = not next to
  another hex digit and not inside braces. **Widened:** an ID may also follow any whitespace,
  `[`, `<` and a colon with no space (`ID:USB\...`); each tested. FINDINGS 2n's addendum (the two
  `rt640x64` event 2 Hardware IO errors, 2026-11-29 15:33 UTC) confirmed by the owner through the
  installed server. Engineering: the six characters before an ID are kept as read (the text is
  rewritten in place); the fuzz target checks the output is never longer and the mask idempotent.
- 2026-12-04 (Phase 10, item 6), owner's decisions on batch 5 (`build\p10-batch5.md`):
  - **Measured first:** `--dump driver` (15 devices, 5.7 ms, nothing refused unelevated, every field
    equal to `Get-NetAdapter` and `Get-PnpDeviceProperty`); the logs' reach and the reader's cost
    (FINDINGS 2n, COLLECTOR_NOTES 34). FINDINGS 2n accepted.
  - **A1 and A3, not A2:** `driver` on physical rows (provider, version, version_parts, date,
    installed_utc); null with no entry without a device, null with an entry when refused;
    provider and version cleaned as untrusted text; the three description sentences.
  - **B1, changed by the owner:** `max_messages` 1-30 (default 5) under a size budget, not a fixed
    10, because the case that prompted it was 31 update installs; the list stops when it would
    pass 11 000 written characters (the answer within about 12 000), at least one message,
    `messages_total` and `messages_shown`; 1 000 characters a message; the worst case held by a
    test (10 867 characters). Engineering: a cut by the budget sets `truncated`, a cut at
    `max_messages` does not (as `history`'s H2); without `messages_of` the three keys are null.
    **Not B2.**
  - **C1-C3:** `event_ids` (1-8 numbers) in Windows' query; 30 days only with `event_ids` or
    `messages_of`, else clamped to 24 hours and reported in `clamped[]` (the owner's choice over
    the proposed tool error); `log_reach` on every answer; the description says an empty result
    means none in the period the log covers, and to read `log_reach`.
  - **Conditions:** messages are text from other software (description); the reader's cost for
    the 30-day, 8-id query measured beside PowerShell's (60-63 ms against 190 ms); the tests as
    listed (messages_of with logs or providers, event_ids at 1 and 8, a 30-day request without ids,
    log_reach empty and unreadable, the budget before max_messages).
  - **Engineering:** one code commit, since 6a and 6b/6c share the build list and the test fake;
    the debug build's C4701 (an uninitialized `ev_messages` on the path without `messages_of`)
    fixed before the commit was pushed. `--dump events` gained `minutes_back` to 30 days,
    `max_events`, `messages=0` and `event_ids` for the measurement.
- 2026-12-04 (Phase 10, item 5, Issue #39), owner's decisions on batch 4 (`build\p10-batch4.md`):
  - **E1:** an exit-only row looks the process up in the last snapshot by pid and create time and
    takes the full name, `parent_pid` and `parent_name` from it; otherwise the short name stays.
  - **E2:** `name_cut: true` on a row that may still be cut (an ETW exit-only row, parent unknown,
    name at the kernel's 14-character limit), **present only when true**: a deliberate exception
    to "the same keys in every row", because the worst case is 6 029 tokens against 6 100. The
    description says an absent `name_cut` means the name is complete. Re-measured with every
    listed row carrying it: 5 449 tokens (18 637 characters). Forced onto the 6 029-token rows it
    would be about 6 132, but a cut row's name is 14 characters and its parent null, so that
    combination cannot occur (TOOLS section 12).
  - **E3:** `name` matches a `name_cut` row on its 14 characters (A-Z folded); the description
    says the match is possible, not certain. A process a cut row selected keeps its older rows, so
    a start row names it in full, and it is then dropped if that full name does not match.
  - **E4:** events' `parent_pid` null when the parent is not known (was 0): a defect fix, no
    `schema_version` bump (the Phase 6 precedent), in CHANGELOG. Other tools checked: none reports
    0 for an unknown parent. `find_processes` reports Windows' recorded parent pid, 0 only for
    the System Idle Process and System, documented as "0 for none"; `process_detail` ends its
    parent chain there; `history`'s runs already give null for several parents.
  - **Tests:** found in the snapshot; not found with 14 characters; not found shorter; a reused pid;
    no snapshot yet; 14 characters complete in the snapshot (no `name_cut`); `name` matching a cut
    row, and a 14-character `name` matching both a cut row and a complete one; a cut row merged
    with its snapshot start row; the worst case with every row cut.
- 2026-12-04 (Phase 10, item 4, Issue #43), owner's decision after the measurement:
  - **Measured first** (`--dump nextproc name=cuepkg.exe`, unelevated, 3 rounds of 10 s at 25, 50,
    100 and 200 ms): 56 of 56 starts caught at every interval; about 22.5, 11.0, 7.6 and 3.9 % of
    one core; all 56 command-line reads refused when opening the process (error 5), because
    `cuepkg.exe`'s parent is the `iCUEUpdateService` service (session 0).
  - **(a), owner:** Issue #43 closed as not possible under the permission rules (front-end only,
    the limited right only, never the service); no tool and no schema. `--dump nextproc` is kept so
    the measurement can be re-run. FINDINGS 2m and COLLECTOR_NOTES 33 record it.
  - **Not taken:** (b) a watcher limited to programs started in the owner's own session (no real
    case, and about 7.6 % of a core at 100 ms polling); (c) letting the service read command lines
    (reverses a deliberate DESIGN decision). Turning on process-creation auditing with command lines
    was not offered: it changes the installed system.
  - **Description:** one sentence in `process_detail`'s description and in its `include_command_line`
    schema text: unelevated, a process started by a service runs under the service's account and
    refuses the read (checked by `test_prompts`).
- 2026-12-04 (Phase 10, between items 3 and 4), engineering's decision: `spinner_e2e`'s spinner
  lives 120 s instead of 40 (the test kills it when done). PR #47's release job failed once: that
  run took 40.33 s, the spinner had just exited, and `process_detail`'s `OpenThread` got error 87
  (no such thread), so `start_module` was null. A test-only change, in its own commit on item 4's
  branch; a different cause from Phase 7's window-limit flake (C6).
- 2026-12-04 (Phase 10, item 3), engineering's decisions under the owner's rule:
  - In the query, 0 for either limit means the most (30, 8), so callers that do not set them
    (unit tests, older code) behave as before; the tool always sets both.
  - `max_rows` 30 with no runs is the caller's limit, so `truncated` stays false; the server cap is
    when runs leave fewer than `max_rows` rows of room.
- 2026-12-04 (Phase 10, item 2, Issue #37), owner's decisions on batch 2 (`build\p10-batch2.md`):
  - **C1 (b):** a new tool, `find_processes`, its description under about 120 tokens, one pointing
    sentence in `top_processes`, `process_detail` and `history` (`WP_POINT_FIND_PROCESSES`).
  - **C2:** `name` required, checked like `history`'s; rows newest first with pid, name, parent pid
    and name, start, session, services (8, `services_more`), private working set, foreground,
    self; at most 40 rows, `matches`, `truncated`; no CPU figures; through the service.
  - **Additions:** no match and no extension: the note says names include the extension, the
    match stays exact; the description says it lists running processes and sends exited ones to
    `history`; the Claude desktop re-check records the calls per question and how the 13 `Code.exe`
    rows were told apart (a finding, not a field, if they were not); the cap and the description
    size held by tests.
  - **(a), the size budget** (after the worst case measured 62 176 characters, about 18 200
    tokens): rows stop once the answer would pass 20 000 characters, `truncated`, `matches`
    counting all; at least one row when there is a match; `rows_shown`; the description says long
    lists are cut; tests for the budget before 40 rows, the cap before the budget, a single row over
    the budget, and the worst case (19 555 characters).
- 2026-12-04 (Phase 10, item 2), engineering's decisions under the owner's rule (both accepted):
  - Service names cut at 64 characters in `find_processes` (the longest on the owner's PC is 20).
  - One routing line in the `diagnose_slow_pc` playbook's step 2 ("A program named by the user, or
    a pid for process_detail: find_processes."), because a test requires every tool to be named
    there; the rules (step 3) untouched.
  - The budget counts the answer without rows, plus 64 characters for what is filled in last
    (cost, `truncated`, `rows_shown`), plus each row's written size and comma.
- 2026-12-04 (Phase 10, item 1), engineering's decisions under the owner's rule:
  - A `*SpeedDuplex` value outside Learn's table is `setting: "unrecognised"`, never guessed; a
    list longer than 32 values counts the rest in `offered_unrecognised`.
  - When every adapter's driver key is refused, `speed_duplex` is null with that call's reason;
    a refusal on another adapter does not count once the right one is read.
  - Windows is asked only on a tie, so a clear winner costs no lookup; `default_route_elsewhere`
    can name at most one interface per family (only Windows' pick is preferred).
  - The route read happens once per call, after the Wi-Fi read; `speed_duplex` once per wired row.
  - **Commits:** commit 3 (the Phase 9 summary) landed on `main` before commits 1 and 2 and before
    the branch was made, unpushed. The branch is made at it, `main` moved back to `origin/main`,
    and the ROADMAP tick and scope change follow as their own commits; commit 2's STATUS.md is not
    used, since the committed STATUS.md already contains it. The squash merge keeps one commit
    either way.

- 2026-12-03 (Phase 9), engineering's decisions under the owner's rule:
  - **Branches:** one per item and pull request, in order: `phase-9-command-lines`,
    `phase-9-file-versions` (item 4, added by the engineering team the same day, built second),
    `phase-9-link-facts`, `phase-9-gpu-unload`, each from `main` after the previous merge. The
    ROADMAP tick for Phase 8's last box is the first commit of the first; item 4 enters ROADMAP in
    the second. `v0.9.0` is tagged after the fourth pull request (the owner's "after the third"
    was written when there were three).
  - **Item 1, the route check before any contract:** `--dump access` gains a command-line probe
    through the same `PROCESS_QUERY_LIMITED_INFORMATION` handle rule, reporting per process only
    the stage, the error (NTSTATUS or Win32), the length and an FNV-1a 32 hash of the UTF-16LE
    text, never the text, so no secret lands in a dump file. `tests/oracle/compare_cmdline.ps1`
    hashes `Win32_Process.CommandLine` the same way and compares, unelevated and elevated. The
    class value (60, `ProcessCommandLineInformation`) comes from the kernel's public symbols,
    not Learn; identical hashes against the oracle are what confirm it. The answer's
    `UNICODE_STRING` is bounds-checked by a pure function (`pc_parse`, `test_proc_cmdline`)
    before anything is read from it.
- 2026-12-03 (Phase 9, item 1), owner's decisions on batch 1 (`build\p9-batch1.md`):
  - **A, approved:** command lines are read with the user's own rights in the front-end, so
    programs the user runs elevated in their own session are included (and, when the front-end
    itself is elevated, protected processes); the description says so, and that the elevated
    service never reads a command line.
  - **B, approved as drafted:** `include_command_line` on `process_detail` only, default false;
    `command_line` cleaned and cut at 1 024 characters; `command_line_chars`; envelope
    `truncated` when cut; such a call runs in the front-end (`via_service` false).
  - **Rule (owner):** never show more of a command line than Task Manager does. The text ends
    at the first NUL inside the string Windows returns; nothing after it is shown, counted or
    hashed (batch 1b).
  - **Approved with the rule (owner, batch 1c):** shorter text than Task Manager where matching
    it would need `PROCESS_VM_READ` (a 32-bit WmiPrvSE), with the description's sentence; no
    per-row flag; and an empty visible text (a NUL at the start, or an empty line) is null with
    a `degraded[]` reason, not "" (as `startup_items`' empty executable in Phase 6).
- 2026-12-03 (Phase 9, item 4), owner's decisions on batch 4 (`build\p9-batch4.md`):
  - **0:** the five fields as written (`file_version`, `file_version_parts`, `product_version`,
    `product_version_parts`, `product_name`), self-reported; the descriptions carry the wrap note
    and "quote the text for advisories, compare with the numbers".
  - **B4-1 (b):** always in `process_detail`; in `services_overview` and `startup_items` behind
    `include_versions` (default false).
  - **B4-2:** versions for every service when they are shown, Windows' own included; `company`
    unchanged.
  - **B4-3, the alternative:** a file with no version resource gives five nulls and **no**
    `degraded[]` entry (a complete answer, like `package`); `degraded[]` only where something
    could not be seen: no known program path, an unreadable file with its Windows error. The
    descriptions say that null without a `degraded[]` entry means no version information.
  - **Addition:** versions are read only from files on local fixed drives; a UNC path, a mapped
    network drive or removable media is never opened (five nulls, a `degraded[]` reason saying it
    was skipped), in the front-end and in the service; tests for a UNC and a mapped-drive path,
    by classification only.
- 2026-12-03 (Phase 9, item 4), engineering's decisions building batch 4:
  - **The local-fixed-drive rule sits in the one reader** (`file_version_read`), so it also covers
    `company` and `description` in `startup_items` and `services_overview` (a program on a network
    path or removable media no longer has its file opened for them either). The path's class is
    pure (`fv_classify`, `test_file_version`); the drive type comes from `GetDriveTypeW` on the
    root, which opens no file; UNC and device paths never reach it.
  - `process_detail` without an `image_path`: the five fields join `image_path`'s `degraded[]`
    entry (its reason says why there is no path), rather than a separate "no known program path".
  - The list tools read versions for the rows shown only (`top_n`); each reason is one
    `degraded[]` entry naming `services.<field>` or `items.<field>`, with "(N of the services
    shown)"; at most 8 reasons, the rest counted.
  - The tests' fake gives "no version information" by default, so tools from before item 4 see
    no new `degraded[]` entry; `process_detail`'s refused-open entry now names 10 fields.
  - Worst case per row: 410 characters, about 120 tokens (texts at their caps, parts at 65535;
    `test_versions_tools`).
- 2026-12-03 (Phase 9, item 4), owner's decision A (the version numbers of Windows' files):
  embed an application manifest in `winperf-mcp.exe` and the test program with **only** the
  Windows 10/11 `supportedOS` id and `requestedExecutionLevel asInvoker` (anything else is its
  own decision); a command to confirm it (BUILDING.md); a test that fails without it
  (`manifest_check`, `test_file_version_win`); every oracle comparison, the full test run and
  both clients rerun, with any moved figure reported; the service reinstalled and checked under
  its cut-down account; COLLECTOR_NOTES 15. Not B (no hand-written resource parser).
  Engineering: the manifest counts in the build identity (D17's file list gains `.manifest`).
- 2026-12-03 (Phase 9, item 4), engineering's decisions under the owner's rule, before the
  contract:
  - **The version reader moved** from `startup_win.c` (at the 420-line limit) to
    `core/file_version_win.c`, extended with the fixed part (`VS_FIXEDFILEINFO`, signature
    checked) and FileVersion, ProductVersion and ProductName; `startup_version_info` is now a
    wrapper, so `startup_items` and `services_overview` read as before. One change: the US
    English fallback table now fills each string still missing, where Phase 5 used it only when
    FileDescription was missing (and then replaced CompanyName too).
  - **"Opens it as data, never runs it" is tested, not assumed:** Learn does not say how
    `GetFileVersionInfoExW` loads a file. `test_file_version_win` reads the version of a DLL
    whose `DllMain` leaves a marker file (no marker allowed), then loads it with `LoadLibraryW`
    as the positive control (the marker must appear). The DLL has no version resource, so it is
    also the case "a file with no version resource".
  - **`--dump versions`** reads every process's image path (through the limited open, as
    `process_detail`), every service's program and every startup entry's program, with
    timings; `tests/oracle/compare_versions.ps1` compares each distinct path with .NET's
    `FileVersionInfo`. Field names and sizes come from that run.
- 2026-12-04 (Phase 9, item 3, Issue #31), owner's decisions on batch 3:
  - **Measured first** (`--dump gpuunload`, COLLECTOR_NOTES 31): the memory does not return.
  - **G1:** close #31 with the table, the conclusion, and reading NVML out of process named and
    not pursued. **G2:** D9 reworded as proposed; the 24 and 48 MiB thresholds stay. **G3:** keep
    `--dump gpuunload`, with how to re-run it after a driver update in the Issue and BUILDING.md.
    **G4:** item 3's PR closes Phase 9 with `WP_SERVER_VERSION` 0.9.0 (and the CMake project
    version), then `v0.9.0`.
  - **Rule 7** (owner, 2026-12-04): Claude desktop's first iCUE answer relied on a
    `top_processes` window to say no process started, so it was treated as a description
    problem and fixed before the tag: one sentence in `top_processes`, `process_detail` and the
    playbook (prompt only, not the instructions), tested in `test_prompts`, and the question
    re-asked (correct). Antigravity: tag without it (option a), re-run after 2026-12-10.
  - Wrap-up (owner): ARCHITECTURE, CLIENTS and TOOLS cover the phase's inputs and fields, the
    manifest and `schema_version` 6; a real-scenario check on the iCUE case in both clients
    before tagging (FINDINGS, CLIENTS.md); an Issue, not for this phase, for the command line of
    the next process started with a given name (`build\issue-next-process-cmdline.md`; filed as #43).
- 2026-12-04 (Phase 9, item 2), owner's decisions (batch 2a `build\p9-batch2.md`, then in
  conversation):
  - **L1:** never `wlan_intf_opcode_current_connection` (location-gated; carries the network name
    and the access point address), front-end or service. Conditions: the realtime query is looked
    up at run time with `rssi` and `channel_number` as the fallback and a `degraded[]` reason; the
    SDK header stays in `build\` (types declared by hand, with size checks); any location prompt
    puts that query on the never-call list and comes back to the owner; `--dump link` prints each
    call before making it; not connected is nulls and a state, not `degraded[]`; the network name
    and the access point address are never reported, in any mode, logs and dumps included.
  - **L2:** no SSID or BSSID opt-in this phase. **L3:** placement after measurement.
  - **R1:** a fourth query, `radio_state`, so `radio_off` is told from `disconnected`; the two
    switches reported apart; any-on / all-off / unknown across radio types. A refused or failed
    `radio_state` **is** a `degraded[]` entry naming the error ("not connected is normal" holds
    only for an adapter that answered); a switch that reads unknown is not.
  - **Measured settings:** location on, desktop apps Allow, then Deny: no prompt, the four queries
    unchanged; netsh's Wi-Fi output is location-gated. Run C (location services off) not needed.
    `compare_link.ps1` keeps only named netsh fields and stops before printing anything shaped
    like a hardware address (an early hand filter let four addresses into the chat; none was
    written to any file).
  - **P1:** in `disk_net_activity`: `medium`, `link_rx_bits_per_s` (renamed from
    `link_bits_per_s`) and `link_tx_bits_per_s` on every interface row, a `wifi` object on wireless
    rows. `utilization_pct` defined per direction (each rate over its own speed), in
    `system_snapshot` too. **P2:** both speeds and `utilization_pct` null when not connected (a bug
    since Phase 4). One bump, **`schema_version` 6**, for P1's rename and P2. **P3:** the field
    names; `standard` null = not recognised (the number in `--dump link`); the realtime query
    refused while connected = `degraded[]` plus the fallback. **P4:** measured through the
    service; if the `wifi` object must come from the front-end, `via_service` stays true and a
    note names those fields, documented beside the foreground window.
- 2026-12-04 (Phase 9, item 2), engineering's decisions under the owner's rule:
  - Frequency is MHz (6135 = 6 GHz channel 37), against the pre-release page's kHz; `wifi_band`
    accepts both. A bandwidth of 0 (the AX211) is null, with no reason.
  - The realtime receive and transmit rates equal GetIfTable2's two link speeds in every round, so
    the `wifi` object carries no rates of its own.
  - `standard` also maps 802.11a, b and g (PHY types 4-6, named in the public headers) besides the
    four shown in P3; 60 GHz (9) and anything unlisted are null.
  - `wifi` is present on every row (null when not wireless), so the row's shape does not depend on
    the medium. Wi-Fi is read only when a physical wireless interface is listed, once per call,
    after the window.
  - `call_tool.mjs` passes leading `--` options (such as `--no-service`) to the server, for
    `check_link_tool.ps1`.
- 2026-12-03 (Phase 9, item 1), engineering's decisions under the owner's rule:
  - `command_line_chars` is null whenever `command_line` is, in the same `degraded[]` entry; the
    empty reason ("empty command line: Task Manager shows none") is the same for a NUL at the
    start and an empty line, so it never says that something was removed.
  - A refused limited open reuses `image_path`'s reason, so both join one entry, and the command
    line is not tried again.
  - `pd_cmdline.c` refuses to read when `via_service` is set (both fields null), besides the route.
  - UTF-16 to UTF-8 by hand in pure code (`pc_finish`), so the tests' fake runs the real NUL rule,
    cut and cleaning end to end; `proc_cmdline_win.c` only reads and bounds-checks.
  - The worst-case size held by a test: +2 091 characters (about 610 tokens), 1 024 backslashes.

- 2026-12-03 (Phase 8), owner's decisions on batch 1 (`build\p8-batch1.md`):
  - **A1:** runs of repeated short-lived processes in `history metric=processes`, by default;
    `coalesce: false` gives the full list. Additions: runs past the cap of 8 are counted (runs
    omitted and the processes in them); runs ordered by count, largest first; the description
    says a run replaces its rows and how to get them (`coalesce: false`, usually with `name`);
    tests for 2 and 3 members, a member over 10 s, a member with a snapshot time (never merged),
    several parents, more than 3 exit codes, more than 8 runs, the worst-case size.
  - **B1:** for `metric=processes` the period ends at `complete_through_utc` while it is given,
    with `after_complete_through {starts, exits}`; the description says `minutes_back` then ends
    about 5 s before now.
  - **C1, for every history row:** each UTC from the nearest system reading; TOOLS.md records
    that UTC can repeat inside a `clock_changed` gap and that a bucket across a correction can be
    a few seconds wider or narrower in UTC.
  - **One bump, `schema_version` 5**, for A, B and C; worst-case limit 6 100 tokens.
  - **Trace tools deferred:** `trace_capture` no-go; `driver_attribution` no-go for now, with the
    trigger in ROADMAP ("Deferred"); `build\p7-trace-design.md` kept, still unreviewed.
  - **Next phase after v0.7.1:** opt-in command lines (#4), network link facts (tier 1), the
    GPU vendor library unloaded when idle (#31), in that order; ROADMAP renumbered (Phase 9;
    optional extensions Phase 10; network test and measure, tiers 2 and 3, Phase 11).
  - Mine, under the owner's rule: Phase 9 is tagged `v0.9.0` (the minor version keeps the phase
    number; there is no v0.8.0), and Phase 11 `v0.11.0`.

- 2026-12-03 (Phase 8), engineering's decisions after the client re-check:
  - **Runs keep the rule as built (a):** three or more, same name and parent name, exact times,
    at most 10 s each, whether they repeat over time or arrive in a burst. Not a time-span
    condition (it would put a build's compiler bursts back as rows); not more listed codes.
  - **`exits_nonzero`** added to each run (schema 5, before v0.7.1; additive). Worst case
    re-measured: 6 029 tokens (20 618 characters), within 6 100.
  - Claude desktop's reading of two `git.exe` runs as one recorded in FINDINGS 2i; no contract
    change unless it recurs.
  - **`exit_codes_more` as built** (engineering, confirmed 2026-12-03): it counts the processes
    whose exit code is not among the three listed, so the listed counts plus it equal `count`.
    The earlier wording "further distinct codes" was engineering's error. No second field for
    distinct codes.

- 2026-12-03 (Phase 8, part 1, v0.7.1), taken on my recommendation under the owner's rule
  (decisions that change no tool contract, permission, installed system or DESIGN decision):
  - **#29.1, the sleep label:** a suspend notice's mark is taken only by the resume notice or by
    a gap that closes longer than 2 s (the 1 Hz schedule calls a reading late at 2 s). No rule
    folds a `clock_changed` gap into a later `sleep` gap. Test: the exact 2026-12-03 order, the
    Fast Startup order, and the 2026-11-30 order (unchanged).
  - **#29.2, the cross-check after a wake:** after a `sleep` or `late_ticks` gap or a resume
    notice, the next snapshot's cross-check is held back once (its starts wait for the snapshot
    after), unless the session has delivered an event since. One snapshot, not a time bound:
    the held events came 0.12 s and 0.6 s after the snapshot in both measured wakes. A held
    check neither passes nor fails, so `complete_through_utc` may be null for up to one more
    interval after a wake (conservative). Logged with a count.
  - **#29.4, the unexplained missing start: a cause found in the code, to be confirmed on the
    PC.** The service's session uses per-processor buffers, and Learn says events logged on
    different processors may then be delivered out of order. A process whose stop is delivered
    before its start got an exit-only row, and the start was dropped as a duplicate, so the
    cross-check found no start: exactly a loss with 0 lost by ETW. Now the start completes the
    row; each case is counted and logged ("a stop arrived before its start"). Not switched to
    `EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING`: Learn advises against it above about 1 000 events
    a second, the join makes order irrelevant, and the session's settings stay as D20 has them.
    `seen_samples` is 0 for such a process (which snapshots saw it is not known at the join).
  - **Delays that span a sleep** were already counted apart in Phase 7 (`core/procev_sleep.c`):
    nothing left to do for item 1's last clause.

- 2026-11-30 to 2026-12-03 (Phase 7), owner's decisions (details in `build\p7-design.md`
  and COLLECTOR_NOTES 19-28):
  - **D20:** process start and stop events by ETW in the service, the one standing
    exception to D7; the minimum permission; the off switch; stop guarantees.
  - **C3:** 16 384 ring rows (reach measured, #30). **C5:** the name table for
    `history`'s answers deferred. **C6:** `spinner_e2e` upper window limit 3100 ms with one
    retry on the upper bound only, warned on the CI run; about 2 jobs in 80 expected.
  - **Decision C:** late is ETW's own delay over 5 s; the queue drained at each `history`
    call; one drain helper on the loop thread, with the tick audit.
  - **P1-1 (b), P1-1a (a):** liveness for `complete_through_utc`; cross-check window =
    interval + 5 s; losses back-dated to the last passing check; `last_cross_check_utc`;
    up to 35 s undetected at 30 s. **P1-2:** Decision C for `late_events`. **P1-3 (a):**
    `source` etw / snapshots / mixed; periods capped at 8. **P1-4:** on by default for a
    new install, to be reconsidered before distribution. **P1-5 (b):** warn plus a summary
    annotation.
  - **P2-1 to P2-4:** order server_info → `--process-events` → history; the state in the
    pipe greeting, with "present/absent"; exit codes, idempotent, three state lines; an
    explicit flag at install wins.
  - **P3-1 to P3-6:** `process_events` only with `metric=processes`;
    `complete_through_reason` separate; `oldest_event_utc` and `late_events_since_start`;
    `start_source` / `exit_source`; exactly one exit form, nulls kept;
    `bucket_width_seconds`; cause codes; the worst-case limit = measured + about 4 %, at most
    6 100 tokens (5 900 set).
  - **P4-1 (a):** the sleep mislabel is v0.6.0 logic meeting a different event order:
    an Issue (#29) and Phase 8's step 0, with a known-limitation sentence in the
    description. **P4-2:** `since_utc` recorded once per state.
  - **Fast Startup (a):** the 5 s margin stays; events whose delay spans a sleep are
    counted apart, not as late.
  - **Step 3:** the first missing start of a failed cross-check is named in the log.
  - **(b), 2026-12-03:** `name` for `history metric=processes`, exact, A-Z case-insensitive,
    checked like an identifier, echoed in `name_filter`; paging with a time bound left for
    a later phase (#32).
  - **Renumbering, 2026-12-03:** trace tools Phase 8, optional extensions Phase 9, network
    test and measure Phase 10.

- 2026-11-29/30 (Phase 6, part 2), owner's decisions:
  - **B1:** system totals every 1 s, process snapshot every 10 s (0.083 % measured).
  - **B2:** the adaptive interval, by thread cycles (not `GetProcessTimes`, whose 15.6 ms
    steps and whole-process scope cannot time one tick), with the 1 Hz read counted; a
    30-minute window of time; a prediction from the cost per snapshot; one level at a time;
    up over 0.100 %, down at 0.090 %; stay at 30 s with `over_budget`; no hold after a step.
  - **B5:** `history` keeps its ranges and defaults; the newest 30 events with exact counts;
    the measured sizes held by a test (limits 2 000, 6 100, 4 000 tokens).
  - **Memory:** in MiB; three limits (history 12 MiB, service 24 MiB, growth 256 KiB an
    hour after warm-up). DESIGN.md section 4 changed accordingly.
  - **e2e:** `--dump system` checked over 2 s, range 90-110 % kept.
  - **Snapshot memory:** two arenas freed in turn for v1, no arena reuse (my recommendation;
    the owner raised no objection; the overnight run showed no need to change it).

- 2026-11-28 (Phase 5), owner's decisions:
  - **Design decisions 1-8:** `schema_version` 3 (compact `cpu_core_activity`);
    `throttled` from `% Performance Limit`; commands executable-only, `include_arguments`
    opt-in; service origin by the Windows folder plus the self-reported company; D13 for
    devices (no SATA SMART attributes); `wmi_activity` as a separate tool, never enabling
    the Trace channel; the playbook with four changes; the network test-and-measure phase
    becomes Phase 9 (Phase 10 since 2026-12-03).
  - **Oracles:** smartctl elevated as the primary `drive_health` oracle, the reliability
    counter as secondary; the full services comparison through `--dump services`, with
    `top_n` kept at 200.
  - **Installed copy:** `.mcp.json` points at `install/winperf-mcp.exe`, with no
    machine-specific part; BUILDING.md says to install before testing.
  - **Guidance rules:** all six in the prompt; rules 2 and 4 in the instructions (capped at
    2 048 bytes); rules 1, 3, 5, 6 in the tool descriptions they concern; `startup_items`
    `entry` so rule 5 asks for one command only.
  - **Prompt acceptance item:** first marked not met; met once Claude desktop was found to
    show it; the Issue narrowed to the clients that do not.
  - **`cpu_core_activity`:** notable cap lowered from 8 to 6, so the worst case stays under
    1 000 tokens, checked by a unit test.

- 2026-11-27/28 (Phase 4), owner's decisions:
  - **Remote addresses:** off by default, with an `include_addresses` opt-in. DESIGN.md §7
    adds the rule that the server never resolves an address to a host name.
  - **SIDs:** masked default-deny, with a Microsoft-sourced allow-list (COLLECTOR_NOTES 5).
  - **NVML:** no WinVerifyTrust check; loading from System32 only is enough. Clock-event
    reasons moved to Issue #13.
  - **Slot opening:** every slot is opened before a window's first sample, and a test
    checks it.
  - **GPU columns in `top_processes`:** filled on every call, decided by measurement.
  - **Connection lists:** merged by pid, proto, state, port role and port, and remote
    scope, with a count; one row per connection with `include_addresses`.
  - **`disk_net_activity`:** later-call budget raised from 25 to 47 ms.
  - **GPU tolerances:** approved.
  - **"Network test and measure":** added to ROADMAP as an unnumbered later phase. Active
    tests come only behind a flag and a D7 exception written before any code.

- 2026-11-26: licence is **MIT** (owner's choice; Phase 0 open question closed).

- 2026-11-27 (Phase 3, owner-approved): long-lived PDH state (D9); one request at a time,
  no progress notifications, cancellation not acted on (D10); fixed minimal access rights,
  no `PROCESS_VM_READ`, thread modules opt-in (D11); command lines not collected in
  v0.3.0, option (b) in Issue #4, option (c) ruled out; invisible characters = Unicode Cf
  + four Hangul fillers; `max_core` split into group and number; new Phase 5 "Slow-PC
  diagnosis", later phases renumbered; Gemini CLI replaced by Antigravity.
- 2026-11-27 (Phase 3): identifiers are never clamped (D12, owner's decision); the System
  Idle Process is not ranked; the timeout measurement used one long sleep per client
  instead of narrowing N (each change needs a client restart); parallel calls detected
  from input waiting after a reply, since the server reads one message at a time.

- 2026-11-26 (Phase 2): `--dump` accepts `key=value` pairs as well as one JSON object
  (DESIGN.md §3), because PowerShell 5.1 strips double quotes from arguments. Approved by
  the owner on the condition that both spellings become one arguments object before
  validation; `tests/test_dump_args.c` checks it.
- 2026-11-26 (Phase 2): ROADMAP Phase 2 elevation item changed to "same output elevated
  and unelevated"; the `degraded[]` check moved to Phase 3 (`process_detail`). Owner's
  decision: the process snapshot opens no process, so nothing can degrade.

- 2026-11-26: no decision changed in Phase 1. Implementation choices recorded for later
  phases: CMake ≥ 3.25; static CRT (`/MT`) except the ASan preset (`/MD`); the protocol
  layer reaches the OS only through `src/core/platform.h`, so unit tests link a fake.
