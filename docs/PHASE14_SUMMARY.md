# winperf-mcp Phase 14 summary

Phase 14 (v0.14.0), as of Dec 15, 2026

## At a glance

Phase 14 made the first public release. The repository is public, a tag's run signs the
installer and leaves a draft release, and the draft was published by hand on 2026-12-15
after a gate on a second laptop with Smart App Control on. A stranger can now download the
installer, check it against `SHA256SUMS.txt` and the publisher's name, install it for an AI
assistant with or without the background service, and remove it again.

`schema_version` stays 7. No tool's output changed shape. One rule of what a tool accepts
changed: an input sent as `null` counts as not given.

0.14.0 was published with one stated known limit, found at the gate: Claude desktop's
request for `recent_events`' `messages_of` is refused, because the Claude desktop on the test
laptop added the schema's default for `logs` to the call. The fix is planned for 0.14.1.
(Corrected with 0.14.1: this page said "Claude desktop's chat sends the default with every
call". It was seen on the laptop's install only, and inferred from the program's log lines;
the Microsoft Store package of the same version sent no defaults. `docs/CLIENTS.md`.)

The order of work: everything that could be built and tested in the private repository
first (pull requests #92 to #109 there); then a written plan, one step at a time,
for what only the owner can do at a keyboard: a new public repository from the tree as one
commit, the environment and its secrets, a release candidate, a first session on the
laptop, the final tag, the gate, publication, and the download as a stranger gets it. Each
pull request was merged only after the design reviewer's answer; one that changed more than
documents only after the owner's three presets and a green CI run whose log was read. A
failed run was never run again: its log was read first.

## What shipped

In the private repository (now archived as `winperf-mcp-private`):

| PR | Change |
| --- | --- |
| #92 | The two tests that fail under load in CI say why; measured, not cured |
| #93 | `history` without the service says why and what to do, one sentence per state of the service |
| #94 | CI's actions pinned by commit; the compiler's environment set by the project's own script |
| #95 | A test switch for the message when unpacking fails after the service was removed |
| #96 | A silent install that does not finish ends with exit code 20 |
| #97 | The script that compares the two installs (`tests\oracle\compare_installs.ps1`): counts only |
| #98 to #100 | A README for someone installing it; the install guide; SECURITY.md and issue forms |
| #101 | `--uninstall-user` tells what it kept on purpose (`KEPT:`) from what it could not remove (`LEFT:`) |
| #102 | The uninstaller's result in a fixed order, what could not be removed first; `NOT ALL REMOVED`; a failing administrator step is `NOT FINISHED` |
| #103 | Screens 2 and 3 say what each install adds and whose programs it sees; screen 2 keeps every sentence at large text |
| #104 to #106 | The skill's zip, the same bytes for the same tree; `SHA256SUMS.txt`, release notes and a dry run; the draft-release job and the `signing` environment; five secrets, not six |
| #107 | The wrap-up of the private part |
| #108 | "Sends nothing" corrected where the one optional network test was not named |
| #109 | A correction to the wrap-up |

In the public repository, `RacerX64/winperf-mcp`, which began as one commit (ebfa7a2):

| PR | Change |
| --- | --- |
| #1 | After the release candidate's session on the laptop: an input sent as `null` counts as not given; four installer texts (screen 1, screen 2's "more of them, not all", the skill's line under NEXT, the uninstaller with an AI app running); the release notes' sentence on the network and the refusal of a stale sentence; the pages |
| #2 | After the gate, documents only: the known limit, two corrected sentences, the measured table's numbers, Edge's two steps |
| #3 | At publication, documents only: the README's top line; what GitHub adds to a release's page |

## The two tags

| Tag | Commit | CI run | What it was for |
| --- | --- | --- | --- |
| `v0.14.0-rc1` | ebfa7a2 | 49281966815 | The first tag in the public repository: everything a tag does, shown once before it mattered. Its draft was deleted after the laptop session; the tag stays |
| `v0.14.0` | 77d1f9d | 49376955895 | The release. Published 2026-12-15T11:51:04Z; marked Latest and Immutable |

The release's files: `winperf-mcp-setup-0.14.0.exe`, 2,854,016 bytes, SHA-256
93ca1e87765b6a75219dae9199c3eaa288d35cf137cc71df6158b8eb3b5d1a8e;
`winperf-diagnostics-skill.zip`, 13,324 bytes, SHA-256
740bb041fd2c2ad797dd81a97e56ce5fdab34de268f42cce5d9485b250fc9dd8; `SHA256SUMS.txt`. The
program's build id is c6b1ac487726285c.

Signing: the job runs in the GitHub environment `signing` and waits for the owner's approval
of each run; administrators may not bypass it. The credential in Azure names the
environment, is created before a signing and deleted after it. Both runs were approved by
the owner with the other jobs green, and Azure accepted the subject at the first try.

Cost: the public repository had four full CI runs (one started by hand before it was made
public, the candidate's tag, pull request #1, the release's tag). Its gross usage stood at
0.31 after the first and at 1.04 after the fourth, and its billed usage stayed at 0.31
throughout. Runs in a public repository are not charged.

## The second laptop

Windows 11 Home, Smart App Control on (enforcing), a standard account, Claude desktop and
Antigravity, an Intel graphics adapter. Files downloaded in the laptop's own browser, so
that they carry Windows' mark of a file from the internet. Notes came back with names
replaced by a script; screenshots never left the laptop.

- **The release candidate's session** (2026-12-14, the plan's B1 to B7, and a short extra
  session). It found: Edge's download warning; an entry left in Claude desktop because the
  app was running, with no reason on the screen; the service starting a few minutes after
  Windows; `recent_events` refusing `messages_of`; three mistakes in the plan's own lines.
  Pull request #1 followed.
- **The gate** (2026-12-14, the plan's B0 to B11 on 0.14.0's own files, 65 steps). It held
  on the download and its checks, both installs, the skill's line in all three of its
  cases, the uninstaller's texts including the new sentence with an app running, an update
  from the candidate to the release (the build id changed for program and service), and
  twelve owed questions in Antigravity. It showed that `messages_of` was still refused.
  The owner read the program's log lines in Claude desktop's log folder on the laptop (not
  the app's request, as this page said until 0.14.1), and the design
  reviewer judged the gate passed with a stated known limit.
- **The download as a stranger gets it** (2026-12-15, signed out, in a private window): the
  checksums agree and the signer is the publisher. Edge still warns and needs "Keep", then
  "Keep anyway"; Chrome says nothing.

## Verification

- **Tests:** 110 in release and debug, 109 under AddressSanitizer (105, 105 and 104 at the
  phase's first pull request). New: `installer_words`, `installer_results`,
  `uninstaller_results`, `skill_zip`, `release_files`.
- **CI:** a tag's run builds, tests, installs and uninstalls both ways, signs, and drafts.
  The log of each of the four full runs in the public repository was read before its
  result was used.
- **The measured table** in the guide (section 11): 21 calls without the service and 21
  with it, on the release's own files. 19 of 21 and 21 of 21 answered; a program that hosts
  Windows services has 10 facts empty without the service and none with it; `csrss` 10 both
  ways; `System` 10 and 6.
- **The skill's zip** was rebuilt from each tag on the owner's PC and had the release's
  SHA-256.

## Known limit in 0.14.0

**In Claude desktop, as it was on 2026-12-14, `recent_events` refuses `messages_of`.** At
the gate, three times of three. The laptop's Claude desktop added four inputs to the call,
at the schema's defaults where the program's log line shows their values; `logs` was among
them, and that it held its default is inferred. `messages_of` did not accept `logs` beside
it. In Phase 12 the same request was answered in Claude desktop on the owner's PC: that PC
has the Microsoft Store package of the same version, which sent no defaults on 2026-12-15,
so the two installs differ; why is not established. (Corrected with 0.14.1; before, this
paragraph said the app's chat sends every default, and that it may have changed since.) The assistant then asks by event
id, which gives a group's count and newest message and not each message. A search of every
input with a default found no second case. The fix is 0.14.1's first item.

## Still not tested on a real PC

- Hand removal of a kept entry, both ways: Antigravity's Delete, and the written file steps
  for Claude desktop. At the gate only one entry was kept and neither route was followed.
- Screen 2's second layout, the box that scrolls: the laptop kept the first layout at both
  text sizes. CI shows the box at 18-point text.
- The advice under a `LEFT:` line for the record or an empty folder; the administrator step
  failing for real; a real failure while unpacking.
- That the `signing` environment refuses a run that is not for a `v*` tag, and that the
  draft job does not run after a refused tag: set, and read from the workflow, not tried.
- What an immutable release refuses: GitHub marks the release Immutable; nothing was tried.
- A PC with Smart App Control off or in evaluation; a third-party antivirus; a display
  language other than English; two people signed in at once.
- The skill's sentence for the first minutes after Windows starts: observed once, and the
  assistant did not say to ask again.

## Found and not changed in 0.14.0

`history` covers another signed-in person's programs; the service decides by session, not
by a program's owner; a silent uninstall keeps no reason for a failed administrator step;
`history`'s message cannot tell "installed, not started yet" from "not installed"; the
assistant gives times in UTC, and no tool reports the PC's offset; the uninstaller says in
words, and does not check, that an AI app is running; in the signing job's log the
program's name reads `***`. Each is in the ROADMAP.

## Slips and how each was closed

- **A fix built on a guess.** Pull request #1 made `null` and empty lists count as not
  given, on the belief that Claude desktop sends them. A reproduction "confirmed" it by
  showing that the code refuses such calls, which was never in doubt. The gate showed the
  same refusals on the fixed build, and the client's own log showed the real request. The
  change stands for what it says; two sentences that named the wrong cause were corrected
  in pull request #2 and, by the owner's hand, in the release's notes.
- **A test that printed a wrong sentence and still passed** (`test_process_detail`). It
  fails now; the other tests were checked for the same shape.
- **A new test quoted installer text that names a path under `docs\`**, and `ci_paths` took
  it for a file the test reads: one build on the owner's PC lost. Script tests the change
  can reach are now run before the owner is asked to build, and each message says which
  were run.
- **The plan for the laptop had wrong lines**, found before and after the first session: an
  option that takes a folder given a file name; an option meant for a rehearsal; a check
  that looked for `via_service` in the one tool that always says false; a restart step that
  did not allow for the delayed start. For the gate, eleven more points were corrected
  before the page was made, the worst of them that the candidate's files were still in
  Downloads under the release's names.
- **"The prompt must not open in `C:\Windows\System32`"** was given as the sign of an
  elevated window. An ordinary window opened from the search box starts there. The state
  script's own line is the sign.
- **Two numbers stated without being measured:** a zip said to be "5 bytes larger" than the
  candidate's (it was 294; the 5 was a different pack in the same log), and a compressed
  length predicted equal to the file's (Windows PowerShell 5.1 adds 5 bytes). The design
  reviewer and the owner each stopped on one.
- **Two hand-typed notes of the first laptop session still held a name after masking.** The
  script replaces account names, not a name a person types. Found on reading; the owner
  corrected the copies before anything was used.
- **The first no-reply address was printed in scientific notation** by `gh api --template`,
  and the account's setting that keeps the e-mail private was off. Both found at the plan's
  SEE, before the first commit of the public repository.
- **The privacy scan reported 20 names in the new folder**, all of them the GitHub owner's:
  it skips that name only when the folder has its `origin`. The remote is now added first.
- **Git could not write objects several times in a row** while a new tree was added on the
  owner's PC. Repeating the command worked; the result was proved by the tree's hash. Cause
  unknown.
- **One read-only git command was run without the no-locks setting** from the assistant's
  side. No lock file was left.

## Lessons

- Before fixing what a client sends, read what it sends, from the client's own log. A
  reproduction that only shows the code doing what the code says proves nothing about the
  cause.
- A release candidate's tag is worth its cost: everything a tag does ran once before the
  release depended on it, and the laptop saw every changed screen before the final files.
- Say what was seen, with its date, not what is "always" so: the same request was answered
  by the same app two weeks earlier.
- A number in a sentence is measured or it is left out.
- What a first session leaves behind (files, notes, a skill in an account) is part of the
  next session's starting state. Read the plan against it before the second session.
- A page of steps for another PC is checked like code, and its "you should see" lines are
  claims that can be wrong.
- Words that are true while a release is tested and untrue on the day it is published do
  not belong in the changelog; the release script now refuses them.

## Open items

- **0.14.1:** `messages_of` beside a default that a client adds, and the bundle: merged on
  2026-12-15; the release candidate and its laptop session are next. STATUS and ROADMAP.
- **Phase 15:** the announcement. **Phase 16:** other AI assistants; the skill for
  Antigravity is a candidate there; the issue for the OpenAI desktop app is still unfiled.
- **Owed and not a release gate:** four of Antigravity's checks that need the owner's PC,
  the iCUE re-ask among them; the issue for the two tests that fail under load, if not yet
  filed. Antigravity without the service failed once on its own model and answered after
  an update of Antigravity; cause not established.
- **On the laptop:** the design reviewer accepted the gate's result on 2026-12-15, so
  `C:\wp-test` and the downloads may be deleted; the screenshots, on the laptop and the
  stick, now that the phase is closed.
- **Yearly:** the identity validation behind the certificate is valid until 2027-12-10.
