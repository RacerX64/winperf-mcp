# winperf-mcp Phase 12a summary

Phase 12a (v0.12.1), as of Dec 7, 2026

## At a glance

Phase 12a shipped as v0.12.1 on 2026-12-07. It was privacy work and small fixes before the
repository goes public and strangers install it. It was code only: no packaging, installer or
README. `schema_version` stays 7: no output field changed its meaning and none was removed.

Every item followed the same order: a branch first, then a survey on the owner's PC, a batch of
proposals with a recommendation for each, the owner's and the engineering team's decision, the
build, an oracle over real data, and a cold re-check in Claude desktop. There was one pull
request per item. No PR merged with a check failing or before a re-run finished.

The owner's names never went into a file or a batch: surveys read them from Windows at run time
and printed counts only, and every example uses invented names (`FAKEPC`, `alice`,
`example.com`).

## What shipped

| PR | Item | Change |
| --- | --- | --- |
| #65 | 1 | This PC's name masked in event text, in five name positions (rule A5); A1 no longer masks inside a path |
| #66 | - | The owner's names removed from two tests and four docs; `scripts\privacy-scan.ps1`, a local check before each push |
| #67 | 2 | Profile folders, SIDs and the PC's name masked in every path and command line a tool shows (rule P1); `startup_items`' `entry` input masked, with `entry_note`; a task's full SID fixed |
| #68 | 3 | `PRIVACY.md`, for someone who has never seen the project |
| #69 | 4 | `recent_events` reads 30 days at severity error or critical without event ids; rule 8 says how to see past the `top_n` cut; a CI race in `stdio_e2e` fixed |
| #70 | 5 | The service log's SID, logged inputs, the client's name and the installer's output masked |

## Item 1: this PC's name

- **Survey (M1):** the name appeared in no tool's output except event text: 179 places in 30
  days, all in four positions. DESIGN's line that it appears in `system_snapshot` was stale.
- **The rule:** a whole-word rule would have hidden product and path words on a PC named OFFICE,
  WINDOWS or SERVER (up to 8 504 messages, M2). The name positions with a path guard hid nothing
  and kept 179 of 179 (M2b). So A5 masks only `<PC>\<account>` outside a path, "computer <PC>",
  "(<PC>)", "<PC>$" and `\\<PC>\`, in every form and case of the name.
- **Found on the way:** A1 masked inside a path on a PC named like a folder
  (`Microsoft Office\root\...`; 195 messages). Fixed with the same path guard.
- **Oracle:** 179 masked, 0 left, the lookalikes unchanged, nothing longer. Claude desktop showed
  no form of the name.

## Item 2: paths and command lines (rule P1)

- **Survey (M6):** a profile folder `\Users\<name>\` showed in process image paths, command lines
  and startup commands (166 places). One scheduled task's full SID had shown in `startup_items`
  since Phase 5, against the standing rule.
- **The rule:** the event-text masks, without the direction-mark step, then cleaning, then the
  cut, on `image_path`, `command_line`, `startup_items`' text fields, `services_overview`'s
  `executable` and `arguments`, and `wmi_activity`'s `sample_operation`, in the front-end and the
  service alike. Facts computed from a path (versions, `running_count`, the Windows folder check)
  still use it whole.
- **C5:** `startup_items` masks its `entry` input before comparing; when several entries read the
  same, all are listed with `entry_note`.
- **Found by the oracle:** A2 read Chrome's `User Data\Crashpad` as an account, and A5 missed the
  name after `/user:`. Both fixed.
- **Oracle:** 153 folders and the one SID masked, 0 other hits, no two values or programs became
  one, nothing longer. Side by side, `process_detail` was 378 characters shorter over 62 calls.
- **Accepted loss:** an ssh-style git remote reads `*@*:octo/repo.git`.

## Item 3: PRIVACY.md

Written from DESIGN section 7 and checked against the code. The engineering team's edits made it
say what the optional service adds and that `--uninstall-service` removes all of it (checked in
`svc_install.c`), that the AI assistant (not the user) chooses the sensitive options, that names
the user chose are reported as they are, which logs are read (never Security), and that the
program never looks up a name or asks for the location. Each "never" is backed by a test, a lint
rule or the code, listed in PR #68.

## Item 4: a rare device error in a month

- **Survey (M13):** 30 days at error held 412 events in 29 groups. The NVIDIA driver's
  `nvlddmkm` 153 ranked 16th and the Ethernet adapter's `rt640x64` 2 ranked 20th, below daily
  noise. In 24 hours neither showed, and a client without the skill could not ask for more.
- **C6:** 30 days at error or critical without event ids. Windows filters by level, so it stays
  cheap (159 ms against 93 ms). Warning and info keep 24 hours. The ordering is unchanged.
- **C7:** rule 8 in `recent_events`' description and the prompt: a device that failed twice in a
  month sorts below daily errors; read 30 days at error, and raise `top_n` or narrow when
  `group_count` is above the groups shown.
- **Found while testing the read limit:** `providers` narrows the groups but not the reading (it
  is compared after reading), so the read-limit reason names `logs`, `event_ids` and
  `minutes_back` instead.
- **Re-check without the skill:** Claude desktop read 30 days at error with `top_n` 50 and found
  both device groups with their dates.

## Item 5: the logs and the installer's output

- **Survey (M15):** the only personal item in any log was the allowed user's full SID in
  `service.log`, once per service start (39 lines). None in about 3 700 front-end log lines.
- **The fix:** the SID keeps its RID; logged inputs and the client's name get the masks before
  the 64-byte cut and again after it; the installer shows a person's account as `*\*`, this PC's
  name as `*` and SIDs by RID, and says who may connect in words. Old log lines are not rewritten.
- **The over-the-shoulder case:** without `--allow-user`, the elevated command's own account is
  allowed, so an administrator's password typed at a standard user's prompt allows the
  administrator. Not changed; the output now says so when it can tell (Phase 13, item 7).
- **Oracle (M16):** the PC name, the account name and a full SID 0 times in the outputs of
  install, `--process-events`, `--etw-access` and uninstall, and in the new log lines.

## Verification

| Area | Oracle or method | Result |
| --- | --- | --- |
| The PC's name (A5) | `--dump masks`, 30 days; pretend names OFFICE, WINDOWS and others | 179 masked, 0 left; 0 false positives |
| Paths (P1) | `--dump pathmasks`; the two routes compared | 153 folders and 1 SID; 0 other hits; no value or program merged |
| A month of errors | `test_recent_events_rare`; M13 and M14 on the real PC | both sides of the line; the read limit with 25 000 errors |
| Logs and installer | M15, M16 with names read at run time | 0 names in every output and new line |
| Robustness | `fuzz_privacy`: never longer, idempotent, UTF-8 valid, nothing in a name position; the log path too | two idempotence defects (A5 with the address masks) found and fixed before a build |
| Repository | `privacy-scan.ps1` before every push | clean; one gap found and closed |
| Build | MSVC `/W4 /WX /sdl /analyze`, three presets | 94 / 94 / 93 at the end |

## Client re-checks (Claude desktop, a new chat per question)

| Item | Question | Outcome |
| --- | --- | --- |
| 1 | Who or what restarted my PC in the last 30 days, and from which account? | No form of the name; `*\*` read as an account it could not name |
| 2 | Which programs start when I sign in, and where are they installed? | `C:\Users\*\...` throughout; the client read `*` as the hidden user folder on its own |
| 4 | Has my graphics driver or network adapter had any problems this month? (skill off) | The 30-day error read with `top_n` 50; both device groups found |

## Not to build next, and why

- **Rewriting logs written before 0.12.1:** it would change evidence the user may need, and
  `--uninstall-service` already deletes the service's logs. PRIVACY.md says old logs are not
  cleaned.
- **Masking names the user chose** (drive labels, connection names, task and service names): no
  shape tells them apart from product names, and a name list cannot be known on another PC.
- **Masking program names in process-event log lines:** they are what the tools report, and the
  reason those lines exist.
- **Putting `providers` into Windows' query** so that it narrows the reading: it would change what
  a 30-day `providers` call reads, and no PC measured hits the 20 000 limit. Reconsider with
  evidence of a PC that does.
- **Reordering groups so rare ones rise, or a list of groups below the cut:** other answers rely
  on the order, and `group_count` with `top_n` 50 already reaches them (29 groups here).
- **The driver's service name in `disk_net_activity`** (`rt640x64`): it helps only network
  adapters, and rule 8 found the errors without it.
- **A finer A4 rule for `user@host:` remotes:** it would unmask real `name@host` pairs in event
  text, for a case seen nowhere on the owner's PC.
- **A per-field "masked" flag in answers:** every client re-check read `*` correctly, and the flag
  would add size to every answer.
- **The privacy scan in CI:** it would store the names in the repository (the owner's rule).
- **Changing the allowed-user default or the process-events default now:** both are installer
  decisions for Phase 13 (ROADMAP items 6 and 7).

## Slips and how each was closed

- **M1's first run printed a fragment of the PC name** (a fixed-width window). The reports were
  cleared and later scripts check five-character runs and mask word by word.
- **M2's report let the account name be inferred** from the word around it. Placeholders for
  whole words replaced it; masking word by word became the rule.
- **A byline mask of mine printed a first name** in my own tool output (wrong replacement order).
- **Item 2's new test reached main without being scanned**: `privacy-scan` read tracked files
  only. It held two invented addresses outside the allow-list. The scan now reads new files too.
- **Reading `build-all.log` put the expanded profile path into my own tool output**: the build
  script printed it. The script now writes `%LOCALAPPDATA%` and `%USERPROFILE%`.
- **An interrupted `git switch`** left item 2's files half changed; the commit was safe and
  `git restore` put them back. Let each git command finish.

No personal name reached a commit, a pull request, a batch or a reply; the addresses in item
2's test were invented.

## Lessons

- **Search new files, not only tracked ones,** before a push: the file most likely to hold
  something new is the one not added yet.
- **Developer scripts print paths too.** A privacy pass covers the program's own output, its logs
  and the scripts around it.
- **Test the advice, not only the behaviour.** The read-limit condition showed that `providers`,
  the advice drafted first, does not reduce reading.
- **Compare builds at the same moment.** One size run looked like growth because the second build
  ran a minute later, after live counters had gained digits.
- **A re-check without the skill is the real test of a description.** It showed the client
  finding the 30-day route from the tool's own words.
- **Mask after a cut as well as before.** A cut can end a word where a name position begins.

## Open items

- **Skill lines for the engineering team:** `*` is a mask in paths and command lines too, and
  `\Users\*\` is the signed-in user's own folder (item 2); "this PC's name" in the list of masks
  (item 1); the shorter device route, 30 days at error with `top_n` 50 (item 4).
- **Lint rules for the "never" claims that rest on the code alone** (another program's memory,
  the screen and window titles, stored passwords, running commands), proposed in PR #68.
- **Phase 13 installer decisions:** process events at install (item 6) and the allowed user after
  an over-the-shoulder elevation (item 7).
- **Antigravity's re-checks** of Phases 10 to 12a, and the owed iCUE re-ask, after 2026-12-10.
- **`spinner_e2e` on a starved CI runner:** the wrap-up's first release run (CI run 47823825954)
  failed there. On a 2-core runner with the spinner holding one core, a helper took 10.5 s and the
  MCP child was killed at 30 s before it answered, so every later check read nothing. No source
  change was involved. It is the fourth such failure on CI (two before the limits were set from
  measurements, one in #47); a longer kill timer, or a check that the runner is not starved before
  the timed stages, is worth a look in Phase 13.
- **Going public:** a fresh public repository from the cleaned tree, a noreply author address,
  `build\` out, and `privacy-scan.ps1` clean first (ROADMAP).
