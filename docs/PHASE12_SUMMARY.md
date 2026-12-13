# winperf-mcp Phase 12 summary

Phase 12 (v0.12.0), as of Dec 5, 2026

## At a glance

Phase 12 shipped as v0.12.0 on 2026-12-05. It fixed what the owner's test questions in Claude desktop found: four contract changes and one measurement. `schema_version` is now 7, because a row of `recent_events`' `messages_of` can now hold many events.

The items came from ROADMAP "Candidates from client testing". Each one followed the same order: measure on the owner's PC, bring a proposal to the engineering team, build what was approved, check it against an oracle, and re-ask a question cold (a new chat) in Claude desktop. There was one pull request per item, #59 to #62, then this wrap-up. CI was green on every PR before it merged.

Not in this phase: distribution (Phase 13), stored history, the daily report, the trace tools and tier 3.

## What shipped

| PR | Item | Change |
| --- | --- | --- |
| #59 | 1 | `recent_events` `messages_of`: pages of up to 50 rows, identical messages folded with a `count`, an opaque `next_cursor`, `messages_covered`; `schema_version` 7; `--dump eventpage` |
| #60 | 2 | `system_snapshot` `host`: `running_s`, `last_power_on`, `last_start_from_off`, kept between calls; the uptime sentence in the description; `--dump boot` |
| #61 | 3 | Account names and addresses masked in event text (rules A1-A4, B1-B3); `--dump masks`; a fix to the message-format handle cache |
| #62 | 4 | The direction marks Windows puts around dates removed from event text, at word edges only |
| - | 5 | A 30-day lookback at error or critical severity: measured, not built |

## Item 1: reading past 30 messages

- **The problem:** "What changed in the last month?" stopped at 30 messages per group. In one answer, four groups were cut: 387 servicing events, 276 Store updates, 130 service installs and 91 installer events.
- **Folding.** Identical messages fold into one row with `count` and `first_utc`. "Identical" means the same level and the same masked, cleaned text before the 1 000-character cut. On the owner's PC, 1 722 identical events fit in one row.
- **Pages.** A page holds up to 50 rows within the 11 000-character budget for rows, so the answer stays within about 12 000 characters. It also ends after 5 000 events formatted, and every page covers at least one event.
- **The cursor** is built on the event record number, not the time: 30 or more events can share one millisecond. It is parsed strictly, and refused when it is not the server's or names another group. A log cleared between pages is noticed (60 s slack) and reported in `degraded[]`.
- **Checked against `Get-WinEvent`:** every page of the four groups joined the next with no gap or overlap (M2). The worst answer measured was 11 189 characters. A per-event scratch memory area keeps memory flat; the service memory test showed no growth.

## Item 2: uptime and the kind of power-on

- **The problem:** `uptime_s` read 5 days on a PC that had been shut down several times. With Fast Startup, Shut down hibernates the kernel, so uptime keeps counting.
- **New fields:** `running_s` (time actually running, which leaves out sleep and hibernation), and `last_power_on` and `last_start_from_off` with a kind: `full_start`, `fast_startup`, `hibernate_resume`, `sleep_resume` or `unknown`. They are read from the System log by a fixed rule. Anything the rule doesn't recognise is `unknown`, never the nearest match. Undocumented sources (Kernel-Boot 27's boot type, the `HiberbootEnabled` value) and the misleading Kernel-Power 107 are not used.
- **Checked by hand** against a list of 23 power-ons in 30 days.
- **Cost:** reading costs about 36 ms, inside Windows' own search, so the result is kept until the boot time or the time asleep changes. The threshold is 1 000 ms; the clock jitter measured was 16 ms. A call that reads adds about 40 ms in the front-end and 60 ms through the service. A kept call adds nothing measurable. The three fields add 165 characters, 181 at most.

## Item 3: account names and addresses in event text

- **Survey of 30 days (M7):**
  - 140 messages with `<PC>\<account>`;
  - 405 of the owner's profile paths, plus the paths of two other local accounts;
  - 104 IPv4 addresses in an address context;
  - no e-mail, IPv6 or hardware addresses.
- **What a rule must not match:** every valid dotted number without an address context was a version: 147 Windows Error Reporting parameters, 176 labelled versions and 12 package folders.
- **Rules:**
  - A1, this PC's `<name>\<account>`;
  - A2, a labelled `<domain>\<account>` (8 Windows domains kept);
  - A3, profile folders, including the 8.3 short form and forward slashes (Public, Default, Default User and All Users kept);
  - A4, a strict e-mail shape;
  - B1, IPv4 only in an address context (loopback and 0.0.0.0 kept);
  - B2, IPv6;
  - B3, hardware addresses.
- **Accepted limits** (DESIGN section 7):
  - The PC's name alone is not masked. To revisit in Phase 13: the owner's computer name contains the owner's online handle, and a client quoted it.
  - Host names are not masked.
  - An address after "from" or "to" with no port is not masked. No such address appeared in 30 days.
- **Oracle (`--dump masks`, every event of 30 days):**
  - 1 066 messages changed;
  - no message got longer;
  - the 685 dotted values that cannot be addresses were all unchanged;
  - the 45 IPv4 masks were all Time-Service peers.
  - A test fixture holds the 108 distinct version values from the owner's logs. Valid four-part values are left out on purpose, because one could be a real address.
- **A bug found on the way:** the cache of message-format handles closed a cached handle once it was full. On a read with more than 32 event sources, later messages from those sources came back null: 19 311 of 30 985 in the oracle, 330 after the fix. The fix shipped in #61.
- **Fuzzing** (`fuzz_privacy`) found two cases where masking twice changed text. Both were fixed and are now regression tests.

## Item 4: the "?" around dates

- **Survey (M9):** all 4 717 "?" in 30 days were U+200E LEFT-TO-RIGHT MARK, which Windows puts around the parts of a date: `?2026?-?11?-?29`. No other invisible character appeared.
- **The rule, with the engineering team's refinement:** U+200E, U+200F and U+061C are removed from event text where at least one neighbour is not a letter or digit. A mark inside a word keeps its "?", because removing it would join a word (`sv?chost.exe`). A check before building found 0 of the 4 717 marks inside a word.
- **Where it runs:** before the masks, not in the cleaning function. Cleaning runs after the masks, so a mark between "address" and an address would have hidden the address from the IPv4 mask, and cleaning would then expose it.
- **Every other invisible character keeps its "?":** direction overrides and isolates, zero-width characters, tag characters and controls. So do process, service and file names.
- **Oracle:** 4 747 marks dropped and 0 kept; the mask counts were unchanged.

## Item 5: a month of errors without event ids (measured only)

| Case | Events | Groups | Wall ms (median) | Groups part of the answer, default 20 groups |
| --- | --- | --- | --- | --- |
| Today: 24 h, error | 16 | 8 | 90 | 3 266 characters |
| 30 d, error | 419 | 29 | 141 | 7 710 characters |
| 30 d, critical | 1 | 1 | 76 | 391 characters |

- **Cheap:** about 50 ms more, under one CPU tick in our process, and 2 % of the read limit. The worst-case size is bounded by `top_n`, not the window, so it doesn't change.
- **The real limit is ordering.** The Ethernet adapter's two hardware I/O errors of 2026-11-29 (`rt640x64` event 2) rank 20th of 29 groups, the last one the default answer shows. Rare device errors sort below noisy ones. One more busy error group would have hidden them.
- **For Phase 13 to decide:** allowing 30 days at error or critical is cheap. The ordering, and how a client finds a rare device error, is the question. I recommend not changing the ordering, which other answers rely on.

## Verification

| Area | Oracle or method | Result |
| --- | --- | --- |
| Event pages | `Get-WinEvent`, four groups | Every page joined with no gap or overlap; 11 189 characters worst |
| Power-ons | A hand-checked list of 23 power-ons, and Task Manager's up time | Every kind right; one interrupted sequence is `unknown` by design |
| Masks | `--dump masks` over every event of 30 days; a fixture of 108 real versions | Nothing longer; no version changed; every IPv4 mask a Time-Service peer |
| Marks | Survey M9 and the word-edge check M10; the oracle rerun | 4 747 dropped, 0 kept |
| Robustness | `fuzz_privacy`: never longer, idempotent, UTF-8 kept valid | Two defects found and fixed; millions of runs clean |
| Build | MSVC `/W4 /WX /sdl /analyze`, three presets | 89 / 89 / 88 passed before each push |

## Client re-checks (Claude desktop, a new chat per question)

| Item | Question | Outcome |
| --- | --- | --- |
| 1 | What changed in the last month? | 15 calls; the first client use of `next_cursor`; every cut stated ("73 of 130") |
| 1 | How often does the Hyper-V switch create and delete adapters? | 6 calls; answered from the counts, "the 35 most recent of the 1,100" |
| 2 | How long has my PC actually been running, and when did it last come on? | 3 calls; every figure right, including a sleep resume and a full start |
| 3 | DCOM 10016 for which user? Time servers? Crash report files? | The account as `<PC>\*`; addresses as `*.*.*.*`; profile paths without the name |
| 4 | When did my PC last start, and any unexpected shutdowns? | Every quoted date clean, with no "?" |

## Not built, and why

- **A time-based cursor (`before_utc`):** 30 or more events can share one millisecond.
- **Folding by a skeleton with numbers blanked:** it would hide KB numbers, versions, error codes and pids.
- **Cursor state kept in the server:** it contradicts the stateless design.
- **Changing `uptime_s` to count from the last power-on:** it would change a field's meaning. Today it matches Task Manager.
- **Reporting the Fast Startup setting, or Kernel-Boot 27's boot type:** both are undocumented. The behaviour in the log is the better evidence.
- **A list of power-ons in `system_snapshot`:** `recent_events` with those event ids already gives it.
- **Masking every IPv4-shaped number:** there were 335 versions against 104 addresses.
- **Masking the user's name wherever it appears, or masking whole providers:** a name list can't be known on another PC, and the rest of those messages is the useful part.
- **Masking host names, and "from"/"to" as address words:** nothing tells a host from a product name, and both words precede versions.
- **Removing every invisible character, or changing the shared cleaning function:** overrides, zero-width and tag characters can hide or reorder text, so they keep their marker.
- **The 30-day severity lookback, in this phase:** measured only, as agreed; the ordering question comes first (item 5).

## Lessons

- **An oracle that formats everything finds what the tool hides.** The handle-cache bug only showed once every event of 30 days was formatted.
- **Fuzz for idempotence when masks interact.** Masking twice must change nothing, and that found two defects the unit tests didn't.
- **Survey, then count the refinement.** The word-edge rule was checked against all 4 717 marks before it was built.
- **Order matters in a text pipeline.** Anything that removes characters runs before the masks, or it can expose what a mask would have caught.
- **Reinstall the service after every rebuild.** One re-check found the service on the previous build (`version_mismatch`). It was caught by asking `server_info` first.
- **Write non-ASCII bytes as escapes.** Some file transfers turn `\u` escapes into the characters themselves. Byte escapes (`\xE2\x80\x8E`) or building the backslash in code avoids it.

## Open items

- **Skill lines for the engineering team:**
  - item 1: the `messages_of` 30-message line, and 7045 meaning "a service was installed";
  - item 2: optionally `running_s` and `last_start_from_off`;
  - item 3: a `*` in event text is a mask, not a wildcard;
  - item 4: a "?" in event text marks a hidden formatting character.
- **Phase 13 decisions:**
  - masking the PC's name (A5);
  - the 30-day severity lookback and how a rare device error is found (item 5).
- **Antigravity checks** of Phases 10-12, and the owed iCUE re-ask, after 2026-12-10. Not a release gate.

Detailed records in the repository: STATUS.md (the Phase 12 summary and the decisions log), CHANGELOG.md (v0.12.0), DESIGN.md (section 7), TOOLS.md (sections 1 and 7, and the developer modes), COLLECTOR_NOTES.md (section 6), FINDINGS.md (2n) and CLIENTS.md. The batches the engineering team approved are `build\p12-batch1.md` to `p12-batch9.md`.
