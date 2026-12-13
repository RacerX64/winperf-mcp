# winperf-mcp Phase 13 summary

Phase 13 (v0.13.0), as of Dec 11, 2026

## At a glance

Phase 13 made the program installable by someone who is not its author: the program's own
set-up commands, an installer that only shows, asks and runs them, a signed release made by
CI, and three runs on a second laptop that had never had the build tools. It shipped as
v0.13.0 on 2026-12-11. The repository is still private: 0.13.0 is for the owner's own
testing, and the first public release is Phase 14.

`schema_version` stays 7. One field was added to a tool's output
(`server_info`'s `service.token_write_restricted`); nothing changed its meaning and nothing
was removed. Two defaults of the service changed (who may use it, and process events off).

The order of work was: research, then decisions in batches with a recommendation for each,
one pull request per item, the MSVC build on the owner's PC before every push, CI green
before every merge and its log read before the merge, and the second laptop as the test no
runner can give.

The fixed rules held throughout: the installer downloads nothing and contacts no server; every
change is listed before it is made and has an undo; nothing weakens antivirus or a Windows
security setting; a client's configuration is edited only when asked, and an entry the program
did not write is never removed; no signing key or credential is in the repository, a log, a
batch file or a conversation.

## What shipped

| PR | Change |
| --- | --- |
| #73 | CI runs on a pull request, a tag and by hand, not on a push to main; documents alone start no run; lint rules 9 to 12 and the import-table check for PRIVACY's "never" claims |
| #74 | Research: installer technologies, where each client keeps its servers, the `.mcpb` bundle, Microsoft's signing service, what unsigned and signed builds meet (DISTRIBUTION_NOTES) |
| #75 | The service allows the person signed in to the session, not whoever typed the password; process events off unless asked (D15, D20) |
| #76 | An editor for a client's JSON configuration: one entry, every other byte kept, checked by a second reader, fuzzed |
| #77 | `--register-client`, `--unregister-client`, `--list-clients` (D22): backup compared, temporary file, rename, read back; only an entry the program's own record names is removed |
| #78 | `--diagnostics FILE` (D23): one text file for a bug report, built by allow-list, masked, never an MCP tool |
| #79 | A registration names the installed copy, never the copy running the command |
| #80 | The front-end's own log file (D24): 256 KiB, one older file, the user's account only; `--no-log-file` |
| #81 | `--verify-install` (reads only), `--uninstall-user`; a service registered elsewhere is refused |
| #82 | `--uninstall-service` from the installed copy: the file renames itself and Windows deletes it at the next restart |
| #83 | An entry stays the program's own while its command starts the program: options the person added go with it; KEPT only when the command was pointed elsewhere |
| #84 | The service reports whether its token is write-restricted (`server_info`, `--verify-install`, the diagnostics file); `--start`, `--wait-on-error` |
| #85 | The installer (D25): an Inno Setup 6.7.4 shell around those commands, never elevated; CI jobs `installer` and `installer_release` |
| #86 | The `.mcpb` bundle test on the owner's PC, recorded; nothing shipped |
| #87 | Signing in CI, for a tag only: Azure Artifact Signing through GitHub's own token, no stored secret key; a self-test with a throwaway certificate on every run |
| #88 | Fixes from the laptop's first signed run: window sizes, cut-off text, apps ticked by default, the choice after a prompt answered No, an empty settings file, real paths with masked copies |
| #89 | After the re-run: a silent run shows no window; a sentence beside each Copy button; Antigravity's own Delete named first; the uninstaller's Copy button checked in CI |

## The set-up commands (#75 to #84)

The installer was built last. First the program learned to do every step itself, each tested
on its own:

- **Who may use the service.** A standard user's prompt answered with an administrator's
  password used to allow the administrator, so the person's own AI app was refused. Now the
  person signed in to the session is allowed. Confirmed on the laptop with a real standard
  account: "the one account allowed to use the service is the account signed in now: True".
- **Another program's file.** A client's configuration can hold other servers' keys. The
  editor changes one entry and no other byte, refuses anything it does not fully understand
  (a comment, a duplicate key, a link, a file over 1 MiB), and nothing read from the file is
  printed, logged or recorded. CI plants a made-up secret and searches every output for it.
- **Whose entry.** Only an entry the program's own record names, whose command still starts
  the installed copy, is moved or removed. Any other entry named winperf is left and reported.
- **One copy.** With the service there is one copy of the program, in Program Files, and the
  AI apps' entries name it; without, one copy in the user's folder. Switching either way
  moves the entry in one write.
- **Uninstall leaves nothing**, with two stated exceptions: one renamed file in Program Files
  until the next restart (confirmed gone after a restart on the laptop), and a settings file
  that was completely empty comes back as `{}`.
- **A bug report.** `--diagnostics` writes a file that is safe to read and attach: names,
  folders, addresses and anything a caller supplied are out; the log section shows only
  messages on a list, and a test fails when a new log message is not on it.

## The installer (#85, #88, #89)

- It is a shell: it unpacks one file and runs the program's commands. It never runs as
  administrator and refuses if started that way; the one elevated step is the program's own
  `--install-service --start` or `--uninstall-service`, through Windows' prompt.
- Six screens: what it is, the choice (AI assistant only, or with the background service),
  the service's options, the AI apps, the complete list of changes with each undo, the result
  with a read-only check.
- CI installs, verifies and uninstalls both ways, switches both ways, upgrades over an older
  build, injects a No at the prompt and two failures, and audits that nothing made or
  attempted a network connection (with a positive control). 13 parts.
- What the laptop found that CI could not, all fixed in #88: the uninstaller's windows were
  scaled twice and were larger than a 150% screen; fixed text heights cut text off; an app
  left unticked by default was silently not set up, and the result still read INSTALLED; a
  prompt answered No on a first install left a half install with no way on; a freshly
  installed Antigravity has a 0-byte settings file, which was refused as invalid JSON.
- What #89 added after the re-run: the installer's three message boxes could appear in a
  silent run unless `/SUPPRESSMSGBOXES` was given, so a script could have waited on one; now
  no window of the installer's own appears in a silent run, and a refusal ends with exit code
  1, for Setup and the uninstaller alike.

## Signing (#87)

- Microsoft's Artifact Signing, Public Trust, with the owner's validated identity as an
  individual. The publisher Windows shows is the owner's own name; the certificate carries a
  name, city, state and country and no street address.
- CI signs only for a tag, only on a commit of main, only the program that the same run built
  and tested (same SHA-256), and only after every other job is green. It signs in with
  GitHub's short-lived token: there is no password or key to store. One federated credential
  per exact tag, deleted after the tag has signed.
- Every file a person or an AI app runs is signed: the program, the setup, the uninstaller.
  Each signature is checked: valid, publisher as expected, RSA (Smart App Control does not
  accept ECC), timestamp present.
- Two tags signed: `v0.13.0-rc1` (run 48619464389) and `v0.13.0-rc2` (run 48801719745).

## The second laptop

Windows 11 Home, Microsoft Defender, Smart App Control on (enforcing), 3840x2160 at 150%, a
standard account made for the test, Claude desktop and Antigravity.

| Run | Build | Result |
| --- | --- | --- |
| 1, 2026-12-10 | unsigned | Stopped at the first double-click: "Smart App Control blocked an app that may be unsafe", with no way past. Signing came back into Phase 13 because of it |
| 2, 2026-12-10 | signed rc1 | The full plan. Smart App Control let it start; no SmartScreen or browser warning. Front-end install, the service from a standard account, a real prompt answered No, the same install again, switching both ways, uninstall, restart: all worked. Five things were rough (the list under "The installer") |
| 3, 2026-12-11 | signed rc2 | Only what changed: all eight items passed (`build\p13-laptop-rc2-result.md`) |

Smart App Control was never turned off, and no other PC was used to get round the block.

## Verification

| Check | Result |
| --- | --- |
| MSVC `/W4 /WX /sdl /analyze`, release / debug / asan | all passed before each push with program source in it (105 / 105 / 104 at the end) |
| The editor | each layout, each refusal, a failure injected at each step; fuzzed; add then remove gives back the original bytes |
| A planted secret | in a client's file, a tool's data and logged arguments: in no output and not in the diagnostics file |
| The installer, CI | 13 parts; layout at three text sizes, Setup's pages and the uninstaller's window; the copied text masked, both Copy buttons; no network connection by the compiler, setup or uninstaller |
| A silent run | ends by itself in every state CI can reach, with the result in the `/RESULT` file |
| Signing | the self-test on every run shows each refusal: invalid signature, another publisher, an ECC key, a missing timestamp, a commit off main |
| A real PC | three laptop runs, above |
| CI | green before each merge; the log read before each merge |

## Still not tested on a real PC

Each of these is part of the Phase 14 gate, the full laptop plan before the first public
release (ROADMAP):

- hand-removal of a kept entry by the written file steps (Claude desktop offered its own
  "Remove server" both times);
- the uninstaller's [Copy this text] (the result was copied with Ctrl+C; CI checks the button);
- Antigravity's Delete on an entry whose command was changed;
- a first install with the service on the final build (it passed with rc1; that code is
  unchanged);
- SmartScreen's words (it has not appeared);
- a PC with Smart App Control off or in evaluation;
- the message when unpacking fails after the service was removed (it has the same silent-run
  guard as the other two message boxes and has never been made to appear).

Also not tested: the OpenAI desktop app (it did not connect in the owner's test of
2026-12-07, so the installer does not edit it); an upgrade from a signed release to a newer
signed release; anything on a PC with a third-party antivirus.

## Known defects carried forward

- **A silent install that ends NOT FINISHED can exit with code 0.** The first line of the
  `/RESULT` file is the answer. To fix before any route where another program judges the
  install by its exit code (winget, a managed deployment). ROADMAP.
- **`history` without the service** answers with a message that names a developer document.
  Rewording is decided for Phase 14.
- **Two tests fail under load in CI**: `logfile_win` drops lines when its cap is small (twice),
  and `stdio_e2e`'s `--dump cores` did not end once. Both passed on the next run of the same
  code. The issue proposes making each say why before anything is changed.

## Not to build next, and why

- **A second install route now (MSI, MSIX, winget, a bundle as well as the installer):** one
  route is tested end to end on a real PC; each further one needs the same. winget also needs
  the exit-code defect fixed and a public repository.
- **An update check or self-update:** the installer and the program contact no server. A
  tester runs a newer installer over the old one, which is tested.
- **Turning Smart App Control off, or instructions for it, or any exclusion:** a fixed rule.
  The signed build runs where it is on.
- **Editing the OpenAI app's configuration:** it has not been shown to connect.
- **Masking what the screens show:** it is the person's own PC, and a real path is one they
  can open. The Copy buttons mask, and a sentence says what Ctrl+C does.
- **Ending Setup with a Windows call to force an exit code:** it skips Setup's own clean-up.
  Decide it with the route that needs the code.
- **Setup undoing its own three changes itself when "Remove" is pressed:** the uninstaller
  already does it and is tested; a second implementation would have to be kept right.
- **Reading or editing Windows' restart list to remove the leftover file sooner:** the program
  never touches it; one restart removes the file.
- **Retrying a failed test in CI:** a real loss of log lines would be hidden.
- **A switch to make the third message box appear, now:** proposed for Phase 14, with the gate.
- **A GitHub environment approval for signing, now:** it belongs with the public repository,
  where the trust is set up again anyway.

## Slips and how each was closed

- **#81 merged before its evidence was written down.** From then on evidence went into
  `build\p13-evidence.md` as it arrived.
- **The uninstaller's windows were sized with a scaled size that Inno Setup scales again.**
  Fixed; a CI lint refuses a scaled size in that call.
- **Text heights were fixed numbers.** Each text now takes the height its words need, and CI
  checks every page at three text sizes.
- **The empty-file change wrote `{}` over the bytes it had read**, and the backup is compared
  with those bytes. CI's installer test caught it; the unit test had not, because its stand-in
  backup compared nothing. The stand-in now compares.
- **A test-only switch made a silent setup wait for a click**, and no job had a time limit:
  one run took 5 h 48 min, about 350 job-minutes, and left no log. Every job now has a limit,
  and each setup the test starts gets five minutes, after which it is shown and stopped.
- **"Remove what was just installed" waited for the wrong program.** `unins000.exe` starts a
  copy of itself and ends. Setup now waits for the uninstaller's result file.
- **A comment line that began with a square bracket** stopped the compiler. Linted.
- **The re-run plan had two mistakes** (a file the state script never lists; a button the
  first uninstall window does not have). The owner reported both as discrepancies.
- **Git commands run from the assistant's side left lock files in the repository, and one
  `git stash` should not have been run at all.** The owner cleaned up; only lock-free,
  read-only git is used from there now.
- **A secret was first entered with a line break at its end**; the shape check stopped the
  signing job before any sign-in, and named the secret without printing it.

## Lessons

- An installer's script is compiled for the first time by CI. Expect several runs, and put a
  time limit on every job before the first hang, not after.
- A silent run must be tested with the fewest switches a script might pass, not the set the
  tests happen to use.
- A stand-in in a test must do what the real thing does, or the test proves less than it says.
- A test switch must act where a person acts.
- Wait for the result, not for the process that was started.
- A display at 150% and a standard account are found on a real PC, not on a runner; the
  second laptop paid for itself three times.
- Where Smart App Control is on, an unsigned build is not a rough experience: it is none.
- What a person copies is what the screen shows. If the screen shows names, say so beside the
  button.
- A test plan is a document that can be wrong: check each "you should see" against what the
  script really prints.

## Open items

- The Phase 14 gate (the list above) and the first public release: a fresh public repository
  from the cleaned tree, the trust in Azure set up again for it, a GitHub environment with the
  owner's approval before each signing run.
- The skill (`skills\winperf-diagnostics\SKILL.md`, the design reviewer's) was updated by its
  owner in the wrap-up pull request: it reads `server_info` first and does not call `history`
  when the service is not running, falls back when process events are off, and gives "run the
  installer again" as the user's step. It is untested on an install without the service until
  the Phase 14 laptop run. The lines Phase 13 made wrong are listed in STATUS.md.
- The identity validation behind the certificate is valid until 2027-12-10 and must be renewed.
- Antigravity's checks of Phases 10 to 12a and the iCUE re-ask are still owed (CLIENTS.md).

## Corrections made after this summary was written

- **2026-12-12 (Phase 14).** "No window of the installer's own appears in a silent run" (under
  "The installer", and "a silent run shows no window" in the table's row for #89) is true of
  the installer's own three message boxes and of its questions, which is what #89 changed and
  CI checks. It is not true of Inno Setup's own error box: on a real file error during the
  unpack, that box appears in a silent run unless `/SUPPRESSMSGBOXES` was given (Inno Setup's
  help, "Setup Command Line Parameters"). A script passes `/VERYSILENT /SUPPRESSMSGBOXES`.
  Found while writing the test switch for the third message box; never seen to happen. The
  text above is left as it was written.
