# Installing, updating and removing winperf-mcp

This guide is for someone installing winperf-mcp on their own PC. For what the program is and
whether you want it, start at the [README](../README.md). For what it reads and where answers
go, see [PRIVACY.md](../PRIVACY.md).

Contents: [Before you start](#1-before-you-start) |
[Download and check](#2-download-and-check) |
[Smart App Control and SmartScreen](#3-smart-app-control-and-smartscreen) |
[Install](#4-install-the-six-screens) |
[Results that are not a plain INSTALLED](#5-results-that-are-not-a-plain-installed) |
[Connect your AI app, and the skill](#6-connect-your-ai-app) |
[Switch between the two installs](#7-switch-between-the-two-installs) |
[Update](#8-update) | [Uninstall](#9-uninstall) |
[Silent install, for scripts](#10-silent-install-for-scripts) |
[What the two installs can and cannot do](#11-what-the-two-installs-can-and-cannot-do) |
[When something is not as described](#12-when-something-is-not-as-described)

## 1. Before you start

- **Windows 11, 64-bit (x64).** Nothing else has been tested.
- **An AI app that can start a local program** (a "local MCP server"). The installer sets up
  Claude desktop and Antigravity for you; another app can be set up by hand (section 6).
- **Close your AI app completely first**, also from the icons near the clock. A running app
  rewrites its own settings file, and the installer will not change a file an app is writing.

What the installer never does:

- It never runs with administrator rights, and stops if it is started with them. If you choose
  the background service, Windows asks for an administrator once, for that one step, after
  you have seen the complete list of changes.
- It downloads nothing and contacts no server, now or later. Neither does the program,
  unless you switch on its one optional network test.
- It changes no Windows setting and nothing in your antivirus.

## 2. Download and check

The [latest release](../../../releases/latest) has:

- `winperf-mcp-setup-<version>.exe`, the installer;
- `winperf-diagnostics-skill.zip`, an optional skill for your assistant (section 6);
- from 0.14.1: `winperf-mcp-<version>.mcpb`, the same signed program as a bundle for an AI
  app that installs bundles (section 13), and `server.json`, a description of that bundle
  for the MCP Registry, which is nothing to install;
- `SHA256SUMS.txt`, the SHA-256 of each file.

The release's page lists three more things, which GitHub adds by itself: two "Source code"
archives, and a "Release attestation". The attestation is GitHub's own record of the release
(its tag, its commit and its files) in a form that can be verified; GitHub describes it under
[Immutable releases](https://docs.github.com/en/code-security/concepts/supply-chain-security/immutable-releases).
None of the three is in `SHA256SUMS.txt`, and installing needs none of them.

**Check the download.** In PowerShell, in the folder you downloaded to:

```
Get-FileHash .\winperf-mcp-setup-<version>.exe -Algorithm SHA256
```

The long value it prints must be the one beside that file's name in `SHA256SUMS.txt`, in
capitals or not: PowerShell prints capitals, the file has small letters.

**Check the signature.** In File Explorer: right-click the installer, Properties, Digital
Signatures. The author signs as an individual, so the signer is a person's name, not a
company's and not the name of the GitHub account. The notes of each release name the publisher
that Windows should show. The checksum catches a bad download; the name catches another
signer. If the name is different, or there is no signature, do not run the file.

## 3. Smart App Control and SmartScreen

The signed installer runs where Smart App Control is on, and Smart App Control is never turned
off to install this. Do not turn it off, and do not add an exclusion to your antivirus.

**Your browser may warn you at the download.** Microsoft Edge did when this release was
tested, on 2026-12-14: "winperf-mcp-setup-0.14.0.exe isn't commonly downloaded. Make sure you
trust winperf-mcp-setup-0.14.0.exe before you open it". That message is about how few people
have downloaded a new file. It is not a finding about the file; Microsoft describes the check
in [How can SmartScreen help protect me in Microsoft Edge?](https://support.microsoft.com/edge/how-can-smartscreen-help-protect-me-in-microsoft-edge).
If you see it: keep the file through Edge's own menu (the three dots beside the file, "Keep",
then "Keep anyway"), then check the SHA-256 and the signer as section 2 says, and only then
run it. Chrome said nothing about the same file on the same day; another browser, or Edge on
another day, may show something else or nothing.

**Stop and report** if a message says the file is unsafe, malicious or blocked, or if any
window from Smart App Control appears. Do not look for a way round it:
[open an issue](../../../issues) saying what was shown, word for word.

## 4. Install: the six screens

Start the installer normally, by double-clicking it. Not "Run as administrator": started that
way it says "winperf-mcp Setup cannot continue as administrator", changes nothing and ends.

**Screen 1, "winperf-mcp <version>".** What the program is and what the installer does. It
also names the publisher.

**Screen 2, "Which install?"** Two choices. You can change your mind later by running the
installer again.

- **"For my AI assistant only - no administrator rights needed."** In the installer's words:
  "The assistant starts the program when it has a question and the program ends with it. It
  sees what your own account can see. It cannot look back in time. Of programs that belong to
  Windows itself it sees that they run and how busy they are, not their file, version or
  other details."
- **"With the background service - Windows asks for an administrator once."** "Everything
  above, and a small service that runs all the time. It keeps the last hour of measurements
  in memory, so the assistant can answer "what happened ten minutes ago?", and it can read
  more about programs that belong to Windows itself: more of them, not all. Windows protects
  some of its own even from the service. Of another person's programs, when two people are
  signed in, it opens none. Its look back in time covers them like every program: their names
  and how busy they were, and, if you tick the recording option, when each started and
  stopped."

Each choice also has a short line on what it adds to your PC. The complete list is on screen 5
and in the [README](../README.md#the-two-installs); section 11 says what each install can do.

**Screen 3, "The background service"** (only if you chose it). It shows who may use the
service: the person signed in now, and Windows itself; "Nobody else on this PC, and nothing
from the network." If an administrator types their password for you, the service is still set
up for you, not for the administrator.

One option, **"Record when programs start and stop (optional)"**:

- Ticked, the service keeps the file name of every program that starts or stops (for example
  `setup.exe`; never its folder, its command line or a document's name), in memory only, and
  Windows gets one real-time event session and one permission for the service to run it. In
  the installer's words: "That means every program on this PC, including those of another
  person who is signed in at the same time."
- Empty, none of that is kept or added. The cost, in the installer's words: "when the
  assistant looks back in time, it sees programs only at the moments the service takes a
  sample, every 10 to 30 seconds. A program that started and finished between two samples -
  an updater, a script, an installer's helper - will be missing from the answer."

You can switch this later without reinstalling, from an administrator terminal:
`winperf-mcp.exe --process-events on` (or `off`).

**Screen 4, "Tell your AI apps about winperf-mcp".** Each app ticked gets one entry added to
its own settings file, named `winperf`, and nothing else; a backup of the file is made beside
it first. An app is ticked when it can be set up right now; untick it to leave that app alone.
Under each app the screen says why, for example:

- "Not found on this PC."
- "... is running. It rewrites its own settings file, so close it completely (also from the
  icons near the clock), then press Check again."
- "There is already an entry named winperf that this installer did not write. It is left
  exactly as it is."
- "Already set up. Nothing to do."

The same screen tells you about the program's log: each time an AI app starts the program, it
writes a few lines to `logs\frontend.log` in the folder `winperf-mcp` under your account's
`AppData\Local`: when it started, its settings, and the name and options of each question the
assistant asked, never an answer. To turn the log off, add `--no-log-file` after `--stdio` in
the app's entry after installing.

**Screen 5, "What will change".** "NOTHING HAS BEEN CHANGED YET. THIS IS THE COMPLETE LIST."
Every line has its undo. Read it; then press Install.

If you chose the service, Windows now asks for an administrator. Before you answer, look at
the prompt. It should name `winperf-mcp.exe` and, under "Show more details", the copy in your
account's `Programs\winperf-mcp` folder; and it should say "Verified publisher" with the same
name as the installer's own signature. If it says the publisher is unknown, or names any
other program or place, choose No.

**Screen 6, "Result".** The first line says how it ended; a plain `INSTALLED` means everything
you asked for was done. Below it: what was done, a read-only check of the install, what to do
next (when Claude desktop is set up, also where the optional skill is; the installer does not
add it), and three things for later (where the program is, how to remove it, and the commands
for a diagnostics file and for repeating the check).

**[Copy this text]** copies the result with your account's and your PC's names left out. Text
you select and copy yourself is as the screen shows it, names included.

Then close the installer, start your AI app, and ask it something (section 6).

## 5. Results that are not a plain INSTALLED

| The first line | What it means | What to do |
|---|---|---|
| `INSTALLED - NO AI APP WAS SET UP` | the program is installed; no app was ticked or could be set up | set an app up by hand (section 6), or run the installer again with the app closed |
| `INSTALLED - ONE APP'S ENTRY WAS LEFT AS IT IS` | you changed the kind of install and unticked an app whose entry points at the old place; that entry no longer works | run the installer again with the app ticked |
| `INSTALLED - RESTART WINDOWS ONCE` | the service is installed; one of its restrictions comes into force at the next restart | restart Windows once, then repeat the check (the command is on the screen) |
| `INSTALLED, WITH A PROBLEM` | the program is installed, but the installer's own check reported a failure | make a diagnostics file (the command is on the screen) and open an issue |
| `NOT FINISHED - CHOOSE WHAT TO KEEP` | on a first install with the service, Windows' prompt was answered No. Nothing is in Program Files; the program was unpacked for your account only | choose "Keep the install for my AI assistant only" or "Remove what was just installed" |
| `NOT FINISHED` | the service step was refused or failed; the screen says which, and the state of the PC now | run the installer again |
| `REMOVED WHAT WAS JUST INSTALLED` | you chose to remove after a No; the PC is as it was | nothing; run the installer again when you want to |
| "winperf-mcp Setup cannot continue as administrator" | the installer was started with administrator rights | close it and start it normally |

Every `NOT FINISHED` screen has a part headed THE STATE OF THIS PC NOW. It is written to be
true whatever happened: read it before you do anything else.

## 6. Connect your AI app

**Claude desktop and Antigravity** are set up by the installer when they are ticked on screen
4. Close the app completely and start it again; then ask, for example:

> Use winperf to show what is using my PC right now.

**To set one up later, or take the entry out**, from PowerShell (the result screen shows the
program's full path under FOR LATER):

```
winperf-mcp.exe --list-clients
winperf-mcp.exe --register-client claude-desktop
winperf-mcp.exe --register-client antigravity
winperf-mcp.exe --unregister-client claude-desktop
```

`--list-clients` shows where each app's file is and whether it is set up. A registration
makes a backup first, adds one entry, and never removes an entry it did not write.

**Another AI app.** In the app's own settings for local MCP servers, add a server named
`winperf`, with the program's full path as the command and `--stdio` as its one argument. The
installer says of ChatGPT desktop that it "has not been confirmed to work with this program".

**Does it work?** Ask the assistant to call `server_info`. Its answer names the version and,
under `service`, whether the background service is there.

### The skill (optional): better answers in Claude

Each release has `winperf-diagnostics-skill.zip`. The skill tells the assistant which winperf
tools to use for which question, how to read the results and what they cannot show, so that it
measures before it answers. Without it, an assistant sometimes answers a general question
("my internet feels slow") from general knowledge and measures nothing. The installer does not
add the skill; you do, once:

1. In Claude desktop, open Plugins, then Add, then Upload plugin. (The labels as they were
   seen on 2026-12-14; Claude's screens change. Anthropic's own article has the current
   steps: [Use skills in Claude](https://support.claude.com/en/articles/12512180).)
2. Choose the file `winperf-diagnostics-skill.zip` as you downloaded it; do not unpack it.
3. Claude then lists it under "Your plugins" as "Winperf diagnostics" and says to start a new
   session to use it. To stop using it, remove it in the same place.

If your plan or organisation does not allow adding a skill, winperf still works: begin your
question with "Use winperf to ...". The same goes for an AI app that has no skills.

## 7. Switch between the two installs

Run the installer again and make the other choice on screen 2. Screen 5 lists exactly what
changes.

- **Adding the service:** Windows asks for an administrator once. The copy in your account's
  folder is replaced by one copy in Program Files, and your AI apps' entries are moved to it,
  with any options you added.
- **Going back to "For my AI assistant only":** Windows asks once, to remove the service. The
  program that removes it cannot delete its own file while it runs: it renames itself, and
  Windows deletes that one file and its folder at the next restart.

## 8. Update

**There is no update check and no self-update.** The program and the installer contact no
server (the program's one optional network test, if you switch it on, sends a ping and
nothing else), so neither can know that a newer version exists. That is deliberate: it is the same
rule that lets you check what is sent: nothing, or with the test on, pings.

- **To hear of a new version:** on the repository's page on GitHub, choose Watch, then Custom,
  then tick Releases.
- **To update:** close your AI apps, download the newer installer, check it as in section 2,
  and run it over the old install. There is nothing to remove first. Your choice of install,
  your AI apps' entries and any options you added to them are kept. With the service, Windows
  asks for an administrator once, because the service's file is replaced.

## 9. Uninstall

Windows Settings, Apps, Installed apps, winperf-mcp, Uninstall. Start it normally: like the
installer, the uninstaller refuses to run with administrator rights. Close your AI apps
completely first, also from the icons near the clock: a running app rewrites its own settings
file, so its entry cannot be removed.

It shows what it will remove before it removes anything. With the service, Windows asks for an
administrator once.

The result's first line says how it went:

| First line | What it means |
|---|---|
| `REMOVED` | nothing of the program is left |
| `REMOVED, WITH n THING(S) FOR YOU TO KNOW` | everything that should go is gone; the result lists what was kept on purpose, or the one file that goes at the next restart |
| `NOT ALL REMOVED - n THING(S) COULD NOT BE REMOVED` | something that should have gone is still there; it comes first in the result, with what to do. The uninstaller itself is gone |
| `NOT FINISHED` | the service was not removed, and the uninstaller is still there so that you can run it again |

Under the first line the result has up to three parts, always in this order, each left out
when it is empty. **Read it to its end.**

| A part of the result, and what is in it | What it means | What to do |
|---|---|---|
| **`COULD NOT BE REMOVED`** | | |
| `ONE FILE COULD NOT BE REMOVED` | the service is gone, but Windows could not be asked to delete its program; the folder in Program Files is still there | delete that folder yourself, as administrator |
| a line beginning `LEFT:` | something in your account could not be removed; the line says what, with Windows' error number where there is one | the sentence under the line says what to do. For an AI app's entry it is usually that the app was running. For a log it is usually an AI app that still has the file open: close your AI apps, then delete the folder the sentence names |
| **`KEPT ON PURPOSE`** | | |
| `KEPT: AN ENTRY THAT IS YOURS` | by design: an AI app's entry named `winperf` whose command you pointed at something else was not touched | remove it yourself if you want: the app's own control first (Claude desktop offers "Remove server"; Antigravity has Delete in its list of MCP servers), else the file steps the result gives |
| `KEPT: its data folder ..., which holds n item(s) this program did not create` | by design: a file that is not this program's is in its folder, so the folder was left alone | what is in it is yours; delete the folder the result names if you do not want it |
| **`ONE FILE REMAINS UNTIL WINDOWS NEXT RESTARTS`** | by design, with the service: the program that removed the service renamed itself, and Windows deletes it and its folder at the next restart | restart when it suits you |

`NOT FINISHED` has two causes, and the result says which: Windows' prompt was answered No, or
the administrator step ended with an error and the service is still installed. In both, what
belongs to your account was removed, and the service and the uninstaller are still there: run
Uninstall again.

What is never removed, because it is not this program's: Windows' own System log, which
records that a service was installed, started and stopped, as it does for every service; and
your AI apps' own logs.

## 10. Silent install, for scripts

```
winperf-mcp-setup-<version>.exe /VERYSILENT /SUPPRESSMSGBOXES /MODE=frontend /CLIENTS=claude-desktop /RESULT=C:\some\folder\result.txt
```

- **Pass both `/VERYSILENT` and `/SUPPRESSMSGBOXES`.** With the first alone, none of the
  installer's own windows appears, but on a real file error the installer's engine (Inno
  Setup) can still show its own error box and wait for a click.
- `/MODE=frontend` or `/MODE=service`. A silent install with the service still shows Windows'
  administrator prompt. If that prompt is answered No on a first install, a silent install
  cannot ask what to keep: it keeps the install for the AI assistant only, and says so.
- `/PROCESSEVENTS=on` or `off` (with the service).
- `/CLIENTS=` a comma list of `claude-desktop` and `antigravity`, or `none`. A silent install
  edits only the apps named here; nothing is ticked for it.
- `/RESULT=` a file that receives the text of the last screen, and `/LOG=` for Setup's own log.
- Do not start it elevated: it refuses.

**The first line of the `/RESULT` file is the answer.** The exit code summarises it, in a
silent run only:

| Exit code | Meaning |
|---|---|
| 0 | a finished result: `INSTALLED`, `INSTALLED - NO AI APP WAS SET UP`, `INSTALLED - ONE APP'S ENTRY WAS LEFT AS IT IS`, or `INSTALLED - RESTART WINDOWS ONCE` |
| 20 | every other result where Setup ran to its end: any `NOT FINISHED`, `INSTALLED, WITH A PROBLEM`, `REMOVED WHAT WAS JUST INSTALLED` |
| 1 | started with administrator rights: refused, nothing changed |
| any other non-zero | Setup stopped before its end with a code of its own (for example 7: it could not go on before unpacking) |

Treat any non-zero code, also one not listed here, as "did not end as asked", and read the
first line. In a run with windows the exit code is not a result: the screen and the `/RESULT`
file are.

**The uninstaller** is `unins000.exe` in `Programs\winperf-mcp` under your account's
`AppData\Local`, and takes `/VERYSILENT /SUPPRESSMSGBOXES`, `/RESULT=` and `/LOG=`. It starts a
copy of itself to do the work, so wait for the `/RESULT` file, which is written last, not for
the program you started. Its exit code is 1 for `NOT FINISHED` and for a refusal, and 0
whenever it ran to its end. **So the exit code does not tell a clean removal from one with
something left: the first line does.** `NOT ALL REMOVED` ends with 0.

## 11. What the two installs can and cannot do

Each row is measured: a script kept in the repository (`tests\oracle\compare_installs.ps1`)
calls every tool once in each state and counts, for every field of every answer, how often it
held a value and how often it was empty. It writes counts only. The numbers below are taken
from the release's own files on a test PC; a row that cannot be measured says "by design".

**The numbers below are from 0.14.0's own files, on a test laptop on 2026-12-14** (Windows
11 Home, a standard account): 21 calls without the service, then the same 21 with the
service and "Record when programs start and stop" ticked, 42 minutes later. A PC is never
doing the same thing twice, so a difference of a row or two in a long list can be the
moment and not the install; where that is so, the table says it.

| | For my AI assistant only | With the background service | How it is measured |
|---|---|---|---|
| Which tools answer | all but `history`: 19 of 21 calls answered, the two `history` calls did not | all: 21 of 21 | one call each, three for `system_snapshot`, six for the four kinds of program below |
| Where an answer is produced | the program, with your account's rights | the service, except `server_info`, `startup_items` and anything asked for with your own rights (command lines, service arguments) | each answer says so (`via_service`) |
| The last hour (`history`) | no | yes | the call |
| Exactly which programs started and stopped | no | only with "Record when programs start and stop": answered, with it ticked | the call. Measured in two states; the service without the recording was not measured on that day |
| Facts about programs that belong to Windows itself (path, version, priority and more) | fewer. A program that hosts Windows services: 10 facts empty. `csrss`: 10 empty. `System`: 10 empty. The program's own process: none | more, not all: Windows protects some of its own programs from the service too. The service host: none empty. `csrss`: 10 empty, as without. `System`: 6 empty (it has no program file) | how many of a fixed set of facts are empty, for four kinds of program |
| Services whose configuration can be read | fewer: 1 service refused | more: none refused | the count the tool itself reports |
| Everything else: processor, memory, graphics card, disk, network, events, drives, startup items | the same | the same | no field that is empty in one state only, in `system_snapshot`, `top_processes`, `cpu_core_activity`, `gpu_activity`, `disk_net_activity`, `drive_health` and `startup_items`. Three small differences are under the table |
| Another person's programs when two people are signed in | listed by name, with processor use, memory and threads, as Windows lets any account see; nothing that needs a program opened | the same for the present moment: the service opens none of them. The last hour (`history`) covers them like every program: names and how busy they were, and with "Record when programs start and stop" when each started and stopped and how it ended | by design; `history` leaving them out is the first candidate after this release |
| Needs an administrator | no | once, at install | the installer |
| Runs when no AI app is open | no | yes, from a few minutes after Windows starts: stopped straight after a restart, running a few minutes later | Windows' own list of services after a restart |
| Time for a first answer after starting | 156 ms, then 15 and 15 | 31 ms, 31 and 31 | `system_snapshot`'s own cost figure, three calls |

**Three small differences that may be the moment and not the install.** `wmi_activity`
named the program behind 7 of 10 of WMI's clients with the service and 6 of 10 without.
`services_overview` showed a company for 19 of 200 services with the service and 17 without.
`recent_events` found no group in the first run and 10 in the second: it looks at the last
30 minutes unless asked otherwise, and the second run followed a restart.

**0.14.1's own files gave the same picture** (the same laptop, 2026-12-16 and 17; the table
above stays as measured on 0.14.0's files). One row is new: `server_info` has a field that
says whether Windows has the service registered; it holds a value when the service does not
answer, and is empty while it runs.

**After Windows starts, the service starts a few minutes later.** Until then `history`
answers that the service "is installed and not running now", and to ask again in a few
minutes (0.14.0 answered "not installed or not started" here); afterwards it covers only the
time since the service started, and says so.

## 12. When something is not as described

**The assistant answers without measuring.** Begin the question with "Use winperf to ...", or
add the skill (section 6).

**The assistant says `history` is not available.** The message says why and what to do. The
common one: "history needs the background service, which is not installed or not started on
this PC. Run the winperf-mcp installer and choose "With the background service". The other
tools work without it." That is not a fault: it is the install you chose.

With the service installed, the first few minutes after Windows starts give another one:
"history needs the background service. It is installed and not running now. Windows starts
it a few minutes after the PC starts: ask again in a few minutes. If it is still not running
then, restart Windows; or run the winperf-mcp installer again and choose "With the
background service", which starts it (Windows asks for an administrator's approval once)."
And when Windows reports the service starting or running and it does not answer yet, the
message says so, and to ask again in a few minutes. (0.14.0 gave the first sentence in all
three cases.)

**"Use winperf" finds no such tool.** The app was not set up, or was running while the
installer ran. Close it completely, run `winperf-mcp.exe --list-clients`, and register it
(section 6).

**To check the install**, read-only, changing nothing:

```
winperf-mcp.exe --verify-install
```

Each line begins `ok` or `FAIL` and says what was looked at.

**To report a problem**, make a diagnostics file. The result screen shows the exact command;
it is `winperf-mcp.exe --diagnostics` followed by a new file's name. The file is made to be
attached to a report: versions, the state of the install and the end of the logs, with names,
folders and addresses left out. Nothing is sent: you read the file, then attach it to an
[issue](../../../issues). Issues are public: take out anything you do not want public, from
the file, from your question and from the answer you quote.

**A security problem** is not reported in an issue: see [SECURITY.md](../SECURITY.md).

## 13. The bundle

From 0.14.1 a release also holds `winperf-mcp-<version>.mcpb`. It is the same signed program
as the installer installs, packed as a bundle for an AI app that installs bundles. Beside
the program it holds one small file that names it and lists its tools.

**Everything in this section was seen on one install of one app:** Claude desktop from
Claude's own installer, on a test laptop with Windows 11 Home and Smart App Control on, on
2026-12-16 and 17. The app updated itself in those days; the published bundle was installed
on its version 19.39161.0 on 2026-12-17. Another app, or another version of this one, may
differ.

**What a bundle lacks.** It never uses the background service, also when one is installed on
the PC: so no `history`, which the assistant is told in a sentence when it asks. It has no
network test. It keeps no log file and no data folder. Every other tool works as in the
install "For my AI assistant only". If you want the past hour, use the installer and choose
"With the background service".

**Check the file first**, as for the installer (section 2): its SHA-256 must be the one
beside its name in `SHA256SUMS.txt`.

```
Get-FileHash .\winperf-mcp-<version>.mcpb -Algorithm SHA256
```

**Install it.** Two ways worked:

- In Claude desktop: Settings, Desktop app, "Manage" beside Extensions; drag the file onto
  that page.
- On the same page, through its Advanced settings, choosing the file.

A double-click on the file did not install it: Windows asked which app should open it.

Claude desktop then shows the bundle's name and version, a one-line description under the
name, the list of its tools, and a warning:
"Installing will grant this extension access to everything on your computer. Any developer
information shown has not been verified by Anthropic. Ensure you trust the source of this
extension before installation." That is the app's own text, shown for every extension; it is
not a finding about this one. The program in the bundle only reads, as the installed one
does (PRIVACY.md). After a second question, "Do you want to install winperf-mcp?", the
extension was listed as enabled and running; the app did not ask to be restarted.

**What was checked on the laptop.** The program inside the installed bundle had the SHA-256
of the signed program that the same release's installer installs, and a valid signature with
the publisher's name: it is the same file.

**Remove it.** On the extension's page: Uninstall. Afterwards no file of winperf-mcp was
found under Claude desktop's folder, and there is no log or data folder to remove.

**Update it.** Uninstall the old one on the extension's page, then install the new file.
Dragging a second file of the same name and version onto the page opened the page of the
extension already installed, and installed nothing (2026-12-17). What the app does with a
file of a higher version is not known yet.

**A bundle and an install at once.** The installer does not notice a bundle, and a bundle
does not notice an install. With both, Claude desktop listed two servers, "winperf-mcp" (the
bundle) and "winperf" (the installer's), without any message, and the assistant went to the
installed one first. Keep one. For history: the installer with
"With the background service", and remove the bundle.
