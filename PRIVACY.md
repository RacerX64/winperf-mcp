# Privacy

winperf-mcp is a small program that answers questions about your Windows PC's performance
("what is using my CPU?", "why is my disk busy?") for an AI assistant you run, such as Claude
desktop. This page says what it reads, what it shows, what it never shows, and where that
information goes. It describes version 0.14.0.

**In short**

- The tools only read. They change nothing on your PC.
- Installing the optional background service does change your PC: it adds a Windows service, a
  program folder, a log folder, one permission and, while it runs, an event session. No tool
  installs it: only the command `--install-service`, run as administrator, does, and
  `--uninstall-service` removes it (below).
- It changes one other program's settings only when a command for that is run:
  `--register-client` adds one entry to your AI app's own configuration file so the app can
  start this program, after making a backup, and `--unregister-client` takes that entry out
  again. It reads that file to do so, and shows, stores and sends nothing from it (below).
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

## Where your information goes

```
 your PC                                                     the internet
 ┌─────────────────────────────────────────────────────┐
 │ Windows ──read by──> winperf-mcp ──answers──> your  │──> the company that
 │                                               AI app│    runs the model
 └─────────────────────────────────────────────────────┘
```

- **winperf-mcp itself** contains no code for the web, for DNS or for any network socket, and an
  automatic test in every build fails if one appears. It has no account, no telemetry, no update
  check and no crash upload.
- **Your AI assistant** receives every answer, along with your question, and sends them to its
  model's servers to write a reply. winperf-mcp cannot see or control what happens there. If
  that matters to you, read your assistant's privacy terms, or ask fewer, narrower questions.
- **The one exception: `network_latency`.** If, and only if, you start the program with
  `--enable-ping`, this tool can send ICMP "ping" requests (the same small packets `ping.exe`
  sends) to your router, and to one public address you choose yourself with `--ping-public`.
  Nothing else is sent, no name is ever looked up, and the answer names neither address. Without
  `--enable-ping` the tool does not exist.

## What it reads

Everything is read from Windows on your PC, with your own rights or, if you install the optional
background service, with the reduced rights described below. It reads:

- **Performance numbers:** CPU, memory, disk, network and GPU use, per program and in total;
  an NVIDIA graphics card's temperature, fan speed and power; drives' temperatures.
- **Running programs:** their names, their folders, how much they use, which program started
  which.
- **Startup programs and services:** what starts with Windows or when you sign in, from the same
  places Task Manager looks.
- **Its own background service, one question:** when the background service does not answer, the
  program asks Windows one thing about its own service, by its name: whether it is installed and
  whether it is running. It asks about no other service for this, and changes nothing.
- **Windows' event logs:** the System, Application and Setup logs (errors and warnings such as
  crashes, driver failures and restarts), and Windows' WMI activity log. **Never the Security
  log**, which records sign-ins.
- **Drive health:** the figures drives report about wear and errors.
- **Network links:** the type and speed of each connection and Wi-Fi signal strength.

It never reads another program's memory, and its tools read no file's contents except two
things: the version information inside program files (what Explorer's Properties dialog shows),
and where a shortcut in your Startup folder points. It never runs commands, scripts or queries
that you or anyone else could send it.

**One more file, only when its command is run.** `--register-client` and `--unregister-client`
(which you type, or the installer runs with your consent) read your AI app's configuration
file, because they have to find the one place where this program's entry goes. That file can hold other
servers' keys and tokens. The program changes only its own entry and keeps every other byte;
it never prints, logs, stores or sends anything it read there. It keeps a small record of its
own, `%LOCALAPPDATA%\winperf-mcp\registrations.json`, with only what it wrote: which file it
edited and the command it put there. They are not tools: an AI assistant cannot reach them
through this program. An assistant that can run commands on your PC could run them as it could
run any program.

## What it never shows

These are never in an answer:

- Security IDs (SIDs) in full. Windows' well-known ones, such as "SYSTEM", are kept.
- Serial numbers of drives or other devices, and the unique part of device instance IDs.
- Your Wi-Fi network's name (SSID) and your access point's address (BSSID). These are not even
  read.
- The contents of your files, documents, e-mail or browser.
- What is on your screen, and window titles. These are not read.
- Passwords stored by Windows or by other programs. These are not read.

And it never does these:

- It never looks up a name for an address, or an address for a name.
- It never asks Windows where you are. It does not use the location service, nor the one Wi-Fi
  query that Windows ties to location consent.

## What it shows only when asked

Some details can be sensitive, so a tool adds them only when it is called with a specific option.
**Your AI assistant chooses these options, not you.** The tool's description, which your
assistant reads, warns about each one, and whether you are asked to approve each call depends on
your AI app and its settings. **A call with one of these options is when a password in a command
line could leave your PC**, in the answer your assistant sends to its model's company.

| Option | Tool | What it adds | Why it is off by default |
|---|---|---|---|
| `include_command_line` | `process_detail` | the full command line of one program | command lines can contain passwords, tokens and the names of files you opened |
| `include_arguments` | `startup_items`, `services_overview` | the arguments of startup commands and services | the same |
| `include_addresses` | `process_detail`, `disk_net_activity` | the IP addresses a program is connected to | they show who your PC talks to |
| `include_thread_modules` | `process_detail` | which module each busy thread is running | it needs a stronger kind of access to the program, which security or anti-cheat software may flag |

Command lines and arguments are read with your own rights only, never by the background service.

## The masks

Text written by other programs (event messages, program folders, command lines, startup
entries) can contain personal details. Before an answer is sent, these are replaced by `*`:

| What | Example | Shown as |
|---|---|---|
| your user folder | `C:\Users\alice\AppData\...` | `C:\Users\*\AppData\...` |
| an account on this PC | `DESKTOP-ALICE\alice` | `*\*` |
| your PC's name, where it stands as a computer's name | `restart of computer DESKTOP-ALICE` | `restart of computer *` |
| an account after a label | `User: CONTOSO\alice` | `User: CONTOSO\*` |
| an e-mail address | `alice@example.com` | `*@*` |
| an IP address, where it is used as one | `server 192.0.2.7:443` | `server *.*.*.*:443` |
| IPv6 and hardware (MAC) addresses | `fe80::1c2d:...`, `00-1A-2B-3C-4D-5E` | `*` |
| a security ID | `S-1-5-21-...-1001` | `S-1-5-21-*-1001` |
| a device's instance ID | `USB\VID_046D&PID_C52B\5&2A...` | `USB\VID_046D&PID_C52B\*` |

A masked path still names the program: `C:\Users\*\AppData\Local\Discord\Update.exe` is still
Discord's updater, so your assistant can still tell programs apart, and a `*` in a user folder
means the folder of the person signed in.

**What the masks do not catch.** They look for shapes, not meaning, and some things have no
reliable shape:

- **Passwords and tokens in command lines.** A command line or an argument can contain a password
  in plain text. Nothing can recognise every password, so the masks do not try. That is why
  command lines and arguments are off unless asked for.
- **File and folder names.** A command line can name the document a program opened, such as
  `C:\Users\*\Documents\letter to my landlord.docx`. Only the user-folder part is masked.
- **Names you chose yourself** are reported as they are: drive labels, network connection names,
  and the names of scheduled tasks, services and startup entries.
- **Your PC's name used any other way.** It is masked only where Windows writes it as a
  computer's name (the forms in the table). If your PC were named "Office", masking every
  "Office" would also hide "Microsoft Office".
- **Workgroup, domain and host names**, such as `WORKGROUP` or `server.example.com`: nothing
  tells them apart from product names.
- **An IP address after "from" or "to" with no port**, such as "connected from 192.0.2.7": the
  same words come before version numbers ("upgraded from 1.2.3.4").
- **The names of the programs you run.** They are the point of the tool.
- **Windows in another language.** Tested on English Windows only. On another display
  language, three masks can miss in event-log text, because they look for English words in front of what they hide: an account
  name after a label such as "User:" or "Account Name:", your PC's name after the word
  "computer", and an IPv4 address that follows a word such as "server" or "address" and has no
  port. The other masks go by shape or position, not by words, and do not depend on the
  language. The measurements themselves are not expected to depend on it; that is untested.
  One effect runs the other way: where Windows writes its own account domains translated,
  the account after them is masked although it need not be; more is hidden, nothing extra is
  shown.

## What it keeps

- **In memory (the background service only):** performance numbers and the names of programs
  (file names only, never folders, command lines or document names), so it can answer
  "what happened a few minutes ago?". Answers reach back at most 60 minutes, and that is what
  they reached on the developer's PC (2026-12-05, recorded in the project's roadmap); the memory
  holds about 90 minutes before it is overwritten (DESIGN.md section 4). Its record of programs
  starting and stopping reaches about 2 hours on an idle PC and a few minutes during heavy work
  (measured, docs/COLLECTOR_NOTES.md section 23). All of it is lost when the service stops or the
  PC restarts. It is never written to disk.
- **On disk, two logs.** The background service writes
  `C:\ProgramData\winperf-mcp\logs\service.log` (readable by you and administrators). The
  program your assistant starts writes to your assistant's own log and, since 0.13.0, to a file
  of its own, `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log`, so that a bug report can include
  what happened (`--diagnostics`, below). That file is created for your account only. It is
  never larger than 256 KiB; when it is full it becomes `frontend.log.1`, replacing the one
  before, so at most 512 KiB is kept. A line is about 90 bytes, so the two files hold roughly
  5,800 lines: at five starts of the app and thirty questions a day, about three months, and
  less the more it is used. `--no-log-file` in the app's entry for this program turns the file
  off; `--log-file <path>` writes to a file you name instead. The logs record when the
  program started, its settings, and the name and options of each question asked (for example
  `process_detail pid=1234`), never an answer. Text in those options is masked as answers are
  (a security ID keeps only its last number; a user folder, an account on this PC, your PC's name
  and an e-mail address become `*`), and a program's name is kept. At `--log-level debug`, which
  is off unless you add it yourself, the items of a list or an object among a question's options
  are written too, masked the same way. The service's log also records
  which account may connect to it, by the last number of its security ID only, and now and then
  the file name of a program it saw start or stop. From 0.14.1: a copy started from a bundle
  keeps no log file and no data folder.
- **Removing what it keeps in your account.** `--uninstall-user` removes the entries this
  program added to AI apps, their backups, its record of them and its own log, and tells you
  anything it left and why. An entry is still this program's own, and is removed whole, when
  you have added options to it (for example `--no-log-file` or the ping options); the output
  then says "with the options added to it". An entry whose command you pointed at another
  program or file is yours and is kept. It does not remove the background service, which needs an administrator
  (`--uninstall-service`, below). `--verify-install` checks an install and changes nothing.
- **Your AI app's own logs** are not this program's: your assistant may keep its own record of
  each question and its whole answer. Look in its settings or its help for where.

## The background service (optional)

The service lets the program read more about programs that belong to Windows (more of them,
not all: Windows protects some of its own even from the service), and keep a history. It is installed only when you run `--install-service` from an
administrator terminal.

- It runs with almost every right removed: one Windows privilege (the one every program has),
  and a token that cannot write to almost anything on your PC.
- That second restriction is checked on your PC, not assumed. Microsoft documents the setting
  behind it as taking effect the next time Windows starts. On the PCs where it was measured it
  was in force as soon as the service first started. Because that may not hold on every PC,
  each install is checked: `--verify-install` says whether the restriction is in force, and
  asks you to restart Windows once only if it is not. Until then the service keeps running and
  reports the fact. (How it was measured: DESIGN.md, D14.)
- Only one account and Windows itself can connect to it: the person signed in to Windows when
  the service was installed, even if an administrator's password was typed to install it, unless
  whoever installed it named a different account on purpose (`--allow-user`). Other accounts,
  and other computers, cannot.
- It sends nothing over the network, ever, and refuses the ping option.
- It can record when programs start and stop (to catch short-lived ones), through a Windows event
  feed for exactly that and nothing else. This is off unless you choose it:
  `--process-events on` switches it on and `--process-events off` switches it off. A service
  installed by a version before 0.13.0 had it on, and an update keeps whatever is set.
- It never reads command lines or arguments.
- **When two people are signed in at once**, the tools list the other person's running
  programs by name, with processor use, memory and threads, as Windows lets any account see,
  with or without the service. Details that need a program to be opened (its file, version,
  priority and the like) are not read for a program in another person's session, by the
  service either. The history covers every program: for the last hour it holds those names
  and figures, and, when recording of starts and stops is on, when each program started and
  stopped and how it ended (its exit code).
- **Other people's background programs.** Windows runs services and scheduled tasks in a
  session of their own, apart from anyone's desktop. A service or task set up under another
  person's account runs there too, and the service reads it like any other program there:
  the details `process_detail` gives, with the name of a profile folder masked in any path.
  Never its command line: command lines are read only with your own rights.

**What `--uninstall-service` removes**, from an administrator terminal:

- the service and its settings in the registry (which hold your account's security ID and the
  process-event switch);
- the program folder, `C:\Program Files\winperf-mcp`;
- the data folder with its logs, `C:\ProgramData\winperf-mcp`;
- the event session `winperf-mcp-procevents`, if one was left running by a crash;
- the permission the service had on that session.

It prints each step and ends with "Nothing is left", or names what it left in place: a folder
that holds files the program did not create, or a step that failed and why. When the command
is run from the installed copy itself, one file is left until Windows next restarts: the
program, which cannot delete its own file while it runs. It is renamed
(`winperf-mcp.exe.removed-` and a random part), Windows is asked to delete it and its folder
at the next restart, and the command tells you so. Until then the file starts
nothing, nothing starts it, and only administrators can change it. It also prints
the commands to check for yourself. Two things it does not remove: Windows' own
System log, which records that a service was installed, started and stopped, as it does for every
service; and the copy of the program your AI assistant starts, which you delete yourself and
remove from your assistant's settings.

## The installer

The installer is a small program that shows a few screens, unpacks one file and runs that
file's own commands.

- It downloads nothing and contacts no server, while installing or afterwards. There is no
  update check and nothing is reported to anyone. Each release's build checks this against
  Windows' own record of network connections.
- Before anything is changed, it shows the complete list of changes, each with how to undo it.
- It asks before touching each AI app. Every app has its own line; an app it can set up is
  shown ticked, and you can untick it. It edits only the apps left ticked, and the list of
  changes shows each edit before anything is done.
- When it is uninstalled, each app's settings file is byte for byte what it was before, with
  one exception: a settings file that was completely empty comes back as an empty
  configuration (`{}`).
- Its screens show real paths, since it is your own PC. Its "Copy this text" buttons copy the
  same text with your account's name and the PC's name masked, because that text is meant
  for a bug report. Text you select and copy yourself (Ctrl+C) is what the screen shows, with
  those names in it; a sentence beside each Copy button says so.
- It never runs as administrator and stops if it is started that way. If you choose the
  background service, Windows asks for an administrator once, for the one step that needs it.
- It adds no Start-menu or desktop shortcut: only one entry in Windows' Installed apps list,
  for your account.
- Uninstall lists what it will remove before removing it, and its last window tells you
  anything that was kept or left, and why.
- A released installer is signed, and so are the program and the uninstaller it puts on your
  PC. The author signs as an individual, so the publisher Windows shows is the author's own
  name, not "RacerX64"; the certificate shows that name with a city, a state and a country,
  and no street address. A build that is not signed (one made from the source, or a test
  build) shows its publisher as unknown.
- Smart App Control is a Windows 11 protection that lets only programs it trusts run. Where it
  is on, a build that is not signed cannot run at all, and Windows offers no way past it.
  Never turn Smart App Control off to install this: Windows cannot turn it back on without a
  reset. Use a signed release.
- It is built with Inno Setup, and its file properties say so.

## Before you share output

If you paste the program's output into a bug report or a forum, read it first. The masks apply
to the tools' answers, not to everything the program prints:

- The output of `--install-service`, `--uninstall-service`, `--process-events` and
  `--etw-access` shows accounts as `*\*` and security IDs by their last number only (for example
  `S-1-5-21-*-1001`); Windows' own accounts, such as SYSTEM, are shown by name.
- The service's log shows program names, and the last number of your security ID.
- **Logs written by versions before 0.12.1 are not cleaned.** The service's log from those versions
  holds your full security ID; the program never rewrites old lines. Delete or read an old log
  before you share it (`--uninstall-service` deletes the service's logs).
- Your AI app's own logs may hold whole answers, and anything you or your assistant typed.
- A command line or an argument you asked for may contain a password.

**For a bug report, use `--diagnostics`.** `winperf-mcp --diagnostics <file>` writes one text
file made for sharing. It holds this program's version and build; the Windows build and
edition; the model names of the CPU and GPUs and the memory size; whether the background
service runs and is the same build; for each tool, whether it ran, how long it took and why any
part of its answer was missing, but **none of the answer**; which AI apps this program
registered itself with (their names only); and the last lines of the service's log.

Every line goes through the masks below, and through three stricter rules that apply to this
file only: your account name, your user folder's name and your PC's name are replaced wherever
they stand as a whole word; every IPv4 address is replaced, wherever it stands; and a log line
is included only when it is one of the kinds of line this program is known to write and that
kind is listed as safe to show. Lines that name a program are not; the arguments of a call and
other text a caller supplied are taken out of a line that is shown; anything shaped like a
memory address is masked. A security ID in a line written by a version before 0.12.1 is masked
like any other.

The file holds nothing from an AI app's configuration. It is at most 256 KiB, it is never
written over an existing file, and it is never sent: you attach it yourself or you do not.
`--diagnostics` is not a tool: an AI assistant cannot ask this program for it. An assistant
that can run commands on your PC could run it as it could run any program.

**Read the file before you attach it.** Its first line says so. The masks have the gaps listed
below, and the program cannot recognise a name it does not know to be yours, such as your full
name or the name of another computer. `scripts\diagnostics-check.ps1 -File <file>` searches the
file for this PC's names and for addresses, and prints counts only.

## Checking for yourself

- `server_info` reports the version, whether the service is in use, and whether the ping tool is
  switched on.
- The logs are plain text at the places above.
- The source code is on the project's GitHub page. DESIGN.md (section 7) and docs/TOOLS.md
  describe every rule on this page in full, with how each was measured.

Questions or a privacy problem: open an issue on the project's GitHub page. Please do not include
your PC's name, your account name or a command line in it.
