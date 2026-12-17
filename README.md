# winperf-mcp

**Let your AI assistant measure your Windows PC instead of guessing.** winperf-mcp is a small
program that an AI assistant such as Claude starts on your own PC. When you ask "why is my PC
slow?", the assistant can look: what is using the processor, the memory, the disk and the
network right now, what Windows has logged, what starts with Windows, and what changed. The
tools only read. It sends nothing over the network unless you switch on its one optional test.

![Claude desktop answering "Why is my PC slow?" after using winperf: memory commitment at 96% of its limit with Chrome the biggest consumer, a list of what looks healthy, what it could not see, and three next steps.](docs/images/sample-answer.png)

A real answer to "Why is my PC slow?" on the owner's PC (Claude desktop, 2026-12-15).

**Public beta, version 0.14.0**, published on 2026-12-15.
[The latest release](https://github.com/RacerX64/winperf-mcp/releases/latest) has the
installer; "Download" below says how to check it before you run it.

![How it works: your AI assistant starts winperf-mcp on your PC and calls its tools; the program reads Windows' performance data, removes control characters and masks names and addresses in what other software wrote, and returns the result to the assistant, which sends it to its language model to write the answer. An optional Windows service, reached only by your account, keeps the last hour in memory.](docs/images/architecture-flow.gif)

If the animation does not play: [the same diagram as a still picture](docs/images/architecture.jpg).

## What you can ask

Each of these was asked in Claude desktop during testing and answered from measurements:

- "My PC is slow. Can you find out why?"
- "Is my Ethernet adapter working properly?"
- "What changed on this PC in the last month?"
- "Which updates did Windows install on this PC in the last month?"
- "What was the top CPU user three minutes ago?" (needs the background service)
- "What started and stopped on my PC in the last five minutes?" (needs the background service,
  with "Record when programs start and stop" ticked)

## Download

**[The latest release](https://github.com/RacerX64/winperf-mcp/releases/latest)** has the installer,
`winperf-mcp-setup-<version>.exe`, and `SHA256SUMS.txt` to check your download against.
From 0.14.1, which is not released yet, a release also holds the same signed program as a
bundle (`.mcpb`) for an AI app that installs bundles; it runs without the background
service, so without history ([the guide, section 13](docs/INSTALL.md#13-the-bundle)).

The installer and the program are signed. The certificate was issued to the author as an
individual, so Windows shows a person's name as the publisher, not a company's. The notes of
each release name the publisher that Windows should show. The checksums catch a bad download;
the name catches another signer. The signed
installer runs where Smart App Control is on, and Smart App Control is never turned off to
install this. Your browser may say the file "isn't commonly downloaded" (Microsoft Edge did,
on 2026-12-14). That is about how few people have downloaded a new file, not a finding about
it: keep the file, then check the checksum and the signer before you run it. The guide's
section 3 has the steps. If a message says the file is unsafe, malicious or blocked, or
Smart App Control shows any window, stop and [tell us](https://github.com/RacerX64/winperf-mcp/issues); do not work round it.

## Install in three steps

1. **Close your AI app, then run the installer.** It never asks for administrator rights for
   itself, downloads nothing, and lists every change with its undo before it makes one.
2. **Choose** "For my AI assistant only" (no administrator needed) or "With the background
   service" (Windows asks for an administrator once). The table below says what each gives you.
3. **Tick your AI app** (Claude desktop, Antigravity), finish, start the app and ask one of
   the questions above.

Everything else is in the guide, **[docs/INSTALL.md](docs/INSTALL.md)**: each screen, another
AI app, updating, uninstalling, installing silently, and what to do when something is not as
described.

### Get better answers

A skill for the assistant comes with each release, `winperf-diagnostics-skill.zip`. The skill
tells the assistant which winperf tools to use for which question, how to read the results and
what they cannot show, so that it measures before it answers. It is optional, and the
installer does not add it: the guide says how to add it in Claude. In an AI app without
skills, begin your question with "Use winperf to ...".

## The two installs

| | For my AI assistant only | With the background service |
|---|---|---|
| Needs an administrator | no | once, at install |
| Adds to your PC | a folder in your account with the program and its uninstaller, and the items listed below the table | the same, except that the program itself goes to Program Files; and one Windows service that starts with Windows, and a log folder |
| Runs when no AI app is open | no | yes |
| "What happened ten minutes ago?" (the last hour, kept in memory) | no | yes |
| Exactly which programs started and stopped | no | only if you tick "Record when programs start and stop" |
| Facts about programs that belong to Windows itself | fewer | more, not all (the guide has the numbers) |
| Another person's programs, when two people are signed in | names and how busy they are; nothing that needs a program opened | the same now; the last hour covers them like every program (names, how busy, and starts and stops if you tick the recording option) |
| Everything else the tools measure | the same | the same (the guide has the numbers) |

Whatever you choose, running the installer again switches to the other. The full table, with
how each row is measured, is in [the guide](docs/INSTALL.md).

**Everything an install adds**, from the installer's own list of changes, which it shows
before it makes any of them. Uninstall removes each one, with two stated exceptions: with the
background service, one renamed file remains until Windows next restarts, and an AI app's
entry that you changed yourself is kept
([the guide, "Uninstall"](docs/INSTALL.md#9-uninstall)).

For both installs, as you, with no administrator rights:

- the folder `Programs\winperf-mcp` under your account's `AppData\Local`, with
  `winperf-mcp.exe` and the uninstaller;
- winperf-mcp in your account's "Installed apps" list in Windows Settings;
- for each AI app you tick: one entry named `winperf` in the app's settings file, and a backup
  of that file beside it;
- a note of which entries were added, so that they can be removed exactly
  (`registrations.json` in the folder `winperf-mcp` under your account's `AppData\Local`);
- later, when an AI app uses the program, the program's log in that same folder
  (`logs\frontend.log`): which tools were called, never an answer.

With the background service, in addition, as administrator, after Windows has asked once:

- the folder `winperf-mcp` in Program Files with a copy of `winperf-mcp.exe`. The copy in your
  account's folder is then deleted, so there is one copy of the program; the uninstaller stays
  where it was;
- the Windows service `winperf-mcp`, which starts with Windows, with every Windows privilege
  removed except one harmless one, unable to write outside its own folders, and with no
  firewall opening;
- permission for exactly one account to use it: yours (and Windows itself);
- the folder `C:\ProgramData\winperf-mcp\logs` for the service's log;
- only if you tick "Record when programs start and stop": one real-time event session and one
  permission for the service to run it.

## Privacy

From [PRIVACY.md](PRIVACY.md), word for word ("below" means further down that page):

- The tools only read. They change nothing on your PC.
- It sends nothing over the network, with one exception you must switch on yourself (a ping,
  below).
- Its answers go to your AI assistant, and **your assistant sends them to the company that runs
  its model** (Anthropic, Google, OpenAI or another). That company's privacy terms apply to them
  from then on.
- Before an answer leaves the program, it hides your account name, your PC's name, your user
  folder's name, security IDs, serial numbers and network addresses. These masks have known
  gaps (listed below).
- It keeps a short history of performance numbers in memory, and writes a log on your disk that
  records which questions were asked but never their answers.

## Limits

- **Windows 11, 64-bit (x64).** Nothing else has been tested.
- **English Windows.** Tested on English Windows only. On another display language, three masks can miss in
event-log text, because they look for English words in front of what they hide: an account
name after a label such as "User:" or "Account Name:", your PC's name after the word
"computer", and an IPv4 address that follows a word such as "server" or "address" and has no
port. The other masks go by shape or position, not by words, and do not depend on the
language. The measurements themselves are not expected to depend on it; that is untested.
- **Graphics cards.** On NVIDIA cards: usage, memory, temperature, fan and power. On other
  cards: the adapter's name, how busy each of its engines is, and shared memory in use; no
  temperature, fan, power or clock speeds. Seen on one Intel adapter (Arc 140V, 2026-12-14).
- **One request in Claude desktop.** In Claude desktop installed with Claude's own
  installer, as it was on 2026-12-14, the assistant's request to list one kind of event's
  messages one by one was refused by 0.14.0; it then asked for those events another way.
  The fix is in 0.14.1, which is not released yet.
- **AI apps.** The installer sets up Claude desktop and Antigravity. Any other app that can
  start a local MCP server can be set up by hand (the guide).
- **No update check and no self-update.** The program makes no update check and contacts no
  server for one, so it cannot tell you about a new version. To hear of one: on this page, Watch, Custom, Releases. To update,
  run the newer installer over the old one.
- **It measures; it does not fix.** The tools change nothing on your PC. What to do about a
  finding is your assistant's advice and your decision.

## Something wrong?

Make a diagnostics file: the installer's last screen shows the exact command
(`winperf-mcp.exe --diagnostics` and a new file's name). It writes one text file made to be
attached to a report: versions, the state of the install and the end of the logs, with names,
folders and addresses left out. Read it, then [open an issue](https://github.com/RacerX64/winperf-mcp/issues) and attach it.
Issues are public: take out anything you do not want public.

For a security problem, do not open an issue: see [SECURITY.md](SECURITY.md).

## For developers

- [docs/DEVELOPING.md](docs/DEVELOPING.md): building, the documents, how changes are made
- [DESIGN.md](DESIGN.md): the decisions and why
- [docs/TOOLS.md](docs/TOOLS.md): every tool's inputs and outputs
- [PRIVACY.md](PRIVACY.md): what it reads, what it never shows, and where answers go

MIT licence: see [LICENSE](LICENSE). Vendored yyjson is also MIT
(`third_party/yyjson/LICENSE`).
