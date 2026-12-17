# Changelog

Pull request numbers before 0.14.0, and paths under `build\`, refer to the project's private
repository and the owner's working folder. Neither is public: the public repository begins
with 0.14.0's tree as one commit.

## v0.14.1 — 2026-12-17 (a patch release): one request answered beside a client's defaults, the service's state told apart, and a bundle

### For people installing it

- **To update** from 0.14.0: run this installer over it.
- **One request in Claude desktop.** 0.14.0 refused the assistant's request to list one kind
  of event's messages one by one when the app added the default for `logs` to the call,
  seen on a test laptop on 2026-12-14, three times of three. 0.14.1 accepts `logs` beside
  `messages_of` when it includes that group's log or is the default. Not shown in that app:
  on 2026-12-16 the same install no longer added `logs` to the call (read from the
  program's debug line), and no refusal was seen on 0.14.0 or on 0.14.1. The fix rests on a test
  that sends the request as it was seen on 2026-12-14. The app's version was 19.9903.1 on
  2026-12-15 and 19.28495.1 on 2026-12-17; which of the two ran on 2026-12-16 was not
  written down. The same 19.9903.1 from the Microsoft Store did not add the inputs on
  another PC on 2026-12-15. So an update of the app may have ended it, and that is not
  established.
- **Installed, or installed and not started yet?** In the first minutes after Windows
  starts, the background service has not started. `history` now says so, and to ask again
  in a few minutes; 0.14.0 answered as if the service were not installed. `server_info` tells
  the two apart as well.
- **A bundle.** The release holds two more files: `winperf-mcp-0.14.1.mcpb`, the same signed
  program packed as a bundle (`.mcpb`) for AI apps that install bundles, and `server.json`,
  the description of that bundle for the MCP Registry, which is nothing to install. A bundle
  runs without the background service, so without `history`. The release's own job packs and
  checks both, and both are listed in `SHA256SUMS.txt`.
  Installing the bundle was shown on a test laptop on 2026-12-16 (Claude desktop from
  Claude's own installer, Smart App Control on): by dragging the file onto Claude desktop's
  Extensions page, or through that page's Advanced settings. A double-click on the file did
  not install it there. The guide's section 13 has what was seen.
- **Your PC's name in the program's log, in one case, from 0.12.1 to 0.14.0.** See the next
  heading. Nothing left the PC by it.

### A gap in the log's masking, 0.12.1 to 0.14.0

The program writes one log line for each question an assistant asks, with the question's
options, and PRIVACY.md says that text in those options is masked: your PC's name becomes
`*`. From 0.12.1 to 0.14.0 that was untrue in one case: when a text option ended in the PC's
name followed by a backslash, the name stayed in the line. It could appear in the two log
files on the PC itself: `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log` and, with the
service, `C:\ProgramData\winperf-mcp\logs\service.log`. The diagnostics file drops the
caller's text from this line, so the name did not reach a diagnostics file by it. The
program sends its logs nowhere, so nothing left the PC. Found on 2026-12-15 while reading the
code for the new debug line, not from a report. Fixed: the finished line is masked once more
before it is written, with a test and a fuzz check. PRIVACY.md's sentence is true again and
is unchanged.

### What changed since 0.14.0

Pull requests #6 to #8 in the public repository, and the one that set the version.
`schema_version` stays **7**; no tool's output changed shape.

**The program**
- **`recent_events`: `logs` beside `messages_of`** (#6). Accepted when `logs` includes the
  group's log or equals the schema's default, in any order; only the group's own log is read
  either way. Any other `logs` is refused ("invalid input logs: with messages_of, logs must
  include messages_of's log or be left out"). `providers` and `event_ids` beside
  `messages_of` are refused as before ("invalid input messages_of: it names its own provider
  and event_id; do not give providers or event_ids with it"). The input schema keeps the
  default of `logs`; only the description of `messages_of` changed.
- **A test that sends every input's default, for every tool** (#6): 45 inputs with a
  default in 15 tools. No tool refuses. It fails on 0.14.0's code with the sentence the
  laptop showed.
- **At `--log-level debug`, a call's lists and objects are written out** (#6), one level
  deep, masked as the ordinary line is. The default log is unchanged. The diagnostics file
  shows that line with the caller's text left out.
- **`server_info`: `service.registered` and `service.windows_state`** (#7), from one read of
  Windows' list of services, made only when the service does not answer. The read changes
  nothing. `history` has three sentences for a service that does
  not answer: not installed; installed and not running now; reported as starting or running
  and not answering yet.
- **`--bundle`** (#8), the one option a bundle passes. It stands for `--no-service` and
  `--no-log-file`, and is refused together with `--service`, `--log-file`, `--enable-ping`,
  `--dump` and every set-up or install command. In such a copy `history` says that a bundle
  never uses the service and what to do for history, and `server_info` has
  `process.uses_service` and `process.from_bundle`.

**The release**
- **Five files** (#8): the signed setup, the skill's zip, the bundle, `server.json` and
  `SHA256SUMS.txt`. The bundle's manifest takes its version and its list of tools from the
  program itself, started as a bundle starts it; the program inside is byte for byte the
  signed one, proven by SHA-256 before and after packing; packing twice gives the same file.
  Nothing in the release's jobs talks to the MCP Registry.
- **The installer's tests also run for a change to the program's version or to its set-up
  code.** Before, a pull request that changed only those skipped them.

**The skill**
- Two changes for the new fields: it tells an installed service that has not started from
  one that is not installed; and in a copy started from a bundle it says that this copy has
  no history, without saying that no service is installed, and gives the installer as the
  step.

### What 0.14.0's pages got wrong

- **About Claude desktop.** They said that Claude desktop's chat sends every input's default
  with every call, "read from its log", and that what the app sends "may have changed" since
  Phase 12. What was read were the program's own log lines, which write a list as `[..]`: the
  four added inputs were seen, the contents of `logs` were inferred. And the same version of
  the app (19.9903.1) from the Microsoft Store sent no defaults on the owner's PC on
  2026-12-15: the two installs differ, and why is not established. The notes of the 0.14.0
  release are not edited; the pages in the repository are corrected.
- **A number.** The roadmap gave 39 inputs with a default. The test counts 45, and 9
  without, on schemas that are unchanged since 0.14.0 but for one description. The test
  sends all 45.

## v0.14.0 — 2026-12-15 (Phase 14): the first public release

### For people installing it

This is the first version published for anyone to use, as a public beta. If you are new: the install guide
(`docs/INSTALL.md` in the repository) has everything, and the README says what the program
does and what it never does.

- **One installer**, signed, for Windows 11. It offers two installs: for your AI assistant
  only (no administrator needed), or with a small background service that keeps the last
  hour, so that the assistant can answer "what happened ten minutes ago?". It sets up Claude
  desktop and Antigravity if you tick them. Run it again to switch between the two.
- **Check your download** against `SHA256SUMS.txt`, and the signer's name against the
  publisher named in the release's notes. Your browser may say the file "isn't commonly
  downloaded": that is about how few people have downloaded a new file, and the guide's
  section 3 says what to do.
- **An optional skill** for your assistant, `winperf-diagnostics-skill.zip`: which tools to
  use for which question, and what they cannot show.
- **To update**: run the newer installer over the old one. The program never checks for
  updates, and sends nothing over the network unless you switch on its one optional test;
  watch the repository's releases to hear of a new version.
- **To remove it**: Windows Settings, Apps, Installed apps. The uninstaller's result now
  says first if anything could not be removed, and what to do about it.
- **Known limits**, each described in the guide: tested on Windows 11, 64-bit, and nothing
  else; tested on English Windows only (three of the masks that hide names and addresses can
  miss on another display language; PRIVACY.md lists them); full graphics-card details on
  NVIDIA, basic figures on others; the installer sets up the two AI apps above, and another
  app can be set up by hand; with the service, its look back in time covers every program
  on the PC, including those of another person signed in at the same time (their names and
  how busy they were); in Claude desktop, as it was on 2026-12-14, the assistant's request
  to list one kind of event's messages one by one is refused: `recent_events` refuses
  `messages_of` there, because Claude desktop sends the default for `logs` with every call
  and `messages_of` does not accept `logs` beside it. The assistant then asks by event id
  instead. The fix is planned for 0.14.1.
- **Something wrong?** Make a diagnostics file (the installer's last screen shows the
  command) and open an issue; SECURITY.md for a security problem.

### What changed since 0.13.0

Pull requests from #92 in the private repository, and one in the public repository after the
release candidate was tested on a second laptop (2026-12-14). `schema_version` stays **7**;
no tool's output changed shape.

**The program**
- **`history` without the service says why and what to do** (#93), one sentence per state of
  the service, each ending with the state's name. No message names a developer document any
  more. The sentence quotes the installer's own label for the service; a test keeps the two
  in step.
- **`--uninstall-user` tells what it kept on purpose from what it could not remove** (#101).
  `KEPT:` is left on purpose (an entry you pointed elsewhere, a folder with files that are not
  the program's); `LEFT:` should have gone and could not be removed, with Windows' error.
  Exit code 1 only for `LEFT:`. A folder kept for someone else's files used to count as a
  failure.
- **An input sent as `null` counts as not given, in every tool** and in `--dump`. A client
  may send `null`, or an empty list, for an input it leaves out; such a call was refused
  before. A required input sent as `null`
  is refused as missing; `cursor` as `null` means the first page; for `logs` and `event_ids`
  an empty list counts as not given too. The input schemas are unchanged.
- The front-end's log counts each reason a line was dropped, and the end-to-end test prints
  the program's whole error output when it stops at a limit (#92): for two tests that have
  failed under load in CI. They are measured now, not cured.

**The installer**
- **A silent install that does not finish ends with exit code 20** (#96). Before, it could end
  with 0. Finished results end with 0; the build notes list every first line with its code.
- **The uninstaller's result is in a fixed order, what could not be removed first** (#102):
  `COULD NOT BE REMOVED`, `KEPT ON PURPOSE`, `ONE FILE REMAINS UNTIL WINDOWS NEXT RESTARTS`.
  A new first line, `NOT ALL REMOVED - n THING(S) COULD NOT BE REMOVED`, when anything is in
  the first part. Under each thing, what you can still do when the program is gone.
- **A failing administrator step no longer reads as one leftover file when the service is
  still installed** (#102): the result is `NOT FINISHED` and the uninstaller stays, so that
  it can be run again.
- **Screens 2 and 3 say what each install adds and whose programs it sees** (#103). "Other
  accounts" is gone: the service opens no program in another signed-in person's session, and
  the screens now say what its look back in time does cover.
- **Screen 2 keeps every sentence at large text on a low screen** (#103): where the page is
  too low, both texts go into one box that scrolls. The wizard is taller.
- **What the release candidate's session on the laptop showed was missing** (2026-12-14).
  Screen 1 says that the program contacts nothing unless you switch on its one optional
  network test. Screen 2 says the service reads "more of them, not all" of the programs that
  belong to Windows itself, not "most of them". The result names the optional skill and
  where to get it, when Claude desktop is set up. The uninstaller's first window says to
  close the AI apps completely and why, and an entry that could not be removed says "Usually
  the app was running: close it completely first." before its steps.
- A test switch for the message when unpacking fails after the service was removed (#95),
  in test builds only; the claim that it shows "no window" corrected where it was written.

**Releases**
- A tag's run now leaves a **draft release** with the signed setup, the skill's zip and
  `SHA256SUMS.txt` (#104 to #106). The job that creates it is the only one that may write to
  the repository; it proves each file is the one the job that made it checked; it never
  publishes. The owner publishes by hand.
- The signing job runs in a GitHub **environment** and waits for the owner's approval of each
  run (#106; DESIGN D25 says what that gives up and what replaces it).
- **The skill's zip is the same bytes for the same tree** (#106), so it can be rebuilt from a
  tag and compared.
- A release's notes say that the program "sends nothing over the network unless you switch
  on its one optional test". They are refused while the changelog's section for the version
  still holds a sentence about what no run has shown yet: that belongs in `docs/STATUS.md`.
- CI's actions are pinned by commit on current versions, and the compiler's environment is
  set by the project's own script (#94). Five signing secrets, not six.

**Pages**
- A README for someone installing it (#98); the install guide (#99); SECURITY.md and issue
  forms that ask for the diagnostics file (#100). PRIVACY.md says what is and is not shown
  when two people are signed in (#103).
- From the release candidate's session: the guide describes the browser's download warning
  (section 3), gives the labels for adding the skill as they were seen (section 6), and says
  that the service starts a few minutes after Windows (sections 11 and 12). The README says
  what a graphics card that is not NVIDIA's shows. The issue chooser has one entry for a
  security problem, GitHub's own. The skill tells the assistant that, in the first minutes
  after Windows starts, an installed service has not started yet: ask again, do not run the
  installer.

**Found in this phase and not changed in 0.14.0** (ROADMAP): `history` covers another
signed-in person's programs; the service decides by session, not by a program's owner; a
silent uninstall keeps no reason for a failed administrator step; a real failure while
unpacking has not been tested.

## v0.13.0 — 2026-12-11 (Phase 13)

Distribution: the program's own set-up commands, an installer around them, a signed release made
by CI, and three runs on a second laptop (ROADMAP Phase 13). One pull request per item: #73 to
#89. `schema_version` stays **7**. The repository is still private; 0.13.0 is for the owner's own
testing. Summary: `docs/PHASE13_SUMMARY.md`.

**Changed defaults (the service)**
- **Who may use the service** (#75; DESIGN D15). `--install-service` without `--allow-user` now
  allows the person signed in to the session the command runs in. Before, it allowed the account
  the elevated command ran as: a standard user's prompt answered with an administrator's password
  allowed the administrator, and the person's own AI app was refused. `--allow-user` still names
  another account.
- **Process events are off unless asked for** (#75; D20). A new install, and a service from
  before the switch, get them off; `--process-events on` turns them on; an existing setting is
  kept, so a PC where they were on stays on.

**New commands** (command line only; none is an MCP tool)
- **`--register-client`, `--unregister-client`, `--list-clients`** (#76, #77, #79, #83; D22). The
  program adds itself to Claude desktop's or Antigravity's own configuration file and takes itself
  out again: one entry, every other byte kept. The app must not be running; a backup is made and
  compared; the new text goes to a temporary file with the original's owner and access rules and
  is renamed over it; the file is read back. Anything not fully understood is refused and nothing
  is written (invalid JSON, a comment, a duplicate key, a link, a file over 1 MiB). Only an entry
  the program's own record names, whose command still starts the installed copy, is moved or
  removed, with any options added to it; an entry whose command was pointed elsewhere is KEPT; any
  other entry named winperf is left and reported. A registration names the installed copy, never
  the copy running the command. Nothing read from a client's file is printed, logged or recorded.
- **An empty settings file is an empty configuration** (#88). A file of zero bytes or of white
  space only (a freshly installed Antigravity has one) is registered into as if it held `{}`.
  Removed again it holds exactly `{}`: the one case where a file does not come back byte for byte.
- **`--diagnostics FILE`** (#78; D23). One text file for a bug report, built by allow-list:
  versions and builds, the service's state, the Windows build, hardware model names, whether each
  tool ran and its `degraded[]` reasons (none of its data), the clients registered, the end of the
  logs. Names, folders, addresses and text a caller supplied are out. It sends nothing and never
  writes over a file.
- **`--verify-install`** (#81, #84). Reads and reports, one line per check, and says it changed
  nothing: the installed copy, the service's folder, state and build, each registration, whether
  the program answers, whether the service's token is write-restricted. Exit code 1 when a check
  fails.
- **`--uninstall-user`** (#81). Removes what the program wrote in the user's account: its entries
  and their backups, its record, its log, its folders when nothing else is in them. KEPT and LEFT
  lines say what stayed and why.
- **`--uninstall-service` works from the installed copy** (#82; D24). A running program cannot
  delete its own file: it renames itself, and Windows deletes the renamed file and the folder at
  the next restart. The command says so. The program never reads or edits Windows' restart list.
- **`--install-service --start`**, and **`--wait-on-error`** (#84), for the installer's one
  elevated step.
- **`--no-log-file`** (#80), below.

**The front-end's own log** (#80; D24). A front-end started without `--log-file` also writes its
log lines to `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log`: tool names with arguments masked,
timings, error replies, never an answer. 256 KiB, one older file, the user's account only.
`--no-log-file` turns it off. Uninstall removes it.

**A tool field added** (#84). `server_info`: `service.token_write_restricted` (true, false or
null): whether the service's token is write-restricted on this PC, read by the service at its
start (D14). Reported, never a reason to stop.

**The installer** (#85, #88, #89; D25). `winperf-mcp-setup-<version>.exe`, an Inno Setup 6.7.4
shell around the commands above.
- It never runs as administrator and refuses if started that way. The one elevated step is the
  program's own `--install-service --start` or `--uninstall-service`, through Windows' prompt.
- Two installs: for the AI assistant only (no prompt), or with the background service. Run again,
  it changes one into the other, and the apps' entries follow the program.
- Before anything is changed it shows the complete list of changes, each with its undo.
- An app that can be set up is shown ticked; pressing Next with nothing ticked asks first; a
  result with no app set up is titled `INSTALLED - NO AI APP WAS SET UP`.
- A prompt answered No on a first install leaves a choice: keep the install for the AI assistant
  only, or remove what was just installed. A silent install cannot ask and keeps; its first
  result line says so.
- Its screens show real paths; its Copy buttons copy the text with the account's and the PC's
  names masked, and a sentence beside each says that text selected by hand is not masked.
- A kept entry is removed with the app's own control first (Claude desktop's "Remove server",
  Antigravity's Delete), then by written file steps.
- Silent use: `/VERYSILENT` with `/MODE=`, `/PROCESSEVENTS=`, `/CLIENTS=`, `/RESULT=`. A silent run
  shows none of the installer's own three message boxes, with or without `/SUPPRESSMSGBOXES`.
  (Corrected 2026-12-12: this said "no window of the installer's own". Inno Setup's own error
  box, on a real file error during the unpack, is suppressed only by `/SUPPRESSMSGBOXES`: a
  script passes both switches.) The first line of
  the `/RESULT` file is the answer. Started as administrator, Setup and the uninstaller write
  their refusal there and end with exit code 1. Known defect: a silent install that ends
  `NOT FINISHED` can exit with code 0 (ROADMAP).
- It downloads nothing and contacts no server; CI audits that on every run.

**Signed releases** (#87). For a tag on a commit of `main`, after every other job is green, CI
signs the program, the setup and the uninstaller with Microsoft's Artifact Signing (Public Trust)
and checks each signature (valid, publisher as expected, RSA, timestamp). The publisher Windows
shows is the author's own name. CI signs in with GitHub's short-lived token: no password or key
is stored anywhere. Where Smart App Control is on, an unsigned build cannot run at all; the
signed build was accepted there (the second laptop, 2026-12-10 and 2026-12-11).

**CI** (#73, #85, #87, #88, #89). Runs on a pull request, a tag and by hand, not on a push to
`main`; documents alone start no run. New jobs `installer` (13 parts, a network-connection audit
with a positive control, layout at three text sizes) and `installer_release` (the real installer;
the signing mechanics with a throwaway certificate) and, for a tag, `release_signed`. Every job
has a time limit. Lint rules 9 to 13 and an import-table check hold PRIVACY's "never" claims.

**Fixed**
- The service's "history budget" log line printed a heap address, the one pointer any log
  message held (#78). In a log line shown by `--diagnostics`, `0x` and nine or more hex digits
  is masked as well, which also covers lines older versions wrote.

**Not changed:** every tool's inputs and outputs except the one field added; `schema_version` 7.

## v0.12.1 — 2026-12-07 (Phase 12a)

Privacy and small fixes before distribution (ROADMAP Phase 12a), one pull request per item: #65
(item 1), #66 (the name cleanup), #67 (item 2), #68 (item 3), #69 (item 4), #70 (item 5), then the
wrap-up. `schema_version` stays **7**. Summary: `docs/PHASE12A_SUMMARY.md`.

- **This PC's name masked in event text** (item 1; rule A5, DESIGN section 7). In any of its forms
  (NetBIOS, DNS host, fully qualified) and any case, the name becomes `*` where it stands as a
  computer's name: `<PC>\<account>` (so `*\*`, always an account on this PC), "computer <PC>",
  "(<PC>)", the machine account `<PC>$` and `\\<PC>\`. On the owner's PC that is all 179 places in
  30 days (DCOM 10016, User32 1074 and 1073, Search-ProfileNotify, CertEnroll 87), and nothing
  else: no other tool reports the name (survey of 480 calls with every text option on). A word that
  happens to be a PC's name is left alone elsewhere: pretending the PC was named OFFICE, DESKTOP,
  GAMING, HOME, SERVER, WINDOWS or LAPTOP, A5 masks nothing in the same 30 days. Accepted limits:
  the name standing anywhere else; a workgroup or domain name (`WORKGROUP\*$`). `--dump masks`
  counts A5 by place and form, what is left after masking (0) and the lookalikes (unchanged).
- **Fixed: the account mask (A1) masked inside a path** on a PC named like a folder (item 1). On a
  PC named OFFICE, `C:\Program Files\Microsoft Office\root\Office16\EXCEL.EXE` read
  `...\Microsoft Office\*\Office16\EXCEL.EXE`: 195 messages in the owner's 30 days (RestartManager
  10010, MsiInstaller 1040 and 1042, winsrvext 100), each losing the folder that names the program.
  A1 now skips a name whose word, or the word before it, holds a `\` or `/`, or whose account is
  followed by one.
- **No personal names in the repository's files** (between items 1 and 2): two tests and four docs
  held the owner's account name, computer name or personal name; they now use the invented names
  the other tests use (`FAKEPC`, `alice`, `<user>` in paths; the GitHub handle in a byline). New:
  `scripts\privacy-scan.ps1`, a local check run before each push (CONTRIBUTING.md). It reads the
  names from Windows and git when it runs, so no list of names is stored, and reports file names
  and counts only. The history still holds them: going public will use a fresh repository (ROADMAP).
- **Profile folders, SIDs and the PC's name masked in paths and command lines** (item 2; rule P1,
  DESIGN section 7, TOOLS section 3). The event-text masks now also run on `process_detail`'s
  `image_path` and `command_line`, `startup_items`' `name`, `entry`, `executable`, `arguments` and
  `task_path`, `services_overview`'s `executable` and `arguments`, and `wmi_activity`'s
  `sample_operation`, before cleaning and the cut, in the front-end and the service alike.
  `C:\Users\<name>\AppData\...` reads `C:\Users\*\AppData\...`: the program, its folder and its
  version stay (versions and the other facts computed from a path read it whole). On the owner's
  PC, 153 profile folders and one SID; no two values or programs became one; no answer longer.
  Accepted loss: an ssh-style git remote reads `*@*:octo/repo.git`. New developer mode
  `--dump pathmasks`, the oracle.
- **`startup_items`' `entry` input is masked before it is compared** (item 2, C5), so an `entry`
  copied from an answer finds its item. When masking makes several entries read the same, all are
  listed and the new `entry_note` says so (adding a field: no bump).
- **Fixed: a scheduled task's full SID in `startup_items`** (item 2). A task named with the
  user's SID (a OneDrive task) showed it whole in `name`, `entry` and `task_path` since Phase 5
  (v0.5.0), against the standing rule that SIDs are never reported. It now reads as in event
  text.
- **Fixed: A2 masked a folder in Chrome's and Edge's paths** (item 2, found by the oracle):
  `...\User Data\Crashpad` read `...\User Data\*`. A label right after `\`, or after a `/` that
  follows other text, is a folder name.
- **The service's log and the installer's output no longer show who you are** (item 5; L1-L7). In
  `service.log` the allowed user's SID keeps only its RID (`S-1-5-21-*-1001`); it was written whole
  at every service start since Phase 6. Tool inputs written to the logs (`entry`, `name`) and the
  AI client's name get the same masks as answers, before the 64-byte cut; a program's name stays.
  The output of `--install-service`, `--uninstall-service`, `--process-events` and `--etw-access`
  shows a person's account as `*\*`, this PC's name as `*` and SIDs by their RID; Windows' own
  accounts by name. It now says who may connect in words ("Allowed to connect: the account that
  ran this command (...) and Windows itself."), how to check (`whoami /user`), and notes when the
  command ran as an administrator other than the signed-in user. **The fix applies to new lines:**
  logs written by earlier versions are not rewritten.
- **`build-all.ps1` writes `%LOCALAPPDATA%` and `%USERPROFILE%` instead of the expanded paths**
  (item 5), on screen and in `build\build-all.log`: the install step printed the profile folder,
  which holds the account name.
- **`privacy-scan.ps1` also searches new files not yet added** (item 5). It read only tracked
  files, so a test added in item 2 reached main without being searched; it held two invented
  addresses outside the scan's allow-list (GitHub's ssh remote address, a subdomain of `example.org`), now
  `example.com` and `example.org`.
- **`recent_events` reads 30 days at severity error or critical without event ids** (item 4;
  C6 and C7). Windows filters by level as it does by id, so it stays cheap (on the owner's PC 412
  events in 29 groups, 159 ms against 93 ms for 24 hours). `warning` and `info` keep 24 hours unless
  ids or `messages_of` are given, and are still clamped and reported. The ordering is unchanged;
  a new rule (8) in the description and the `diagnose_slow_pc` prompt says that a device that
  failed twice in a month sorts below daily errors, and how to see past the `top_n` cut. The
  read-limit reason now says how to read fewer (`logs`, `event_ids` or a shorter `minutes_back`;
  `providers` is compared after reading). Without the skill, Claude desktop found the NVIDIA
  driver's and the Ethernet adapter's errors of November. No new field: `schema_version` 7.
- **Test fix:** `stdio_e2e` skips a service host that exits between its process list and its
  `process_detail` call (CI run 47681942320 on PR #68, asan; passed on re-run).
- **PRIVACY.md** (item 3): what the program reads, what it never shows or does, the options that
  add sensitive details and that the assistant (not the user) chooses them, every mask with its
  known gaps, what is kept and where, what the service adds and what `--uninstall-service`
  removes, and what to check before sharing output. Written for someone who has never seen the
  project; every "never" is backed by a test, a lint rule or the code (listed in its pull request).
- **A5 after an option label** (item 2): `runas /user:<PC>\alice` and `--account=<PC>\alice` read
  `/user:*\*` and `--account=*\*`.

## v0.12.0 — 2026-12-05 (Phase 12)

Fixes from client testing: five items found by the owner's test questions in Claude desktop, one
pull request each (#59-#62; item 5 was measured only; ROADMAP Phase 12). The server reports
version 0.12.0; `schema_version` is **7** (item 1 changes what a row of `messages_of` means).

- **`recent_events`: past the 30-message cut, with repeats folded** (item 1, #59; `schema_version`
  7). `messages_of` lists pages of up to 50 rows (`max_messages`, default 5) within about 12 000
  characters; identical messages fold into one row with `count` and `first_utc` (`fold`, default
  `true`); `next_cursor` continues below the page's oldest event (an opaque cursor built on the
  event record number, refused when it is not the server's or names another group; a cleared log
  is noticed and reported); `messages_covered` counts the events a page holds. A page ends after
  5 000 events formatted, and every page makes progress. `truncated` is set only by the log's
  20 000-event read limit. Worst answer measured: 11 189 characters. `--dump eventpage`.
- **Uptime and the kind of power-on** (item 2, #60): `system_snapshot`'s `host` gains `running_s`
  (time actually running, from `QueryUnbiasedInterruptTime`), `last_power_on` and
  `last_start_from_off` (`{"utc", "kind"}`: `full_start`, `fast_startup`, `hibernate_resume`,
  `sleep_resume` or `unknown`) from the System log by a fixed rule, null with a `degraded[]` reason
  when the log cannot say. The result is kept between calls until the boot time or the time asleep
  changes (the read costs about 36 ms). The description says why uptime counts through Fast
  Startup and sleep. `--dump boot`.
- **Account names and addresses masked in event text** (item 3, #61): this PC's
  `<name>\<account>`, a labelled `<domain>\<account>` (Windows' well-known domains kept), profile
  folders `\Users\<name>\`, e-mail addresses, IPv4 addresses in an address context (loopback and
  0.0.0.0 kept), IPv6 and hardware addresses, in `sample_message`, `messages` and `--dump events`.
  Accepted limits (DESIGN section 7): this PC's name alone, host names, and an IPv4 address after
  "from" or "to" with no port. `--dump masks` counts the masks over 30 days without printing text.
- **Fixed: message formatting after the 32nd provider in one read** (item 3, #61): the
  publisher-metadata cache closed a cached provider's handle after one use once it was full, so
  later messages of that provider were null. Found by `--dump masks` (19 311 of 30 985 events
  unformatted before, 330 after).
- **No more "?" around dates in event text** (item 4, #62): the direction marks U+200E, U+200F
  and U+061C that Windows puts around the parts of a date are removed from event text before the
  masks, where at least one neighbour is not a letter or digit; a mark inside a word keeps its "?",
  and so does every other invisible character. Process, service and file names are unchanged.
- **A 30-day look at errors without event ids** (item 5): measured, not built. 419 events and 29
  groups in 30 days at error severity, about 50 ms more than a 24-hour read, no new worst case;
  the Ethernet errors of 2026-11-29 rank 20th of 29 groups (`docs/PHASE12_SUMMARY.md`).

## v0.11.0 — 2026-12-04 (Phase 11)

Network test and measure, tier 2 only (latency and loss; tier 3, throughput, is not in this
phase): a routing hint and the first tool that sends traffic, one pull request each (#54, #55;
ROADMAP Phase 11). The server reports version 0.11.0; `schema_version` stays 6 (a new gated
tool and a new `server_info` field).

- **A route to driver facts** (item 0): `recent_events`' description says driver installs appear
  there only as far back as the log reaches, and points to `disk_net_activity`'s
  `driver.installed_utc` for a network adapter's current driver (239 characters added to
  `tools/list`); the `diagnose_slow_pc` prompt gains the matching route. Re-asked in Claude
  desktop: Phase 10's driver question now reaches `disk_net_activity` and cites the install date.
- **`network_latency`, the first tool that sends traffic** (item 1; DESIGN D21): ICMP echo, IPv4,
  from each interface's own address to its default gateway and to one public address the owner
  configures. Absent from `tools/list` and refused as an unknown tool unless the front-end was
  started with `--enable-ping`; `--ping-public IPV4` sets the public target (no default; names,
  0.0.0.0/8, 127.0.0.0/8 and 224.0.0.0/4 and above refused at start). Per interface and target:
  status (`ok` only when every request was answered, `partial_loss`, `no_reply`, `no_gateway`,
  `no_route`), counts, loss and min/median/max ms; never an address. 1-5 requests, at most 4
  interfaces, a 10 s deadline. Sent by the front-end, never the service. `server_info` gains
  `active_tests`. `--dump ping` (developer mode, sends). A lint rule and `imports_check` keep every
  other path from sending, looking up a name or opening a socket.

## v0.10.0 — 2026-12-04 (Phase 10)

Client-found usability: six items and the instance-ID mask, one pull request each (#45-#51;
ROADMAP Phase 10). The server reports version 0.10.0; `schema_version` stays 6 (every change is
a new field, a new input or a defect fix).

- **Which link carries new traffic** (Issue #42): `disk_net_activity`'s interface rows gain
  `default_route` (per IPv4 and IPv6: `preferred`, `tied`, and the combined route + interface
  `metric`; null when the interface has none), and the answer gains `default_route_elsewhere`
  (the alias of an unlisted interface, such as a VPN, that holds the route). On a tie Windows
  itself is asked which interface it uses (`GetBestInterfaceEx`), measured with a packet capture to
  send nothing; no gateway, source or probe address is ever reported.
- **Speed & Duplex** on wired rows (`speed_duplex`): the driver's setting (auto or a forced
  speed) and the fastest speed it offers, from the driver's registry key only, decoded by
  Microsoft's published table. On the owner's PC it showed the 100 Mbit/s link on a 2.5GbE
  adapter is negotiated, not forced (FINDINGS 2l).
- `--dump route`.
- **`history metric=processes`, smaller by default** (Issue #38): the newest 10 rows and the
  largest 5 runs (were 30 entries, up to 8 runs), with new `max_rows` (up to 30) and `max_runs` (up
  to 8); `truncated` only when the 30-entry cap cuts, not at the caller's own limit. On the owner's
  PC the default answer was about 12 000 characters (3 500-3 600 tokens).
- **`find_processes`** (Issue #37): every process running now with one file name, newest first,
  from one snapshot with no window: pid, parent, start time, session, services, memory. Exact name
  (A-Z case-insensitive), at most 40 rows and 20 000 characters, `matches` and `rows_shown`; a note
  when nothing matches. `top_processes`, `process_detail` and `history` point to it, and the
  `diagnose_slow_pc` routing step names it.
- **The next process's command line** (Issue #43): measured with `--dump nextproc` and closed as
  not possible under the permission rules. Every start of `cuepkg.exe` was caught (56 of 56, about
  7.6 % of one core at 100 ms polling), but every read was refused: a process a service starts
  runs under the service's account. No tool added; the dump stays. `process_detail`'s
  `include_command_line` text now says so.
- **Exit-only names in `history`** (Issue #39): a process that was running before the service
  started, and exits, now gets its full name and its parent from the last process snapshot,
  instead of the kernel's 14-character short name (`smartscreen.ex`). When the snapshot does not
  hold it, a 14-character name carries `name_cut: true` (present only then), and `name` matches
  it on those 14 characters.
- **Driver facts** (item 6a): `disk_net_activity`'s interface rows gain `driver`: provider,
  version as text and as four numbers, the driver's date, and `installed_utc`, when it was last
  installed or updated (Windows Update included), from the device's properties; no device opened,
  no WMI. On the owner's PC it showed the Realtek driver unchanged since 2026-08-22 (FINDINGS 2n).
- **Event drill-down** (items 6b, 6c): `recent_events` gains `event_ids` (filtered by Windows), a
  lookback of up to 30 days with `event_ids` or `messages_of` (24 hours otherwise, clamped),
  `messages_of` (one group's own messages, newest first, up to 30 under a 12 000-character
  budget, 1 000 characters each) and `log_reach` (each log's oldest event, so "nothing found" can
  be told from "the log does not reach back that far").
- `--dump driver`; `--dump events` takes `minutes_back` up to 30 days, `max_events`, `messages=0`
  and `event_ids`.
- **Device instance IDs masked** in `recent_events`' messages (`sample_message`, `messages`) and
  `--dump events`: the enumerator and device part stay, the instance part (a USB serial, or an
  adapter's or Bluetooth device's address) becomes `*`, and a standalone 12-hex-digit run in the
  device part (a Bluetooth address) too. No schema change (owner's decision, 2026-12-04).
- **Fixed:** `history`'s event rows reported `parent_pid` 0 when the parent was not known; it is
  now null (0 is the System Idle Process). A defect fix, no `schema_version` change (as in Phase 6).
- **Tests:** `spinner_e2e`'s spinner lives 120 s (a CI race on #47); `pipe-limits.ps1` case 5
  accepts "reply cut off" beside "closed, no reply" (a CI race on #51: either way no complete
  reply arrives).

## v0.9.0 — 2026-12-04 (Phase 9)

Four items, one pull request each (ROADMAP Phase 9). The server reports version 0.9.0.

- **Rule 7, brief processes** (from the Phase 9 scenario, FINDINGS 2k): `top_processes`,
  `process_detail` and the `diagnose_slow_pc` playbook now say that they compare two snapshots,
  so a process that starts and exits between them is never seen, and that process starts and
  exits are a `history metric=processes` question. A client had said "no processes started"
  while `cuepkg.exe` started every 2.15 s.
- **The GPU vendor library stays loaded** (item 3, Issue #31, closed): unloading it when idle was
  measured and gives nothing back. After `nvmlShutdown` and `FreeLibrary` the library and the ten
  modules it brings in stay mapped with the same 21 MiB (COLLECTOR_NOTES 31); no leak over 50
  cycles. D9 records it; the memory thresholds are unchanged. `--dump gpuunload` re-runs the check
  after a driver update (BUILDING.md).

- **Link facts** (item 2), **`schema_version` 6**: `disk_net_activity`'s interface rows gain
  `medium` (wired, wireless, other) and both link speeds, `link_rx_bits_per_s` (renamed from
  `link_bits_per_s`) and `link_tx_bits_per_s`; Wi-Fi's two speeds often differ. Wireless rows gain
  a `wifi` object: state (`connected`, `disconnected`, `radio_off`, ...), the software and hardware
  radio switches, signal quality, RSSI, standard (802.11ax ...), band, channel, centre frequency
  and channel width, from four WLAN queries that need no location permission. **The network name
  and the access point address are never read**; the one query that would give them, and that
  Windows gates behind location consent, is never called. Not connected is a normal state: nulls,
  no `degraded[]` entry. Checked against netsh and Get-NetAdapter on an Intel AX211 at 6 GHz,
  with desktop-app location allowed and denied (no prompt either way).
- **Fixed, a bug since Phase 4:** a disconnected interface reported its last link speed (480
  Mbit/s for Wi-Fi with the radio off). Both speeds and `utilization_pct` are now null when the
  interface is not connected. `utilization_pct` is the larger of receive rate over receive speed
  and send rate over send speed (it used the receive speed for both), in `system_snapshot` too.
- `--dump link` (each call printed before it is made); oracle scripts `compare_link.ps1` and
  `check_link_tool.ps1`, which stop rather than print anything shaped like a hardware address.

- **Program versions** (item 4; FINDINGS 2j, the iCUE case): `file_version`, `file_version_parts`,
  `product_version`, `product_version_parts` and `product_name` from each program file's version
  information, self-reported: always in `process_detail`; with the new `include_versions` in
  `services_overview` (every service, Windows' own included) and `startup_items`. The text is what
  to quote for an advisory, the numbers what to compare, part by part (5.54 > 5.9); 16-bit parts
  wrap (EA's anticheat: text 1.0.12317156.0, parts 1.0.61924.0). No version information: five
  nulls, no `degraded[]` entry. Files are read only on local fixed drives (never a network path,
  mapped drive or removable media) and no code in them runs (tested with a marker DLL). About 62
  tokens a row; checked against .NET and the Properties tab.
- **An application manifest** in `winperf-mcp.exe`: the Windows 10/11 `supportedOS` entry and
  `asInvoker`, nothing else. Without it Windows reported its own files as version 6.2 to this
  program (75 files on the owner's PC). Checked by `manifest_check`; no other figure moved.
- `--dump versions`; `company` and `description` are no longer read from files off local fixed
  drives either.

- **Opt-in command lines** (Issue #4, option (b)): `process_detail` gains `include_command_line`
  (default false), adding `command_line` (cleaned, cut at 1 024 characters with `truncated`) and
  `command_line_chars`. Read with the user's own rights only, in the front-end: such a call never
  runs in the service (`via_service` false), and the service refuses to read one. Programs the
  user runs elevated in their own session are included. The route is
  `NtQueryInformationProcess(ProcessCommandLineInformation)` through
  `PROCESS_QUERY_LIMITED_INFORMATION` alone, never `PROCESS_VM_READ`, confirmed on the owner's PC
  against `Win32_Process` (206 identical unelevated, 373 elevated, none read by WMI that we
  refused). **Never more than Task Manager shows:** the text ends at the first NUL, and nothing
  after it is shown, counted or hashed; for some programs (a 32-bit WMI host) it ends earlier
  than Task Manager's. An empty visible text is null with a reason. Never logged. Worst case
  about 610 tokens more.
- `--dump access`: each process's command-line stage, error, visible length and hash (never the
  text), and `units_pid` to list one named process's raw units; oracle scripts
  `compare_cmdline.ps1`, `cmdline_units.ps1`, `check_cmdline_tool.ps1`.
- Checked in Claude desktop and Antigravity: every command line read was right and the one fake
  secret was not repeated; Claude desktop could not find the pids of idle processes by name (an
  Issue).

## v0.7.1 — 2026-12-03 (Phase 8)

A consolidation release: Issue #29 and `history` schema 5. The trace tools are deferred (ROADMAP).

- **`history` schema 5** (one bump for all three; every tool's envelope says 5):
  - **runs**, by default: three or more processes in the period with the same name and parent
    name, each with exact times from the process-event session and a life of at most 10 s,
    are one entry in `runs` (count, first and last start, median interval, lifetimes, the
    three most common exit codes, the members with other codes, the members that exited
    non-zero) in place of their rows; at most 8, largest first, the rest
    counted (`runs_omitted`, `runs_omitted_processes`). `coalesce: false` lists every
    process. On the owner's PC, `name=cuepkg.exe` goes from 30 rows (about 2 570 tokens) to one
    run (about 135);
  - for `metric=processes`, the period ends at `complete_through_utc` while it is given, so
    the newest bucket's counts can be exact; `after_complete_through` counts the last 5 s;
  - every UTC time comes from the nearest system reading's own clock, so a clock correction
    no longer moves older times;
  - the worst-case size limit for `metric=processes` is 6 100 tokens (6 029 measured).
- **Issue #29:**
  - a clock change just before a sleep no longer takes the sleep's label;
  - the first cross-check after a wake waits one snapshot unless the session has delivered;
  - a process's stop delivered before its start (per-processor buffers) now joins its start
    instead of dropping it, the likely cause of the one unexplained missing start; both
    cases are logged.
- Checked on the PC: sleep and Fast Startup with no loss period after either wake (v0.7.0: 75 s
  and 210 s); Claude desktop and Antigravity on schema 5 (both used runs and asked for the rows
  when they needed them).
- `core/hist_etw.c` split (`hist_etw_index.c`) to stay under the 420-line limit; `history`'s
  process list moved to `core/hist_query_events.c` and `tools/history_events.c`.

## v0.7.0 — 2026-12-03 (Phase 7)

Exact process starts and exits by ETW in the service: the one standing exception to D7
(DESIGN.md D20). `history` schema 4. Issues #29-#33 filed.

- **The process-event session** (`winperf-mcp-procevents`): `Microsoft-Windows-Kernel-Process`
  starts and stops only (keyword 0x10), real time, independent session mode, 384-512 KiB of
  buffers. Allowed by the minimum permission (`TRACELOG_CREATE_REALTIME` on its own GUID).
  Stopped on service stop, shutdown and uninstall, and by name after a crash. About 1.0 us
  of CPU an event under a heavy build.
- **`--process-events on|off`** (elevated, never an MCP tool): the switch, the permission
  and a live reload (control code 200), each change printed with its undo. On by default
  for a new install.
- **`history` schema 4**, `metric=processes`:
  - exact `exited_utc` and `exit_code` from the session;
  - `start_source` and `exit_source`;
  - `process_events` with `complete_through_utc` (only while the session is live),
    `last_cross_check_utc`, `oldest_event_utc`, late and lost counts, and periods with
    cause codes;
  - `counts_exact` per bucket;
  - **`name`**: one process's events, before the newest-30 cut, echoed in `name_filter`;
  - `seen_samples` may be 0, for a process only the session saw.
- **`server_info`**: the session's state from the service's greeting.
- Unknown event versions are never read: they're named once in the log and kept as loss
  periods in the ring.
- Events whose delay spans a sleep or hibernate are counted apart, never as late. The first
  missing start a cross-check finds is named in the log.
- **Tests:** every `history` result the unit test builds is checked against its published
  schema (`history_schema`). `spinner_e2e`'s upper window limit is 3100 ms with one retry,
  and CI warns on each retry.
- **Memory:** our own allocations and every heap in the 10-minute line, and alarms at 24 MiB
  and 48 MiB (with a GPU vendor library loaded).
- **Known limitation:** a sleep can show as a short `sleep` gap and a `clock_changed` gap
  (#29).

## v0.6.0 — 2026-11-30 (Phase 6)

The startup service, the named pipe between it and the front-end, and `history` (thirteen
tools in all). Design: DESIGN.md D14-D19; decisions A1-A10 and B1-B5 in STATUS.md.

The service (part 1, PR #19):

- **`--install-service` / `--uninstall-service`**, run by the owner from an elevated
  terminal, never MCP tools. Every change printed, undone in reverse on failure. Delayed
  automatic start; restart after a crash, twice a day.
- **A cut-down service account (D14):** LocalSystem with only `SeChangeNotifyPrivilege` and
  a write-restricted service SID.
- **The pipe (D15):** a protected access list (SYSTEM, the service, the installing user
  with individual rights, network denied), an explicit Medium label, remote clients
  rejected, the caller's token checked before a byte is parsed; 64 KiB requests, 1 MiB
  replies. The front-end checks that the pipe is the service's (session 0, owner SYSTEM).
- **The proxy:** the stdio front-end sends machine-wide calls to the service when it is the
  same version and build id (D17), and runs them in-process otherwise, with the reason in
  `server_info.data.service`. Per-user reads stay in the front-end. `--no-service`.
- **What the service reveals (D16):** another user's processes are not opened through it.
  DLLs load from System32 only (D19).

History (part 2):

- **`history`** (service only): the last hour, in buckets: system CPU average and peak,
  the top processes by CPU or I/O, memory and commit, or the processes that started and
  exited (with the exact start, and the exit between two snapshots). A bucket without
  readings has `samples: 0` and null figures; `gaps` says why (`sleep`, `late_ticks`,
  `clock_changed`, `service_started`, `wrapped`); no rate is computed across a gap.
- **The sampler:** system totals every second, a process snapshot every 10 s (B1), each
  timed with the thread's cycle counter; the interval lengthens to 15, 20 or 30 s if the
  sampler's own cost would pass 0.1 % of one core (B2). Memory only, allocated at start.
- **`--dump sampler`:** what one sampler tick costs, measured before the ring was built.
- **Limits (DESIGN.md section 4, now in MiB):** the history under 12 MiB, the service under
  24 MiB, and less than 256 KiB an hour of growth after warm-up; the service logs all
  three every 10 minutes.
- The service's call log lines carry the call's arguments, as the front-end's do.

Measured on the owner's PC: the sampler 0.0785 % of one core over 8 h 50 min; the service
8.5-9.4 MiB, +58 KiB an hour; `history` answered "what was the top CPU user three minutes
ago" in Claude desktop and Antigravity; a sleep, a Fast Startup power-on and a restart each
showed as one gap.

Fixed on the way: a suspend notice opened a 1 s gap and the real sleep was labelled
`clock_changed`; a period reaching back before the boot was cut at the boot; the e2e system
check used a 300 ms window, too short for Windows' tick accounting beside a build (now 2 s).

## v0.5.0 — 2026-11-28 (Phase 5)

Four new MCP tools (twelve in all), a prompt, and guidance for the model:

- **`startup_items`.** What starts with Windows or at sign-in, as Task Manager's Startup apps
  lists it: the Run and RunOnce keys (user and machine, 64- and 32-bit), both Startup
  folders (`.lnk` targets read, never resolved), and packaged apps' startup tasks; with
  `include_tasks`, scheduled tasks with a logon or boot trigger (Task Scheduler COM).
  - `enabled` from `StartupApproved` (undocumented) and, for packaged tasks, an observed
    rule on `State` and `ShowNotification`.
  - Each entry: Task Manager's name, the entry, its program, description and company
    (self-reported), whether it is running now, and where a person turns it off.
  - Commands are untrusted text that can hold secrets: only the program by default;
    `include_arguments` opts in, and `entry` lists one entry by its exact name, so a model
    can see one command without the others.
- **`services_overview`.** Automatic services whose program is outside the Windows folder
  by default (`filter`: `auto_other`, `auto`, `running`, `all`), with start type, triggers,
  delayed start, pid, the process's CPU and memory over a window, origin, company, account
  and program. Arguments are opt-in.
- **`drive_health`.** Each physical disk: identity, bus, media, volumes, temperature with its
  thresholds, the NVMe SMART / Health log, and the drive's own failure prediction, with a
  verdict. Devices are opened with no access at all and only `FILE_ANY_ACCESS` requests are
  sent (D13), so SATA SMART attributes are not read. A USB disk's identity is marked
  `identity_from: "usb_bridge"`: it is the enclosure's, not the drive's.
- **`wmi_activity`.** Partial attribution of `WmiPrvSE.exe` load from the WMI-Activity
  log: each running host with its CPU and the providers it loaded, and the programs whose
  WMI calls failed or that hold subscriptions. Quoted values in queries are masked (WQL
  escapes included). The Trace channel is never turned on.
- **Prompt `diagnose_slow_pc`** (`prompts/list`, `prompts/get`, both eras), with an
  optional `symptom`, cleaned, capped at 500 characters and quoted as the user's words.
  Claude desktop shows it under + > Plugins > winperf.
- **Server instructions:** a short playbook (common misreadings, how to answer), at most
  2 048 bytes. Six rules from the slow-PC scenario: all in the prompt; the memory and
  security rules in the instructions; the others in the descriptions of the tools they
  concern (`top_processes`, `process_detail`, `recent_events`, `startup_items`).

Changed (`schema_version` 3):

- **`cpu_core_activity`:** a compact default (`detail=summary`): one line per core class,
  the unparked processors, and at most 6 notable rows, each with why (busiest, busy,
  max_dpc, max_interrupt, throttled, invalid). `detail=full` keeps every row. New fields:
  `logical_count`, `physical_count`, `perf_limit_pct`, `perf_limit_flags`, and `throttled_count`
  per class (`perf_limit_pct` below 99.5).
- **Invalid per-core readings** now say why: "PDH marked % Processor Time invalid on 1 of 24
  processors: 0,19 PDH_CSTATUS_INVALID_DATA (...)" (Issue #14).
- **Logs:** each `tools/call` line now carries the call's arguments (strings cleaned and
  cut at 64 bytes).

Build, tests and tools for testing:

- **Clients run an installed copy** (`install\` in the repository, `%LOCALAPPDATA%\winperf-mcp`
  for the per-user configs), so a running client no longer blocks the build.
  `scripts/build-all.ps1 -Install` builds, tests and installs both.
- **Unit tests:** the four collectors and tools (with the fake), the prompts in both eras,
  where each guidance rule is placed, the instructions' size, the `entry` filter, the WQL
  masking, and the worst-case size of `cpu_core_activity`'s default.
- **Oracles (ORACLE.md):** smartctl 7.5 (`drive_oracle.ps1`), Get-Service and Win32_Service
  for every service (`services_oracle.ps1`, through `--dump services`), Task Manager's
  Startup apps, Get-WinEvent (`wmi_oracle.ps1`), and disk latency at light load against an
  application's own timing (`diskload`, `disk_latency_run.ps1`).
- **New dumps:** `--dump drive`, `--dump wmi`, `--dump startup`, `--dump services`.

Docs:

- **FINDINGS.md (new):** the "my PC is slow" scenario, answered by Claude desktop and
  Antigravity, every claim checked; what else the tools found on the owner's PC.
- **TOOLS.md:** sections 8-11, the prompt and its rules, the compact `cpu_core_activity`.
- **DESIGN.md:** D13 (device handles), the rule for untrusted command text, where guidance
  goes, and the note that per-user reads must run in the user's session under the service.
- **CLIENTS.md:** what each client does with prompts; rule 5 verified in Antigravity.
- **COLLECTOR_NOTES:** sections 13-16; **BUILDING.md:** the installed copy.

## v0.4.0 — 2026-11-28 (Phase 4)

Three new MCP tools (eight in all):

- **`gpu_activity`.** Per adapter: `busiest_engine_pct` (Task Manager's GPU %), each
  engine type's busiest engine, and dedicated and shared memory. Per process: its busiest
  engine and type, and its memory. On NVIDIA, temperature, fan, power and clocks come
  from NVML, behind the new `gpu_vendor.h` interface.
  - NVML is loaded from System32 only. `--gpu-vendor off` disables it, and `vendor` is
    then null.
  - Adapter names come from DXGI, and the PCI location from D3DKMT.
  - A memory figure above the adapter's size is reported as a counter fault.
  - New `--dump gpu`.
- **`cpu_core_activity`.** Each logical processor's busy, user, kernel, DPC and interrupt
  time, C1–C3, `perf_pct` and parking. Each row is labelled with its physical core and
  efficiency class (P- or E-core). There is a summary of the busiest, DPC and interrupt
  cores, and a `GetSystemTimes` cross-check. `driver_attribution` is null until trace
  capture.
- **`disk_net_activity`.** Physical disks (latency, queue, transfers, bytes, busy %); the
  top processes by I/O with their endpoint counts; physical network interfaces only, with
  receive and send rates and link utilization; TCP and UDP endpoint totals, the processes
  with the most endpoints, and up to 50 rows of connections to other machines.
  - Connections show only the remote scope and port, merged by process, state, port and
    scope with a count. `include_addresses` gives one row per connection with its IP
    addresses.
  - Addresses are never resolved to host names.
  - New `--dump disknet`.

Added to the existing tools:

- **`system_snapshot`:** `disks`, `net` (physical interfaces, busiest named), `gpu` (per
  adapter, with the vendor reading) and `top.gpu`.
- **`top_processes`:** `gpu_pct`, `gpu_dedicated_bytes` and `sort_by: "gpu"`.
- **`process_detail`:** `gpu_engines`, `gpu_dedicated_bytes`, `endpoint_count`,
  `endpoints` (at most 20, merged) and `include_addresses`.
- **Schemas:** `captured_at_utc` is now documented as the start of the call, just before
  the window.

Changed, from the Phase 3 review (`schema_version` 2):

- **`degraded[]`:** entries are `{fields: [...], reason}`, merged by reason.
- **`top.*` lists:** each names its value with its unit (`cpu_pct_total`,
  `hottest_thread_pct`, `private_ws_bytes`, `io_bytes_per_s`).
- **`truncated`:** only for server caps. The `top_n` cut is not truncation, and
  `top_processes` adds `exited_count`.
- **Wait reasons:** the complete name table, 0–36.
- **SIDs in event messages:** masked by default; only a fixed, Microsoft-sourced list of
  well-known SIDs is kept. `S-1-5-21-…-<RID>` becomes `S-1-5-21-*-<RID>`, and any other
  long SID becomes `S-1-<authority>-<first>-*`.

Build and tests:

- **Build:** `scripts/build-all.ps1` runs configure, build and ctest for every preset,
  reruns once on LNK1104 / LNK1235, and writes a log. Links go through a Ninja job pool.
- **Cost:** `scripts/cost-run.mjs` measures each tool's `cost_ms` against the budgets.
- **Unit tests:**
  - New tests for GPU counters and the GPU summary, the GPU, per-core and disk/network
    tools, and the GPU columns in `top_processes`.
  - New tests for `system_snapshot`'s device sections and for `process_detail`'s GPU
    engines and endpoints.
  - Every slot is checked to open before the window's first sample.
- **Oracle runs (ORACLE.md):** nvidia-smi at two WebGL loads; Task Manager per process,
  disk under a copy, and network under a download; `--gpu-vendor off`; ten-call cost runs
  idle, under load and elevated.

Docs:

- **TOOLS.md:** sections 1–6 cover the new tools and fields as built.
- **COLLECTOR_NOTES:** sections 10 (GPU), 11 (CPU topology) and 12 (disks, interfaces,
  endpoints).
- **CLIENTS.md:** the Phase 4 scenarios and `--gpu-vendor`.
- **ROADMAP.md:** the "Network test and measure" later phase (an outline).
- **DESIGN.md §7:** the address and host-name rules.

## v0.3.0 — 2026-11-27 (Phase 3)

Four MCP tools, each with JSON Schemas for input and output (`docs/schemas/`, embedded at
build time, portable to single-type schema dialects):

- `system_snapshot`: CPU total, busiest logical processor (`max_core_group`,
  `max_core_number`), DPC / interrupt time, `perf_pct`, context switches; memory, commit,
  standby, hard faults (Page Reads/sec) and pages input; free space on fixed volumes; the
  power plan; top three processes by CPU, busiest thread, memory and I/O; a CPU
  self-check in `degraded[]`. New collectors: volumes (`GetDiskFreeSpaceExW`), power plan
  (`PowerGetActiveScheme`), the system PDH counter set (`src/core/sys_counters.c`).
- `top_processes`: ranking by CPU, `core_peg` (busiest single thread), memory, I/O or
  context switches; optional grouping by image name; services hosted, session,
  foreground and suspended flags, processes that exited in the window. The System Idle
  Process is never ranked.
- `process_detail`: image path, parent chain with pid-reuse check, services, package,
  priority class, affinity, EcoQoS, suspended state, CPU / memory / I/O, the busiest
  threads with state and wait reason; opt-in `include_thread_modules`. Opens the process
  with `PROCESS_QUERY_LIMITED_INFORMATION` only (no memory reads, no escalation); refusals
  are reported per field in `degraded[]`. `--dump access` measures what the limited right
  gives (COLLECTOR_NOTES §7).
- `recent_events`: grouped System/Application/Setup warnings and errors, provider filter,
  cleaned messages.

Shared by all tools:

- Long-lived server state (`src/tools/tool_ctx.h`): PDH queries kept open between calls,
  one arena per slot, 60 s retry after a failure; a collector table so every tool is unit
  tested against a fake.
- Argument rules (`src/tools/args.c`): unknown key, wrong type or null is a tool error;
  out-of-range numbers are clamped and listed in `clamped[]`; an out-of-range pid is
  refused, never clamped.
- One cleaning function for all text from other software (`src/core/text.c`): controls,
  bidirectional overrides, every Unicode 18.0.0 format (Cf) character and the Hangul
  fillers replaced; lengths capped by characters.
- Rates rounded the same way in every tool.

Clients and operations:

- Verified in Claude desktop (legacy protocol) and Antigravity 2.36.0 (modern): both find a
  spinning process from "My PC's fans are loud". Configs, timeouts (about 140 s and 180 s)
  and sequential calling measured and recorded in `docs/CLIENTS.md`.
- `cmake --install` step: clients run a copy outside `build\`, so a running client no
  longer blocks the next build (LNK1168).
- Debug builds only: `--test-slow-ms N` (server_info sleeps N ms) to measure client
  timeouts. Debug logging reports input already waiting after a reply (parallel calls).
- Every log line carries the process id (Claude desktop runs two copies into one file).
- Phases renumbered: new Phase 5 "Slow-PC diagnosis"; service, trace capture and
  extensions are now Phases 6–8.

Fixes and tests: the events oracle treats an empty message as no message; new unit tests
for text cleaning, arguments, the tool context (5 000 reopens), schemas, services, and
each tool; e2e checks of every tool's real output against its schema, unelevated
`degraded[]`, the spinner found by `top_processes`, `process_detail` and
`system_snapshot`, and the test hooks.

## v0.2.0 — 2026-11-27 (Phase 2)

Phase 1 review fixes:

- Modern `_meta`: the protocol version is validated before `clientCapabilities`, so an
  unsupported version always gets `-32022`.
- `wmain` entry point; the command line is converted from UTF-16 to UTF-8, so
  `--log-file` (and every other argument) keeps non-ASCII text. Broken UTF-16 exits 2.
- Method names compared by length and bytes; an embedded `\u0000` can no longer alias a
  real method. A lint rule bans `strcmp` in `src/mcp` and `src/tools`.
- Fuzz harness committed (`tests/fuzz/`): libFuzzer target plus a seeded built-in driver;
  `fuzz_smoke` in ctest, a longer pass on the CI ASan job.
- `docs/PROTOCOL_NOTES.md` §7 names the right file (`server.c`).

Phase 2 (core collectors as a CLI):

- `--dump processes`: two `NtQuerySystemInformation` snapshots, rates keyed by
  pid + create time; window timed with `QueryPerformanceCounter`. Arguments as
  `key=value` or JSON, both parsed into one object (`src/cli/dump_args.c`, tested by
  `dump_args`).
- `docs/ROADMAP.md`: the Phase 2 elevation item is now "same output elevated and
  unelevated"; the `degraded[]` check moved to Phase 3 (`process_detail`).
- Pure delta code (`src/core/proc_delta.c`) separate from the Win32 snapshot, with
  synthetic-snapshot tests.
- `--dump system`: machine-wide CPU (`GetSystemTimes`, pure delta in
  `src/core/sys_delta.c` with tests), memory (`GetPerformanceInfo`,
  `GlobalMemoryStatusEx`), physical cores, uptime.
- Oracle scripts `tests/oracle/compare_processes.ps1` and `compare_system.ps1`: PDH via
  .NET, windows lined up by FILETIME timestamps, PID matching via `ID Process`,
  steady/bursty CPU classification; unattended with exit codes. Dumps now report
  `window_start/end_utc` and `_filetime` (`src/core/timefmt.c`, tested).
- PDH wrapper (`src/core/pdh_set_win.c`, English counter names, per-counter status into
  `degraded[]`) and `--dump cores`: per-core CPU, user/kernel, DPC, interrupt, C-states,
  performance, frequency, parking (`src/core/cpu_cores.c`, tested), with an in-window
  cross-check against `GetSystemTimes`. `--dump system` gains standby, free/zero and
  modified memory from PDH.
- Event log reader and `--dump events`: System/Application/Setup only, grouped by log +
  provider + event id, newest message per group cleaned and cut to 300 characters
  (control and invisible direction characters replaced); provider filter applied after
  reading, so no caller text enters a query (`src/core/eventlog_group.c`, tested;
  `src/core/eventlog_win.c`). Oracle script `tests/oracle/compare_events.ps1`.
- `tests/spinner/spinner.c` and the `spinner_e2e` acceptance test.
- Threads whose tid + create time is shared (the Idle process's threads are all tid 0)
  are no longer matched across snapshots; they are counted in `threads_without_baseline`.
- `docs/ORACLE.md` (tolerances, written before any comparison), `docs/COLLECTOR_NOTES.md`.
- `DESIGN.md` §7: single-threaded sampling windows; stdin is not read during a window.
- `docs/ARCHITECTURE.md` (written by the owner's team) and `docs/ORACLE.md` results.
- Version 0.2.0.

Earlier:

- MIT licence (`LICENSE`).

## v0.1.0 — 2026-11-26 (Phase 1)

- `winperf-mcp.exe`: MCP server on stdio with one stub tool, `server_info`.
- Dual-era protocol: legacy `initialize` handshake (2025-11-25, 2025-06-18, 2025-03-26)
  and stateless 2026-07-28 requests with `server/discover`; shapes in
  `docs/PROTOCOL_NOTES.md`.
- stdio framing with a 1 MiB frame cap; JSON-RPC errors for malformed, oversized and
  partial input; every reply written as one line.
- Request arena allocator; logging to stderr and a rotating log file.
- yyjson 0.13.0 vendored.
- CMake presets `debug`, `asan`, `release` (`/analyze`); MSVC `/W4 /WX /sdl`.
- Tests: unit (core, framing, protocol), source lint, stdio end-to-end (Node).
- GitHub Actions CI on `windows-latest` for all three presets.
- Client configs: workspace-root `.mcp.json` (VS Code agent host) and `.vscode/mcp.json`.
- Docs: `docs/BUILDING.md`, `docs/PROTOCOL_NOTES.md`, `server_info` in `docs/TOOLS.md`,
  `scripts/check-toolchain.ps1`.

## Phase 0 — 2026-11-26

- Design, tool contracts, roadmap and working agreement.
