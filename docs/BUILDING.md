# Building and testing

Everything here runs on Windows 11 x64 with Visual Studio Build Tools (MSVC).

## One-time setup

All commands in this file work in PowerShell (the default Windows terminal). Run them one
line at a time.

1. Visual Studio 2026 Build Tools with the C++ workload. `--includeRecommended` brings in
   the Windows SDK, CMake + Ninja, and AddressSanitizer. It asks for elevation and takes
   several minutes:

   ```
   winget install -e --id Microsoft.VisualStudio.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
   ```

2. GitHub CLI (for pull requests) and the VS Code extensions:

   ```
   winget install -e --id GitHub.cli
   code --install-extension ms-vscode.cpptools
   code --install-extension ms-vscode.cmake-tools
   ```

3. Close and reopen the terminal, then check:

   ```
   powershell -ExecutionPolicy Bypass -File scripts\check-toolchain.ps1
   ```

   `cmake` and `ninja` will still show MISSING in a normal terminal. That is expected: the
   Visual Studio copies are only on PATH inside the developer shell (next section). The
   MSVC section should show an install path and "ASan runtime present".

## Build

The compiler is only on PATH in a *developer shell*. In any PowerShell window, run these
three lines once per window (they last until the window closes):

```
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64"
```

(The Start-menu shortcuts "Developer PowerShell for VS 2026" and "x64 Native Tools Command
Prompt for VS 2026" do the same; the plain Developer PowerShell may default to x86.)
Check with `cl`: it must print "for x64".

```
cd D:\download\mcpperf
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Presets:

| Preset | What it is |
|---|---|
| `debug` | Day-to-day build. `build\debug\winperf-mcp.exe` |
| `asan` | Debug + AddressSanitizer. Run its tests before every PR. |
| `release` | Optimised, with the `/analyze` static analyser. |

Same three commands with `asan` or `release` in place of `debug`.

### All presets in one go

`scripts\build-all.ps1` runs configure, build and test for `release`, `debug` and `asan`
in that order, stops at the first failure, and prints a summary. It enters the developer
shell itself when `cl` is not on PATH, reruns a build line once when it failed only with
LNK1104 (below), and writes everything to `build\build-all.log`.

```
powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1
powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -Presets release
powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -SkipConfigure
```

Exit code 0 when everything passed, 1 at the first failure, 2 when the developer shell
could not be set up. The commands above are still the reference: the script only runs them.

### Link errors

`LNK1104: cannot open file 'test_*.exe'` (since Phase 4: random test programs, with about
twenty linked in parallel) has always been cleared by running the same `cmake --build`
line again. Rerun it once before investigating. Since Phase 4, Ninja links at most four
programs at a time (`WP_LINK_JOBS` in `CMakeLists.txt`, a Ninja job pool) to make it
rarer; `cmake --preset <name> -DWP_LINK_JOBS=1` links one at a time if it comes back.
`build\` is already excluded from Norton, so its cause is not known.

`LNK1235: corrupt or invalid COFF symbol table` on `wp_base.lib` (Phase 3, then on every
build in Phase 7) came from incremental linking, which is now off in every preset
(`/INCREMENTAL:NO` on `wp_flags` in `CMakeLists.txt`). Measured on 2026-12-01 with MSVC
14.52, after `wp_base.lib` changed and with the `.ilk` files in place: of seven build
attempts, six had at least one program fail with LNK1235, and the seventh relinked only
one program. No program failed twice in a row: every program that failed linked on the
next attempt, against the same library. It also failed with `-j 1` and with
Claude desktop closed, so neither parallel links nor the app caused it. With the 55
`.ilk` files deleted first, the same build linked cleanly. The build script no longer
reruns LNK1235; if it comes back, the script stops: report it.

(LNK1168, "cannot open ... for writing", is different: a client is running that exe. See
`docs/CLIENTS.md`, Install.)

### The application manifest (Phase 9)

`winperf-mcp.exe` carries an application manifest (`src/winperf-mcp.manifest`, embedded by the
linker) with exactly two entries: the Windows 10/11 `supportedOS` id and `requestedExecutionLevel
asInvoker` (owner's decision A, 2026-12-03; COLLECTOR_NOTES 15). Without it Windows treats the
program as written for Windows 8 and reports Windows' own files as version 6.2. To see the
embedded manifest, in the developer shell (where `mt.exe` is on the PATH):

```
mt.exe -nologo "-inputresource:build\release\winperf-mcp.exe;#1" -out:build\manifest.xml
Get-Content build\manifest.xml
```

In a normal PowerShell window, where `mt.exe` is not on the PATH, find it in the Windows SDK
first:

```
$mt = (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\mt.exe" | Sort-Object FullName | Select-Object -Last 1).FullName
& $mt -nologo "-inputresource:build\release\winperf-mcp.exe;#1" -out:build\manifest.xml
Get-Content build\manifest.xml
```

Both lines in the same window: `$mt` exists only there. (`-out:con` printed nothing in Windows
PowerShell on the owner's PC; a file always works.) Expected, on one line: the `trustInfo` block
with `requestedExecutionLevel level="asInvoker"` and the `compatibility` block with the one
`supportedOS` id, nothing else (2026-12-03).

The quotes matter: PowerShell would otherwise read the `;` as the end of the command. A build
from before Phase 9 has no manifest, and `mt.exe` then fails (resource not found). ctest's
`manifest_check` does the same, refuses any entry beyond the two, and checks that the exe reads
kernel32.dll's numeric major version as its text says (10).

## Tests

`ctest` runs:

| Test | Checks |
|---|---|
| `core` | arena allocator, text sanitising |
| `proc_delta` | process/thread rates from synthetic snapshots: PID reuse, start/exit mid-window, zero-length window, counter wrap |
| `dump_args` | `--dump` arguments: `key=value` and JSON give the same object, values, defaults and `clamped` list |
| `platform_win` | the real Win32 layer: command-line UTF-16 → UTF-8, including non-ASCII and broken input |
| `fuzz_smoke` | 20 000 mutated message streams through framer + dispatcher (`tests/fuzz/README.md`) |
| `framing` | splitting stdin into lines: partial reads, CRLF, oversized and unterminated lines |
| `protocol` | scripted legacy and modern request sequences, every malformed-input case, out-of-memory replies; asserts every reply line is valid JSON-RPC |
| `lint` | nothing writes stdout except `platform_write_stdout`; no printf/strcpy family; no WMI/PowerShell; file length; rules 9-12 (Phase 13): no call that reads another program's memory, a window's text or the screen, stored passwords, or starts a process, as PRIVACY.md says (`imports_check` checks the same in the built exe); rule 13: no tool, protocol or service code includes `src/setup` |
| `stdio_e2e` | the real exe over real pipes (needs Node.js): both eras, malformed and 2 MiB frames, partial writes, clean exit on stdin close, non-ASCII `--log-file` paths, `--dump` argument errors |
| `spinner_e2e` | starts `spinner.exe` (one busy thread) and checks `--dump processes` against the limits in `docs/ORACLE.md` (needs Node.js; runs on its own). A window over 3100 ms is measured once more; each retry is printed and added to `build\<preset>\spinner_retries.txt`, which CI turns into a warning (C6) Run through `tests\e2e\spinner_run.mjs`, which keeps what the test prints in `build\<preset>\spinner_reading.txt`. On CI only, a run that failed while its first window showed under 30 % of the machine idle is run once more (ORACLE.md, "A starved CI runner"); on this PC it never is |
| `spinner_retry_rule` | the retry rule with no process started: off without `GITHUB_ACTIONS=true`, off without a first-window reading under the line (needs Node.js; Phase 13) |
| `ci_paths` | CI's path rule (`.github/workflows/ci.yml`) against the files a build or test reads: no build-identity file is skipped, no build script, test or CI step names a skipped path (Phase 13) |
| `cfg_edit` | the editor of an AI client's JSON configuration (`src/setup`, Phase 13): our one entry added and removed with every other byte kept, in each layout; each refusal (invalid JSON, a comment, a trailing comma, a duplicate key anywhere, an `mcpServers` that is not an object); an entry that is no longer as written is left alone; D22: which spellings of a path name the same file (other case, forward slashes, doubled separators, a trailing space: the same; a short 8.3 name, a wrapper, a letter outside A to Z in another case: not), an entry with added options removed whole and reported as holding more, and the command's text replaced in place with every other byte kept (`cfg_path.c`, `cfg_setcmd.c`) |
| `fuzz_cfg_smoke` | 20 000 inputs through that editor, each as the file itself and as choices that build a well-formed file: a refusal returns nothing, an add is one run of bytes inserted, and removing it gives back the original byte for byte |
| `diag` | the diagnostics file's text (`src/setup/diag.c`, Phase 13, D23): one of each kind of personal detail (a profile folder, an account name, the PC's name, a full SID, an e-mail address, an IP address, a made-up secret in a client's record and in a command line) planted in everything the writer reads, and the whole file searched for each; the first line; a log line from before 0.12.1 with a full SID; the 256 KiB cap at many sizes, always ending on a whole line that says the file was cut; the log section by allow-list: a caller's text taken out of a line, lines that name a program and lines of no listed kind left out and counted, only the last two `history budget` lines, pointers masked |
| `logfile_win` | the front-end's own log file on the real file system (`src/core/logfile_win.c`, Phase 13, D24): four writers at once, each with its own lock handle and its own opens of the file, never mix or lose a line; above the cap there are at most two files, neither over it, with each writer's lines unbroken; a new file's access list is protected and holds one entry, this account; a folder in the file's place is refused; when the older file cannot be replaced the log is emptied and writing goes on |
| `diag_tools` | names a user chose do not reach the diagnostics file through a tool (D23): a drive label, a network connection's alias and a scheduled task's name are placed where `system_snapshot`, `disk_net_activity` and `startup_items` read them, with collectors that partly fail; each name is in the tool's own answer and in no line of the file |
| `fuzz_diag_smoke` | 20 000 inputs through the diagnostics file's text, each as the end of a log and as a line, with the cap chosen by the input: never longer than its room, a whole last line, none of the PC's words, no IPv4 address, nothing shaped like a pointer (`0x` and nine or more hex digits) in a log line, the same file twice |
| `log_kinds` | every `log_msg` format in `src/` is a string literal and is listed, word for word, with a kind in `src/setup/diag_logkinds.h` (D23); no stale or double entry; the order the matching relies on. A new or reworded log message fails here until its kind is decided |
| `verify` | the lines and exit code of `--verify-install` (`src/setup/verify.c`, Phase 13, D24): every check passing with and without the service; each check failing in turn with its own line and exit code 1; a service registered as another program; two failures both listed; every report says nothing was changed |
| `reg` | registering with a client and undoing it on a fake file system (`src/setup/reg.c`, Phase 13, D22): the order of the steps, a failure injected at each, every refusal, the record, the comparison of security descriptors, and that a made-up secret in the client's file never reaches a message or the record |
| `skill_zip` | the skill as a release carries it (`scripts\package-skill.ps1`, Phase 14): the check refuses ten wrong zips, each for its own fault (a backslash in an entry name, no top-level folder or a second one, a file the tree does not hold, a `..` part, no `SKILL.md`, `SKILL.md` changed by one byte, no description, another name, no front matter), and passes the right one; the same files packed twice, three seconds apart, are the same bytes, and another entry time gives other bytes. Run by Windows PowerShell; needs no Node.js |
| `bundle_zip` | the bundle (`.mcpb`) and the registry's `server.json` as a release carries them (`scripts\package-bundle.ps1`, 0.14.1). The manifest's version and tool list are asked of the program just built, started as a bundle starts it (`--stdio --bundle`). The check refuses thirteen wrong bundles, each for its own fault (a backslash in an entry name, no manifest, no program, a third entry, the program changed by one bit, a tool missing or added, another version, a description of 101 characters or another one, arguments without `--bundle`, an entry point that is not there, a manifest that is not JSON), and six wrong `server.json` files (a SHA-256 in capitals or another file's, an address outside the release, a description of 101 characters, another version than the tag's, not JSON); the right ones pass, and the same bundle packs to the same bytes twice. The manifest the script writes was accepted by the MCPB project's own tool (`mcpb validate`, `@anthropic-ai/mcpb` 2.1.2) in the build conversation's sandbox on 2026-12-15, on a bundle packed there with a stand-in for the program. That tool is not part of CI: pinned with its dependencies it is 55 npm packages, with six advisories in them on that day (`npm audit`: three high, three low), for a second opinion on one file this test already holds to the specification; a workflow that installs nothing with a package manager stays so. The manifest of a run's own bundle and of a release candidate's is validated with the same tool outside CI, and the result is recorded in the reading of that run |
| `release_files` | what a release holds besides the setup (`installer\ci\draft-release.ps1`, Phase 14), on made-up files and a sample changelog under `tests\release`: `SHA256SUMS.txt` in `sha256sum` form; the notes with the publisher's placeholder, the files, how to check a download and the version's section of the changelog, whole and nothing of another version; an `-rc` tag marked as a pre-release and "not for installing"; the command's arguments, always a draft; thirteen refusals, each for its own reason (a tag that is not a version, a file that is not the verified one, a name or a changelog that does not agree with the tag, a release whose section of the changelog still says "Not yet shown by any run", which an rc's notes may carry). It never calls `gh` Since 0.14.1 a release holds five files: the script takes the bundle too, proves it is the one that was packed and checked, has `scripts\package-bundle.ps1` write `server.json` for it and the tag, and lists all four files in `SHA256SUMS.txt`; three more refusals (a bundle that is not the checked file, is missing, or is named for another version) |
| `history_schema` | every `history` result `test_history_tool` builds, written by `test_history_tool_dump` and checked against `docs/schemas/history.output.json` (needs Node.js; Phase 7) |

### CI (Phase 13)

`.github/workflows/ci.yml` runs the three presets and the `service` job on a pull request, on a
pushed tag `v*` and by hand (`gh workflow run ci --ref main`); not on a push to `main`. A pull
request that changes only documents starts no run (the list and the merge check are in
CONTRIBUTING.md, "Pull requests"). A change to `skills/` is not such a change since Phase 14:
the release leg of the `build` job packs the skill as `winperf-diagnostics-skill.zip`, entry by
entry with `/` in every entry name, and checks it, in Windows PowerShell 5.1 and again in
PowerShell 7. The zip a release carries is packed the same way by `installer_release`. A Windows runner costs $0.010 a minute, each job rounded up
to a minute (GitHub's pricing pages, read 2026-12-07); a full run is about 15 job-minutes.

`cmake` and `ctest` are on PATH only in a developer shell. In a plain PowerShell window, the
end-to-end tests run with Node directly, for example
`node tests\e2e\spinner_e2e.mjs build\release\winperf-mcp.exe build\release\spinner.exe`.

Both end-to-end tests start the exe with `--no-service` and fail if any result says
`via_service: true`: they test the build under test even when a service is installed
(D17; before Phase 7 they could go through an installed service of other code, FINDINGS
2e). The path through the service is tested on its own: CI's `service` job, and by hand
under "The service", "Does the service run the build under test?".

## Try it by hand

```
build\debug\winperf-mcp.exe --version
```

Paste lines into a running server (Ctrl+Z, then Enter, ends input):

```
build\debug\winperf-mcp.exe --log-level debug
{"jsonrpc":"2.0","id":1,"method":"server/discover","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}}
```

## Developer mode (`--dump`)

Runs one collector once and prints JSON. Arguments are `key=value` pairs (see
`docs/TOOLS.md`, "Developer mode"):

```
build\debug\winperf-mcp.exe --dump processes window_ms=2000 top_n=5
```

PowerShell can turn the JSON into objects, for example to show a table:

```
build\debug\winperf-mcp.exe --dump processes top_n=10 | ConvertFrom-Json | Select-Object -ExpandProperty processes | Format-Table pid,name,cpu_pct_total,cpu_pct_of_one_core,hottest_thread_pct,handles
```

Elevated versus unelevated (Phase 2 acceptance). `cmd /c` does the redirection so the
JSON bytes reach the file unchanged (PowerShell 5.1 would re-encode them). The second
command asks for administrator rights and writes its file when the elevated window
closes:

```
cmd /c "build\debug\winperf-mcp.exe --dump processes > build\dump-unelevated.json"
Start-Process cmd -Verb RunAs -Wait -ArgumentList '/c cd /d D:\download\mcpperf && build\debug\winperf-mcp.exe --dump processes > build\dump-elevated.json'
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_elevation.ps1 build\dump-unelevated.json build\dump-elevated.json
```

Machine-wide CPU and memory:

```
build\debug\winperf-mcp.exe --dump system window_ms=2000
```

Per logical processor (CPU, DPC, interrupts, C-states, frequency):

```
build\debug\winperf-mcp.exe --dump cores window_ms=2000
```

Oracle comparisons (`docs/ORACLE.md`; release build by default; exit code 0 pass,
1 fail, 2 inconclusive):

```
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_processes.ps1
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_system.ps1
```

Recent event log entries (last 24 hours, warnings and worse):

```
build\debug\winperf-mcp.exe --dump events minutes_back=1440
```

Link facts (Phase 9): each physical interface's medium and link speeds, and each Wi-Fi
interface's four allowed WLAN queries, each announced on stderr before it is made; then the
oracle comparison, which never prints a network name or an access point address:

```
build\release\winperf-mcp.exe --dump link > build\link.json
powershell -ExecutionPolicy Bypass -File tests\oracle\compare_link.ps1 build\release\winperf-mcp.exe
```

**Re-running the GPU vendor library unload check after a driver update** (Phase 9, Issue #31,
COLLECTOR_NOTES 31). D9 keeps NVML loaded because unloading it returned no memory with the
driver installed on 2026-12-04. After an NVIDIA driver update, run this once unelevated and once elevated, and compare
`first_cycle.unloaded_after_wait.private_kib` and `modules_left_after_unload` with section 31.
If the memory now returns to the "before" figure and the modules leave, reopen Issue #31:

```
build\release\winperf-mcp.exe --dump gpuunload > build\gpuunload-user.json
Start-Process cmd -Verb RunAs -Wait -ArgumentList '/c cd /d D:\download\mcpperf && build\release\winperf-mcp.exe --dump gpuunload > build\gpuunload-admin.json'
```

Arguments: `cycles` (default 50), `settle_ms` (2000), `reads` (10). It loads the library only in
the dump process; the server is not touched.

A known single-thread load to look at (it stops by itself after the given seconds):

```
Start-Process build\debug\spinner.exe -ArgumentList 30
```

## MCP Inspector

Web UI (opens a browser, usually at http://localhost:6274). Run from the repo root:

```
npx @modelcontextprotocol/inspector build\debug\winperf-mcp.exe
```

Connect, open **Tools → List Tools**, select `server_info`, **Run Tool**.

CLI mode (no browser), handy for pasting results:

```
npx @modelcontextprotocol/inspector --cli build\debug\winperf-mcp.exe -- --method tools/list
npx @modelcontextprotocol/inspector --cli build\debug\winperf-mcp.exe -- --method tools/call --tool-name server_info
```

The server logs to stderr (the Inspector shows it) and, with `--log-file`, to a file.
The `protocol.era` field of `server_info` tells you which protocol generation the client
used.

## VS Code agent mode

Prerequisites (learned the hard way, 2026-11-26):

- **Copilot must be enabled on the GitHub account** (https://github.com/settings/copilot;
  the Free plan is enough). Without it every chat message, even "hello", fails with
  "Sorry, something went wrong" and the server is never started.
- **Send a chat message before clicking Start.** Until a chat session exists, Start fails
  with "Cannot start an MCP server before the session runtime has been created".

Steps: build the `release` preset and install it into the repository (below), open the
folder in VS Code (`code .`), open Chat
(Ctrl+Alt+I) in **Agent** mode and ask: *"Use #server_info and tell me which protocol era
it reports."* VS Code starts `winperf` on demand. Allow the tool call.

Two config files declare the same server:

| File | Format | Used by |
|---|---|---|
| `.mcp.json` (repo root) | `mcpServers`, paths relative to the repo root | VS Code's current Copilot experience ("agent host"), **and a Claude desktop session with this folder attached** (Phase 5 observation). **This is the one that works in VS Code 1.148.** |
| `.vscode/mcp.json` | `servers`, `${workspaceFolder}` | Older VS Code chat. The agent host refuses it ("blocked by the managed policy"); VS Code documents it as deprecated. |

### Clients run an installed copy (Phase 5)

Both files point at `install\winperf-mcp.exe` inside the repository (ignored by git), not at
`build\`: a running client keeps its exe open, and pointing it at `build\debug` made every
debug build fail with LNK1168 while Claude desktop had this folder attached (2026-11-28).
The committed paths contain no user name and nothing machine-specific: `install/...`
relative to the repository root, and `${workspaceFolder}/install/...` in `.vscode/mcp.json`.

**So a new build is not what the clients run until it is installed.** The simplest way:
quit Claude desktop and Antigravity, and close VS Code or stop its server (`MCP: List
Servers` > winperf > Stop Server: once VS Code has started `install\winperf-mcp.exe`, it keeps
it running, and both the install and the release link fail on it, 2026-11-28), then build,
test and install in one line:

```
powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -Install
```

It installs only if every preset passed. **With the service installed it copies to `install\`
only** (since 0.13.0): there is then one copy of the program for the AI apps, in Program Files
(DESIGN D25), and the script prints the command that updates it, to be run in a window opened as
administrator: `build\release\winperf-mcp.exe --install-service`. Before 0.13.0 it also copied to
`%LOCALAPPDATA%\Programs\winperf-mcp`, leaving a second copy nothing used. If only the install
failed (a copy was still running), stop that client and install again without rebuilding:

```
powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -Presets release -SkipTests -Install
```

Then check which copies run: `Get-Process winperf-mcp | Select-Object Id, Path`. To install by hand instead, run the lines below in
a developer PowerShell (a plain window has no `cmake` on PATH: `build-all.ps1` sets up the
developer shell only for itself, 2026-11-28), from the repository root:

```
cmake --install build/release --prefix install
```

That copies `build\release\winperf-mcp.exe` to `install\winperf-mcp.exe`. It fails while a
client has that copy running. The per-user configs of Claude desktop and Antigravity
(CLIENTS.md) use the copy in `%LOCALAPPDATA%\Programs\winperf-mcp` (or, with the service installed, the copy in the Program Files folder, which `--install-service` updates), updated the same way:

```
cmake --install build/release --prefix "$env:LOCALAPPDATA\Programs\winperf-mcp"
```

The install copies only `winperf-mcp.exe`, so in a plain window (no `cmake`) this does the
same, with both clients closed:

```
Copy-Item build\release\winperf-mcp.exe "$env:LOCALAPPDATA\Programs\winperf-mcp\winperf-mcp.exe"
```

The service must run the same build (D17): after a rebuild, run `--install-service` too, or
calls run in the front-end and `server_info` says why.

Logs: `install\winperf-mcp.log` (the server, for clients using the repository's config), and the Output panel channels
**MCP: winperf**, **Agent Host** and **Agent Sessions** (VS Code's side).

`.vscode/mcp.json` is to be removed by VS Code in February 2027; dropping it is a
follow-up issue.

### Registering with a client by command (Phase 13, DESIGN D22)

The installed copy can add itself to a client's configuration, and take itself out again:

```
& "$env:LOCALAPPDATA\Programs\winperf-mcp\winperf-mcp.exe" --list-clients
& "$env:LOCALAPPDATA\Programs\winperf-mcp\winperf-mcp.exe" --register-client antigravity
& "$env:LOCALAPPDATA\Programs\winperf-mcp\winperf-mcp.exe" --unregister-client antigravity
```

Names: `claude-desktop`, `antigravity`. Close the client first: it rewrites its own file.

**Which copy is registered.** Not the copy that runs the command: the copy the AI apps should
run. With the service installed, that is its file in `C:\Program Files\winperf-mcp\`;
otherwise the copy at `%LOCALAPPDATA%\Programs\winperf-mcp\`. With neither, or when that copy
is not byte for byte the copy running the command, the command changes nothing and says why
(exit code 3). So `build\release\winperf-mcp.exe --register-client ...` registers the
installed copy when it is the same build, and never the build folder's exe. When the service
is added or removed later, run `--register-client` again: it replaces the entry it wrote with
the new path. `--list-clients` says when an entry of its own names the other copy.

| Change | Undo |
|---|---|
| One entry, `winperf`, in the client's file: the path of the installed copy of the program (below), and `--stdio`. Every other byte of the file stays | `--unregister-client <name>` |
| A backup beside the file, `<file>.winperf-backup-<UTC time>`, with the file's own protection. A second backup in the same second takes `-2` (up to `-9`); after `-9` the command refuses and the file is untouched | removed by `--unregister-client` |
| `%LOCALAPPDATA%\winperf-mcp\registrations.json`: which file was edited, the command written, whether `mcpServers` was added, the backup's name | removed when nothing is registered any more |

It writes nothing, and prints the steps to do it by hand, when the client is running; when the
file or its folder is a link, or the file is not ordinary (a folder, read-only, two names) or
is over 1 MiB; when the file is not valid JSON, or has comments or duplicate keys; and when an
entry named `winperf` is already there that this program did not write. **An entry you made by
hand is such an entry**: remove it yourself first if you want the command to manage it.
`--unregister-client` removes only an entry that the record names and whose command still
names this program's installed copy (DESIGN D22 has the exact comparison). Options you added
to it go with it, and the output says so without printing them; an entry whose command names
anything else is left and reported. When the installed copy changes place, `--register-client`
replaces the command's path in that entry and keeps the options. Exit codes: 0 done or
nothing to do, 1 a step failed (what was undone is printed), 2 a bad command line, 3 refused.

Debug builds also take `--client-file <path>` after the name, for the tests: the file to edit.
A release build edits only the known locations (`src/setup/reg_cmd_win.c`).

### Checking and removing an install (Phase 13, DESIGN D24)

Run these from the installed copy: with the service, the one in the Program Files folder;
without it, the one in `%LOCALAPPDATA%\Programs\winperf-mcp`. One line at a time:

```
& "$env:ProgramFiles\winperf-mcp\winperf-mcp.exe" --verify-install
& "$env:ProgramFiles\winperf-mcp\winperf-mcp.exe" --uninstall-user
```

`--verify-install` only reads, and its last lines say so. One line per check, `ok` or `FAIL`:
this exe is the installed copy; with the service, its folder is administrators-only, it is
running and is this build; each registration this program made names the installed copy (with or without options
added since); the program answers. A service named `winperf-mcp` that is registered as any
other program is reported as a failed check, with what it is registered as. Run from
`build\release` it fails its first check by design: a build folder is not an install place.
Exit codes: 0 every check passed, 1 a check failed, 2 a bad command line.

`--uninstall-user` needs no administrator. It removes what this program wrote in the account:
each entry its record names, if its command still names this program's copy (the same steps
as `--unregister-client`),
their backups, the record, `frontend.log` and `frontend.log.1`, and the folders
`%LOCALAPPDATA%\winperf-mcp\logs` and `%LOCALAPPDATA%\winperf-mcp` when nothing else is in
them. Close the AI apps first. Since Phase 14 its two prefixes have one meaning each. Lines
beginning `KEPT:` are what it left **on purpose**, because it is not this program's to remove:
an entry whose command you pointed elsewhere, which is yours, and a folder that holds
something it did not create. Lines beginning `LEFT:` are what **should have gone and could not
be removed**: an entry, its record, a log that another program holds open, an empty folder
Windows refuses to remove; each says why, with the Windows error where there is one. (Before,
a folder with someone else's files was `LEFT:` and counted as a failure, and an empty folder
that could not be removed printed that same sentence with "0 item(s)".) A folder that still
holds only this program's own things, because their removal failed, gets no line of its own.
What to do about a `LEFT:` line is in the last line, not in the `LEFT:` line: the installer's
uninstaller shows these lines when the program is about to be removed. It does not remove the
service (`--uninstall-service`, elevated) or the program's own folder. Exit codes: 0 nothing
that should have gone is left (what was kept on purpose does not count), 1 something could
not be removed (each listed with `LEFT:`), 2 a bad
command line.

### Building the installer (Phase 13, DESIGN D25)

```
powershell -ExecutionPolicy Bypass -File scripts\build-installer.ps1
```

It packs `build\release\winperf-mcp.exe` into `installer\out\winperf-mcp-setup-<version>.exe`
with Inno Setup 6.7.4. It downloads nothing: without that compiler, or with another version, it
stops with one sentence. Where the compiler comes from, how to check the download before
running it, and its licence are in `docs\DISTRIBUTION_NOTES.md`, section G. You do not need it
to work on the program: CI builds and tests the installer.

The installer never runs with administrator rights, so start it from an ordinary window. Its
silent switches, for scripts and tests: `/VERYSILENT /SUPPRESSMSGBOXES` with `/MODE=frontend`
or `/MODE=service`, `/PROCESSEVENTS=on` or `off`, `/CLIENTS=` a comma list of `claude-desktop`
and `antigravity` (or `none`), `/RESULT=` a file that receives the text of the last screen, and
Inno Setup's own `/LOG=`. A silent install with the service still shows Windows' prompt. If that
prompt is answered No on a first install, a person is asked what to keep; a silent install cannot
be asked, so it keeps the install for the AI assistant only and its first result line says so.
Nothing is ticked for a silent install: it edits only the apps named with `/CLIENTS=`. The
uninstaller (`unins000.exe` in `%LOCALAPPDATA%\Programs\winperf-mcp`) takes the same
`/VERYSILENT`, `/RESULT=` and `/LOG=`.

**A silent run shows none of the installer's own three message boxes**, with or without
`/SUPPRESSMSGBOXES` (since 2026-12-11; before that they were shown unless that switch was
given, and a script would have waited on them). What they would have said goes to the `/RESULT`
file and the log. **Inno Setup's own error box is another matter** (corrected 2026-12-12,
Phase 14; this page used to say "no window of the installer's own"): on a real file error
during the unpack (a file in use, a full disk), Inno Setup shows its error box in a silent run
too, unless `/SUPPRESSMSGBOXES` was given (its help, "Setup Command Line Parameters": "error
messages during installation are displayed"). So **a script always passes both switches,
`/VERYSILENT /SUPPRESSMSGBOXES`**; with `/VERYSILENT` alone it could wait on that box. CI
shows the first sentence for every state it can reach, and for an unpack that a test stops
after the service was removed (`/TESTFAIL=unpack-afterremoval`, test builds only); it has not
made a real file error happen, with or without the second switch (ROADMAP, Phase 13, "Recorded
from the installer's CI run"). **Started as administrator, Setup and the uninstaller refuse**: the refusal
is the only thing written, to those two places, and the run ends with exit code 1, for Setup
and for the uninstaller alike (Inno Setup's code for "did not start"; CI requires it on every
run). `unins000.exe` starts a copy of itself to
do the work, so wait for the `/RESULT` file, which is written last, not for the program you
started.

**The first line of the `/RESULT` file is the answer.** It is `INSTALLED`,
`INSTALLED` with a reason after it, `NOT FINISHED`, or for the uninstaller `REMOVED` with or
without things to know, or the refusal's own first line (`winperf-mcp Setup cannot continue as
administrator`, `The uninstaller was started with administrator rights...`). CI reads the
first line in every part.

**Setup's exit code summarises that result in a silent run, and only there** (Phase 14,
2026-12-12; until then a silent install that ended `NOT FINISHED` could exit with 0). In a
run with windows the exit code is not a result: the screen and the `/RESULT` file are, and
Setup ends with 0 whenever it ran to its last screen, as before. (A person reads the screen;
and what Windows does with a non-zero code from an installer a person clicked through has not
been checked. ROADMAP records that as a later decision. Inno Setup calls the script's function
in such a run too, and it returns 0: seen on the laptop, 2026-12-14, in Setup's log.) The rule in a silent run: **0 only
when the first line is one of the four finished results, 20 for every other first line**, by
Inno Setup's `GetCustomSetupExitCode`, which it calls only when Setup ran to completion and
would have ended with 0. Where Setup stops earlier it ends with a code of its own and never
asks the script. The test `installer_results` fails when a first line Setup can write is on
neither of its two lists, so a result added later cannot become 0 by accident. It also fails
unless the result's line about the skill is written once, between NEXT and FOR LATER, and
only when the run finished and Claude desktop is set up; CI's installer job reads that line
in a real result.

| Setup: the first line of the result | When | Exit code, silent | Seen |
|---|---|---|---|
| `INSTALLED` | everything asked for was done | 0 | CI |
| `INSTALLED - NO AI APP WAS SET UP` | no app was named | 0 | CI |
| `INSTALLED - ONE APP'S ENTRY WAS LEFT AS IT IS` | the app was left unticked on a change of place | 0 | CI |
| `INSTALLED - RESTART WINDOWS ONCE` | the service's token is not write-restricted until a restart | 0 | not seen: no PC has shown this state |
| `INSTALLED, WITH A PROBLEM` | the read-only check reported a FAIL, or could not be run | 20 | not seen |
| `NOT FINISHED - KEPT FOR THE AI ASSISTANT ONLY (A SILENT INSTALL CANNOT ASK)` | a first install, Windows' prompt answered No | 20 | CI (injected) |
| `NOT FINISHED` | to the service: the prompt answered No, or the service step failed | 20 | CI (both injected) |
| `NOT FINISHED` | "remove what was just installed" could not remove it | 20 | not seen |
| `REMOVED WHAT WAS JUST INSTALLED` | after a No, the person chose to remove (a run with windows; in CI by a test switch) | 20 | CI (test build) |
| `NOT FINISHED - CHOOSE WHAT TO KEEP` | a run with windows only, while the choice is open | 0 with windows | not seen (no run with windows in CI) |
| `winperf-mcp Setup cannot continue as administrator` | started with administrator rights | 1, Setup's own ("failed to initialize") | CI, the real setup too |
| `The background service was not removed: ...` / `could not be removed ...` | back to "AI assistant only", the service's removal refused or failing: stopped before the unpack | 7, Setup's own ("Preparing to Install" cannot proceed) | not seen for these two texts; 7 seen in CI for a failure injected at the same place |
| `NOT FINISHED` (the service was removed, the program then not unpacked) | the unpack did not happen | Setup's own: 3 seen in CI for the unpack stopped by a test switch; Inno Setup's help gives 4 or 5 for a real failure during the unpack | 3 in CI (injected); a real failure not seen |

Whether Inno Setup calls the function in a run with windows is not known from CI, where
every run is silent; the function writes a line to Setup's log each time it is called, so the
laptop's log will say. Any non-zero code means the install did not end as asked; a script
should treat a code it does not know the same way (Inno Setup's help says later versions may
add codes).

**The uninstaller's exit code does not tell a clean removal from one with something left:
the first line does.** The code is 1 when the uninstaller stops before removing anything of
its own (`NOT FINISHED`, a refusal) and 0 whenever it ran to its end, `NOT ALL REMOVED`
included. Since Phase 14 the result is in a fixed order with what could not be removed
first (`installer\code_uninstall.pas`; until then it was in the order things happened, under
a first line that began with `REMOVED`). It behaves the same silent or not, except that a
silent run shows no window and asks no question.

| Uninstaller: the first line of the result | When | Exit code | Seen |
|---|---|---|---|
| `REMOVED` | nothing of the program is left | 0 | CI |
| `REMOVED, WITH n THING(S) FOR YOU TO KNOW` | nothing failed; n counts what was kept on purpose and the file that goes at the restart | 0 | CI |
| `NOT ALL REMOVED - n THING(S) COULD NOT BE REMOVED` | something that should have gone is still there; n counts only that. The next line, "Also below: ...", names the other parts when there are any. The uninstaller removed itself | 0 | CI (run 49115307885) |
| `NOT FINISHED` | the service's prompt answered No, or the administrator step ended with an error and the service is still registered. What belongs to the account was already removed; the uninstaller stays | 1 | CI, both, by test switches |
| `The uninstaller was started with administrator rights...` | refused | 1 | CI, silent |
| (no result is written) | a run with windows, the opening question answered No | not known | not seen |

The parts under the first line, always in this order, a part left out when it is empty:

1. `COULD NOT BE REMOVED`
   - `ONE FILE COULD NOT BE REMOVED`: the administrator step ended with an error and the
     service is gone, so what stays is the file in Program Files. Seen in CI by the switch
     `/TESTFAIL=elevated-fail-service-gone`, which runs the step for real and then reads its
     code as 1; a real failure of the step is not seen.
   - each of the program's `LEFT:` lines, and under it what the person can still do when the
     program is gone (`LeftAdvice` in the script): the steps for an entry; a named folder to
     delete for the record, a log or an empty folder. The line about an entry is shown without
     its ending "(the reason is above)", since nothing is above it on that screen; what the
     program printed is in the uninstaller's log. Seen in CI for a log held open (Windows
     error 32). Not seen: an entry, the record (two lines), an empty folder.
2. `KEPT ON PURPOSE`
   - `KEPT: AN ENTRY THAT IS YOURS`, with the steps to remove it by hand (seen in CI).
   - the program's `KEPT:` line for a folder that holds items it did not create, and the
     folder's path (seen in CI, at the two larger text sizes too).
3. `ONE FILE REMAINS UNTIL WINDOWS NEXT RESTARTS` (seen in CI).

All three parts at once are seen in CI, in that order. The administrator step ends with 1 in
four ways (`svc_install.c`): the service could not be asked about, did not stop, or could not
be deleted, and then it is still there; or it was removed and a file stays. The uninstaller
tells them apart by whether the service is still registered (`ServiceInstalled`): still
there is `NOT FINISHED`, seen in CI by `/TESTFAIL=elevated-fail-service-stays` (the step is
not run, its code is read as 1), with the next run removing everything. A service that
Windows has only marked for deletion ends the step with 0, so that check is not reached.

Where the step's reason can be read: in a run with windows the step's console stays open on
an error and shows it, and the result says so. In a silent run the console closes with the
step and nothing keeps its lines (the script cannot read an elevated program's output, and
without `/LOG=` the uninstaller writes no log at all), so a silent result says that instead
and, when the service is still there, that the command in the result shows them. Both
`NOT FINISHED` texts say "What was kept on purpose or could not be removed is below" only
when a part follows (all seen in CI, silent; the texts of a run with windows are not seen).

Setup's "Remove what was just installed" reads the uninstaller's first line: `REMOVED...` is
done; `NOT ALL REMOVED...` gives Setup's `NOT FINISHED` with "What was just installed was
removed, except what the uninstaller lists below..." (seen in CI with a file held open at the
log's place; exit code 20 in a silent run); anything else gives the `NOT FINISHED` that names
Installed apps. The test `uninstaller_results` fails when the uninstaller can write a first
line that is not on its list, when the program stops writing a line the uninstaller gives
advice for, or when the program writes `LEFT:` or `KEPT:` in a new place. It also fails
unless the first window says to close the AI apps completely and why, and unless "Usually the
app was running: close it completely first." stands under a `LEFT:` line about an entry and
nowhere else (a kept entry gets the same steps without it). No run leaves an entry because
an app is running: that is seen on a real PC only.

**CI's `installer` job** (only when a pull request changes `installer/` or the workflow, and on
a tag or a manual run) gets the pinned compiler, proves it genuine three ways, builds the
program twice as a debug build (an older version and this one) and runs the test installer
silently: refuse when elevated; each install and its removal; the same install again; changing
the install both ways, including a prompt answered No, a failed step and a failure after the
service is removed (those three are injected, since a runner cannot answer a prompt); and an
upgrade over the older build. Windows' record of network connections is read for the compiler,
every setup and uninstaller run and the program, with one deliberate connection as a control;
any connection fails the job. That auditing is switched on only on CI's runner. The job also
checks the pages' layout: the test installer is compiled at the normal text size and at two
larger ones (`scripts\build-installer.ps1 -Test -BigFont 14` and `18`, about what a display set to
150% and 200% shows), and each reports whether any text is cut off, any control overlaps another
or runs off its page. It cannot see a real display, other fonts or a person's own text settings;
those are checked by eye on a PC. A second job,
`installer_release`, builds the real installer from the release build, checks that the
test-only switches are not in it, and keeps the unsigned file with the run for 14 days. It also
runs the signing self-test described under "Signing a release".

### Signing a release (Phase 13, DESIGN D25; CI only, a tag's run only)

Nothing is signed on a PC, and nothing here needs a password or a key: none exists. CI's job
`release_signed` runs only for a tag, after every other job is green. It signs
`winperf-mcp.exe`, then builds the installer with signing switched on inside the compiler, so
that Setup, the uninstaller and Setup's temporary copies are all signed (signing the finished
installer by hand would leave the last two unsigned, and Smart App Control blocks an unsigned
program outright). It checks every signature and keeps the signed files with the run for 14 days.

What the job refuses or checks, in order:

1. The tagged commit must be on `main` (it went through a pull request and CI). Before any sign-in.
2. The program must be the very file the other jobs built and tested in the same run (same SHA-256).
3. The five secrets must be there and shaped as expected. No value is printed. (Six until
   Phase 14: `AZURE_SUBSCRIPTION_ID` was checked and used nowhere.) They belong to the
   environment `signing`. A wrong one is corrected there; a failed signing run is not run
   again: its log is read, and an rc gets a new rc tag. In this job's log the program's name
   reads `***`: one secret's value equals it, and GitHub hides a secret's value wherever it
   is printed.
4. Microsoft's signing library is downloaded at a pinned version; its SHA-256 and its own
   publisher signature are checked.
5. After signing, for the program and the setup: valid signature, publisher as expected, RSA
   key, timestamp present, the program still answers as before, the setup still refuses when
   elevated. If any of these fails, the signed files are not kept.

Signing contacts Microsoft (the sign-in, the signing service, the timestamp server
`http://timestamp.acs.microsoft.com`) and NuGet (the library), in that one job. The installer
and the program a person runs contact nothing (the program with its one optional network
test off, as installed); the `installer` job's audit proves that on the unsigned build of the
same code. The certificates last three days, so the timestamp is what
keeps a signature valid afterwards.

**From 0.14.0 the job runs in the GitHub environment `signing`** (DESIGN D25): it waits for
the owner's approval of that run, and the credential in Azure names the environment, not a
tag. The steps below are as they were run for 0.13.0's rc tags, with what changes marked.
The new form first ran for `v0.14.0-rc1` on 2026-12-14 (run 49281966815). Administrators
may not bypass the environment's rules: GitHub ticks that setting by default when an
environment is made, and it is unticked, so the owner's own run waits for approval too.

**The owner's part, for each tag that is to sign** (the first-time set-up is in
`docs\DISTRIBUTION_NOTES.md`, section D):

1. In Azure, in the app registration `winperf-mcp-ci-signing`: Certificates & secrets, Federated
   credentials, Add credential. Scenario "GitHub Actions deploying Azure resources"; the
   organization and repository with their numeric IDs; entity type Tag; the exact tag name.
   Azure does not match patterns for tags, so each tag is named. (From 0.14.0: entity type
   Environment, the name `signing`. Azure accepted it at the first try, 2026-12-14.)
2. Put the tag on a commit of `main` and push it:
   ```
   git checkout main
   git pull
   git tag v0.13.0-rc1
   git push origin v0.13.0-rc1
   ```
3. When the run has finished, **delete that tag's federated credential** (the same tab, the
   credential's row, Delete). The tag can then never sign again, whatever happens to the
   repository or the workflow later; and an app registration holds at most 20 of them.
   (From 0.14.0 the credential names the environment, and deleting it after each signing
   means that between releases nothing can sign at all.)

**The draft of a release** (Phase 14). After the signing job, `release_draft` attaches five
files to a draft release (three until 0.14.0): the signed setup,
`winperf-diagnostics-skill.zip`, the bundle `winperf-mcp-<version>.mcpb` with the same signed
program in it, the MCP Registry's `server.json` for that bundle, and `SHA256SUMS.txt`, which
lists the other four; with notes made from the changelog's section for the version
(`installer\ci\draft-release.ps1`). It is the only job with `contents: write`. It stops
before anything exists unless the setup's SHA-256 is the one the signing job gave, the
zip's the one `installer_release` gave and the bundle's the one `release_bundle` gave.
(`release_bundle`, a tag-only job without a secret, packs the bundle from the signed program
after proving by SHA-256 that it is the signing job's.) Nothing in the workflow talks to the
registry: publishing `server.json` there is the owner's step by hand, never for a release
candidate. It never publishes: the owner replaces the
publisher's placeholder in the notes, reads them as GitHub shows them, and publishes by hand
after the gate. On every pull request that builds the installer, `installer_release` runs
the same script as a dry run on its own unsigned files.

**What the first tag in the public repository showed** (`v0.14.0-rc1`, 2026-12-14, run
49281966815, green; its log was read against each line):
- the signing job waited for the owner's approval;
- the subject GitHub presents to Azure for an environment's job names the environment, and
  Azure accepted it with a credential of entity type Environment;
- the signing job's new output (the signed setup's SHA-256) reached `release_draft`;
- the two artifacts reached `release_draft` (the signed files; the skill's zip);
- `gh release create --draft --verify-tag` worked with the workflow's token and
  `contents: write`;
- the draft was read back (`gh release view --json`), and names and sizes agreed;
- the draft's page is marked as a pre-release and "not for installing"; signed out, it is
  not there;
- the skill's zip, rebuilt from the tag on the owner's PC, has the SHA-256 beside its name in
  the draft's `SHA256SUMS.txt`.

**What 0.14.1's release candidates showed** (`v0.14.1-rc1`, run 49791952906, and
`v0.14.1-rc2`, run 49825615684, both 2026-12-16 and green): the signing job's second output,
the signed program's SHA-256, reached `release_bundle`; that job packed the bundle only
after finding the program to be the signed one; `release_draft` took the three jobs' files,
found each to be the verified one, and left a draft with five files, read back by name and
size. Each candidate's bundle was downloaded from its draft and its manifest accepted by the
bundle tool's `validate` outside CI. The final tag `v0.14.1` (run 50084142861, 2026-12-17)
gave the same, with a draft that is not a pre-release. The skill's zip of `v0.14.1-rc2` and
that of `v0.14.1` hold the same `SKILL.md` and differ in SHA-256: each entry of the zip is
dated by the tagged commit.

**Publishing to the MCP Registry** (0.14.1, 2026-12-17; by the owner's hand, after the
release was published; no workflow does it). What is published is the release's own
`server.json`, downloaded from the release and compared with its line in `SHA256SUMS.txt`
first; never a release candidate's. A published record is immutable and is never removed:
a mistake is a new version.

- The tool is the registry's `mcp-publisher`, from the releases of
  `github.com/modelcontextprotocol/registry`: a named release at least a day old (v1.8.34),
  into a folder of its own, not on the PATH. It is not signed (`NotSigned`).
- Its check: the archive's SHA-256 read three ways (`Get-FileHash`, GitHub's digest for
  the asset, the release's checksums file). `gh attestation verify` finds nothing for it
  (HTTP 404), so the release's `.sigstore.json` bundle was verified before unpacking, on
  the same bytes, with sigstore-python 4.6.0 in Claude's sandbox:
  `sigstore verify identity --offline --bundle <bundle> --cert-identity
  "https://github.com/modelcontextprotocol/registry/.github/workflows/release.yml@refs/tags/v1.8.34"
  --cert-oidc-issuer "https://token.actions.githubusercontent.com" <archive>`, which
  printed "OK". It checks the certificate's chain to Sigstore's trust root, the identity,
  the transparency log's inclusion proof and signed checkpoint, and the signature. The
  trust root was the verifier's embedded copy, its SHA-256 equal to
  `targets/trusted_root.json` of `sigstore/root-signing` that day. The limit: no update of
  the trust root through TUF and no comparison with the live log (the sandbox cannot
  reach Sigstore's server).
- The steps: `mcp-publisher validate`; `mcp-publisher login github` (GitHub's device flow;
  the application is "MCP Registry Login (Prod)", a GitHub App); `mcp-publisher publish`;
  the registry's answer fetched from
  `https://registry.modelcontextprotocol.io/v0.1/servers?search=<name>` and compared field
  by field with `server.json`; `mcp-publisher logout`; the application's authorization
  revoked on GitHub.
- What 0.14.1's run showed: "server.json is valid"; "Successfully published"; one server
  in the answer, its `server` object equal to the release's `server.json`, status active.

**Still not shown by any run:**
- that the environment refuses a run that is not for a `v*` tag: the rule is set, and
  nothing has tried it;
- that `release_draft` does not run when the signing job refuses a tag whose commit is not
  on `main`: read from the workflow only (the refusal itself is shown by every run's
  self-test);
- immutable releases: what is locked when the owner publishes.

**Rebuilding the skill's zip from a tag, to compare it with the release's.** The same tree
gives the same bytes: each entry is dated with the commit's time, and the text is stored as
it is, not compressed. Windows PowerShell 5.1, which packs the release, wraps the stored
text in 5 bytes, so the zip is the skill's file plus 159 bytes (seen on 0.14.0's zip: 13,165
and 13,324).
In a clone, with the tag checked out, in Windows PowerShell:
```
git checkout v0.14.0
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package-skill.ps1 -Out build\skill\winperf-diagnostics-skill.zip
```
The last line it prints holds the SHA-256, which must be the one beside
`winperf-diagnostics-skill.zip` in the release's `SHA256SUMS.txt`. Use Windows PowerShell
(`powershell`), which is what packs the release; whether PowerShell 7 writes the same bytes
is printed by CI's build job and not relied on.

Every run also proves the mechanics without signing anything real: `installer_release` signs
with a throwaway certificate made on the runner, lets the compiler sign Setup and the
uninstaller, installs, checks the installed uninstaller's signature, and checks that a commit
that is not on `main` is refused. Nothing from that is kept.

### Making a diagnostics file (Phase 13, DESIGN D23)

For a bug report. One line at a time; the file must not exist yet:

```
& "$env:LOCALAPPDATA\Programs\winperf-mcp\winperf-mcp.exe" --diagnostics "$env:TEMP\winperf-diagnostics.txt"
powershell -ExecutionPolicy Bypass -File scripts\diagnostics-check.ps1 -File "$env:TEMP\winperf-diagnostics.txt"
notepad "$env:TEMP\winperf-diagnostics.txt"
```

The first line calls every tool once (about 20 seconds) and writes the file; it sends nothing.
The second searches the file for this PC's names, full SIDs, e-mail, IPv4 and hardware
addresses and unmasked user folders, and prints counts only: every count should be 0. The
third is for reading it, which the file's first line asks for.

The front-end's own log is `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log` (DESIGN D24): at most
256 KiB, with one older file `frontend.log.1`; for this account only. To keep none, add
`--no-log-file` to the program's entry in the AI app. The tests and `tests\oracle\call_tool.mjs`
pass `--no-log-file` themselves, so running them adds nothing to it.

What the file holds, and what it leaves out, is in DESIGN.md D23 and PRIVACY.md ("Before you
share output"). Run from an account that cannot read `C:\ProgramData\winperf-mcp\logs`, the
file says the service's log was not readable and holds the rest. Exit codes: 0 written, 1 a
step failed, 2 a bad command line, 3 refused because the file exists.

### Enabling `network_latency` (Phase 11, DESIGN D21)

The one tool that sends traffic is off until its flag is in a client's server configuration.
Enabling it is the owner's step. **What it does:** the client's server lists `network_latency`,
which sends at most 40 small ICMP echo requests per call: to each interface's default gateway,
and, with `--ping-public`, to that one address. Nothing else changes; the service is not
involved and is not reinstalled.

1. Quit the client (Claude desktop: the tray icon's Quit; `Get-Process claude*` prints nothing).
2. Open its configuration (Claude desktop, Microsoft Store install):
   `notepad "$env:LOCALAPPDATA\Claude-Data\claude_pzs8sxrjxfjjc\claude_desktop_config.json"`
3. Add the options to the server's `args`, before `--log-file`. Gateways and one public host:

   ```json
   "args": ["--stdio", "--log-level", "debug", "--enable-ping", "--ping-public", "1.1.1.1",
            "--log-file", "C:\\Users\\<user>\\AppData\\Local\\winperf-mcp\\claude.log"]
   ```

   Gateways only: `"--enable-ping"` alone. The address is the owner's choice (TOOLS.md, section
   14, lists examples and their terms); 1.1.1.1 is what the owner chose for Phase 11.
4. Save, start the client, and check: `server_info`'s `active_tests.network_latency.enabled`
   is true. A bad address stops the server at start (the client shows it as failed; its log
   names the reason).

**Undo:** quit the client, remove `"--enable-ping"` (and `"--ping-public", "<address>"`) from
`args`, save, start it again: the tool is no longer listed, and `active_tests` says
`"enabled": false`.

## The service (Phase 6)

The service is optional. Without it, every tool works in-process as before. With it, the
same tools see what an elevated run sees (service processes' details, every service's
configuration), without a prompt. `history` (Phase 6, second part) needs it. The design and
its decisions: DESIGN.md D14-D19.

Install and uninstall are command-line actions of the exe itself, run by you from an
**elevated** Windows PowerShell 5.1 (Run as administrator). They are never MCP tools.
Every change prints one line; a failure undoes, in reverse order, what that run created.

### Install

One line at a time, after a successful `scripts\build-all.ps1`:

```
cd D:\download\mcpperf
build\release\winperf-mcp.exe --install-service
```

What it changes, and the undo for each:

| Change | Undo |
|---|---|
| Creates `C:\Program Files\winperf-mcp\` (it inherits Program Files' access list: only administrators, SYSTEM and TrustedInstaller can change it). If the folder already exists, it must pass the same check, or install stops before changing anything. | `--uninstall-service` |
| Copies this exe there as `winperf-mcp.exe`, through `winperf-mcp.exe.new` and a byte-for-byte comparison | uninstall deletes the file |
| Registers the service `winperf-mcp`: `"C:\Program Files\winperf-mcp\winperf-mcp.exe" --service` (quoted), LocalSystem, automatic delayed start, restart after 60 s on a crash (twice a day), privileges `SeChangeNotifyPrivilege` only, write-restricted service SID. All of it lives in `HKLM\SYSTEM\CurrentControlSet\Services\winperf-mcp`. | uninstall deletes the service, which removes that key |
| Writes `Parameters\AllowedUserSid` in that key: the only account the pipe accepts, with SYSTEM. **Since 0.13.0 it is the person signed in to the Windows session the command runs in** (DESIGN D15), so when you elevate with a separate administrator account, your own account is still the one allowed; `--allow-user DOMAIN\name` names another one. With nobody signed in to the session (CI, some remote shells) it is the command's own account, as it always was before 0.13.0. The output says it in words, masked: "Allowed to connect: the person signed in to this Windows session (`*\*`, `S-1-5-21-*-1001`) and Windows itself.", then how to check (`whoami /user` in a terminal that is not elevated: its SID ends with the same number), and a note when the command ran as another account than the one signed in | removed with the key |
| Creates `C:\ProgramData\winperf-mcp\logs\` with its own access list (nothing inherited): SYSTEM and Administrators full control, the service's SID modify, your account read | uninstall deletes both folders and the logs |
| **Phase 7 (D20): the process-event switch**, `Parameters\ProcessEvents` (REG_DWORD, 1 on, anything else or absent off). `--process-events on\|off` given with `--install-service` sets it and says so; without it, an existing value is kept; with none (a new install, or a service from before process events), the default **off** is applied (since 0.13.0; it was on before) and the output says which case it was. When on, the output names what that enables: the ETW session `winperf-mcp-procevents` (process starts and exits only) and the one permission below, and prints the command to turn it off. | `--process-events off`, or uninstall (removed with the key); a failed install puts the old value back |
| **Phase 7 (D20), only when process events are on** (`Parameters\ProcessEvents` = 1): grants `NT SERVICE\winperf-mcp` rights on this program's own trace session, one value `f7188795-0df9-4ee9-912e-66a0c80fc2ad` under `HKLM\SYSTEM\CurrentControlSet\Control\WMI\Security` (the rights: COLLECTOR_NOTES 19). The descriptor is printed before and after. With process events off, an earlier grant of ours is removed. No other ETW permission is changed. | uninstall removes that value (`--etw-access remove` does too) |

It does not start the service, touch the firewall, add a scheduled task or a Run key, or
change any account, group or policy.

### Process events on or off, without reinstalling

From an elevated terminal (never an MCP tool):

```
build\release\winperf-mcp.exe --process-events on
build\release\winperf-mcp.exe --process-events off
```

- **on:** writes `ProcessEvents` = 1, grants the session permission (descriptor printed before
  and after), asks the running service to read the switch again (control code 200, no
  restart: the history ring is kept), then waits up to 30 s for the service to report the
  session running or failed.
- **off:** writes `ProcessEvents` = 0, asks the service to read it again, waits up to 30 s for a
  confirmed stop, and only then removes the permission. A stop not confirmed keeps the
  permission and prints the command to remove it later (`--etw-access remove`).
- Each change is printed with its undo (the other command). Already on, or already off,
  changes nothing and says so. With the service stopped, only the switch and the permission
  change; the service reads the switch when it starts.
- The state comes from the service's own report in its pipe greeting (what `server_info`
  shows). If the pipe refuses (an elevated terminal signed in as another account than the
  service's allowed user) or cannot be reached, a session query by exact name is used
  instead, worded as "a session named winperf-mcp-procevents is present / absent", since
  presence does not prove events are delivered. The source is printed.
- Every run ends with the resulting state in three lines: the `ProcessEvents` value, whether
  the permission is present, and the session state with its source.

Exit codes:

| Code | Meaning |
|---|---|
| 0 | done, or already in the state asked for |
| 1 | Windows refused a step (the registry, the permission, the control code); the step and its error are printed |
| 2 | usage error (as for every option) |
| 3 | not elevated: nothing changed |
| 4 | on: the service reports that the session failed to start (the Windows error and the step are printed; it retries every 10 minutes) |
| 5 | on: neither running nor failed within 30 s (the service log says what happened) |
| 6 | off: the stop was not confirmed within 30 s; the permission is kept |
| 7 | the service is not running: only the switch and the permission changed |
| 8 | the service is not installed: nothing changed |

`--etw-access show | grant RIGHT... | remove` (elevated; never an MCP tool) shows or changes
only that one permission, printing the descriptor before and after. RIGHT is one of
`create_realtime`, `access_realtime`, `query`; `grant` first removes our earlier grant, so the
result is exactly the rights named.

Then:

```
Start-Service winperf-mcp
```

`--install-service --start` does both in one command (the installer uses it). If the service
then does not start, the command exits 1 and says so; nothing is undone, and the service is
left registered and stopped. `--wait-on-error` is for the installer's own console window: on
a failure it waits for Enter, and only when the input is a console's keyboard, never with a
pipe, a file or no console (a script, CI, a silent install). Whether the
service's restrictions are in force is checked, not assumed: run `--verify-install`
(DESIGN D14 says what Microsoft documents and what was measured). The service's log is
`C:\ProgramData\winperf-mcp\logs\service.log` (you can read it without elevation). Its
first lines show the privileges its token holds and whether the token is write-restricted.

**Updating after a rebuild:** run `--install-service` again. It stops the service, checks
the folders, replaces the exe, updates the settings and starts the service again if it was
running. Reinstall the client copy too (`scripts\build-all.ps1 -Install`): the front-end and
the service must be the same build (D17), or every call runs in-process, and `server_info`
says why. Quit the clients first. Without `build-all.ps1`, a plain copy does the same as
`cmake --install` (measured 2026-11-29):

```
Copy-Item build\release\winperf-mcp.exe "$env:LOCALAPPDATA\Programs\winperf-mcp\winperf-mcp.exe"
```

**Is it working?** `build\debug\winperf-mcp.exe --probe-pipe` prints what the front-end
finds (`running`, the session, pid, owner and build). `server_info` shows the same in
`data.service`, and every other tool's `via_service` says where it ran.

**Does the service run the build under test?** The build identity (D17) is a hash of the
sources and schemas, so any code change gives a new one: after a rebuild, reinstall the
service and the client copy together, or every call runs in-process. The manual
equivalent of CI's check, in a normal terminal after `--install-service` and
`Start-Service`:

```
node tests\oracle\call_tool.mjs build\release\winperf-mcp.exe server_info
node tests\oracle\call_tool.mjs build\release\winperf-mcp.exe history
```

The first must show `"state": "running"` under `service` and the same `build_id` under
`server` and `service`; the second must show `"via_service": true`. A debug build of the
same sources has the same identity, so `build\debug\winperf-mcp.exe` works there too.
`build\<preset>\generated\tools\build_id.txt` lists every hashed file with its own
hash: compare two builds' copies to see what differs.

### Norton

These are from Norton's community forum, not Norton's documentation, so take them as what
**may** happen. The exe is unsigned and has no reputation yet:

- **Auto-Protect** scans every new `.exe` on this PC. It may flag the copy in Program Files
  and quarantine it. `build\` is excluded from scanning here; Program Files is not.
- **Data Protector** may block an unknown program's actions: the copy into Program Files,
  or the service's first write to its log.
- **Behaviour protection** may report an unknown program registering a service.

If a step fails, install undoes what it did and says so. Look in Norton > Security History
for the block. Your choices:

- **Never** turn off Auto-Protect, Data Protector or behaviour protection to make this work.
  Nothing in this project asks you to.
- If Norton quarantined the file, restore it. Then, in Norton's own settings, add **one**
  exclusion for the one installed path, `C:\Program Files\winperf-mcp\winperf-mcp.exe`: a
  Data Protector process exclusion and/or a scan exclusion. That is your choice to make;
  no command here makes it.
- Or avoid the self-copy. Copy the exe yourself from the same elevated terminal, then
  install from the installed copy, which sees it is already in place and skips the copy.
  (`Copy-Item` rather than `cmake --install`: a plain terminal has no `cmake` on PATH.)

  ```
  New-Item -ItemType Directory -Force "C:\Program Files\winperf-mcp"
  Copy-Item build\release\winperf-mcp.exe "C:\Program Files\winperf-mcp\"
  & "C:\Program Files\winperf-mcp\winperf-mcp.exe" --install-service
  ```

### History: what the log shows (Phase 6, part 2)

The service samples from the moment it reports running. Its log
(`C:\ProgramData\winperf-mcp\logs\service.log`, readable without elevation) has:

- one line at start: `history: started; 2087.4 cycles/us ..., ring 3045376 bytes, system
  every 1 s, processes every 10 s` (the cycle rate is measured, never assumed);
- every 10 minutes, a `history budget:` line: the sampler's cost by cycles and the whole
  process's by `GetProcessTimes`, both for the window and since start; the process
  interval and the predicted cost; dropped events and overwritten rows; then memory:
  private bytes, the bytes our own code holds (now, and the lowest this window), every
  heap's allocated and committed bytes summed, with the default heap and the largest other
  heap, and private bytes outside heaps (COLLECTOR_NOTES 22), the number of calls in the
  window, the alarm that applies (24 MiB, or 48 MiB once a GPU
  vendor library is loaded) and, from 90 minutes after start, the growth per hour fitted
  over windows without calls only. It says WARN if the cycle rate looks wrong, if private
  bytes pass the alarm, or if they grow faster than 256 KiB an hour while quiet (DESIGN.md
  section 4).

Read them, unelevated:

```
Select-String -Path C:\ProgramData\winperf-mcp\logs\service.log -Pattern "history budget|history: started" | Select-Object -Last 20
```

`--dump sampler` measures what one sampler tick costs on this PC (TOOLS.md); it is how the
10 s process interval was chosen (COLLECTOR_NOTES 18).

If Sleep from the Start menu turns the screen off but the PC keeps running, `history` shows
no gap at all. `powercfg /requests` (elevated) names what holds the PC in away mode; on the
owner's PC it was the Logitech G HUB agent (FINDINGS 2a). The service makes no power
request.

### Uninstall

From an elevated terminal, from either copy:

```
build\release\winperf-mcp.exe --uninstall-service
& "$env:ProgramFiles\winperf-mcp\winperf-mcp.exe" --uninstall-service
```

The first, from another copy than the installed one, removes everything at once and exits 0.
The second is what an installed PC has (DESIGN D24: with the service there is one copy, in the
Program Files folder). A running program cannot delete its own file, but Windows lets it be
renamed. So that copy removes everything else at once, renames its own file to
`winperf-mcp.exe.removed-` plus eight random hex digits in the same administrators-only
folder, and asks Windows (`MoveFileExW`, `MOVEFILE_DELAY_UNTIL_REBOOT`) to delete the renamed
file, and then the folder, at the next restart. It names the file and says that until then
nothing starts it and only administrators can change it. It exits 0.

- **Windows may report that a restart is pending** to other installers until you restart.
- **Installing the service again before a restart is safe**, and is an ordinary install: it
  writes a new `winperf-mcp.exe` and neither reads nor edits Windows' list of pending
  requests. At the restart the old renamed file is deleted; the folder's request does nothing,
  because Windows removes a folder then only if it is empty.
- **A later uninstall, from either copy, deletes a leftover renamed file itself**: its program
  has ended by then.
- **Exit 1** when a file stays for good: the rename or a request was refused. The line starts
  with `LEFT:` and says what to delete by hand, as `--uninstall-user` does.

It stops the service (30 s at most), deletes it, stops a process-event session that a crash
left behind (only by its exact name, `winperf-mcp-procevents`; Phase 7, D20), removes the
session permission, and deletes only the files this program
creates: `winperf-mcp.exe` (and a leftover `.exe.new`), `service.log`, `service.log.1`, then
the folders if they are empty. Anything else in them is left in place and counted in the
output. It ends with the checks to run yourself:

```
sc.exe query winperf-mcp
Test-Path "C:\Program Files\winperf-mcp"
Test-Path "C:\ProgramData\winperf-mcp"
Test-Path HKLM:\SYSTEM\CurrentControlSet\Services\winperf-mcp
reg query HKLM\SYSTEM\CurrentControlSet\Control\WMI\Security /v f7188795-0df9-4ee9-912e-66a0c80fc2ad
logman query -ets | findstr winperf-mcp
```

Expected: error 1060 (the service does not exist), then `False` three times, then `reg`
saying it was unable to find the value (Phase 7, D20: the trace-session permission), then
nothing from `logman` (no session of ours left). If
`services.msc` is open, Windows deletes the service only once it closes, and uninstall says
so.

### Checking the refusal with a second account (Phase 6, Part C)

The pipe must refuse every account but yours. The check (2026-11-29) used a temporary
standard account signed in with fast user switching. Windows leaves more behind than the
account itself, so the cleanup has six parts. All in an elevated terminal; `$sid` is the
account's SID, saved when it was created:

```
$sid = (Get-LocalUser wptest2).SID.Value
```

1. Sign the account out: Task Manager started from the elevated terminal (`taskmgr`),
   Users, right-click it, **Sign out**. (`quser` and `logoff` are not in every edition;
   Disconnect keeps its programs running.) Check that nothing of it runs:
   `Get-Process -IncludeUserName | Where-Object UserName -like '*\wptest2'`.
2. The profile, folder and ProfileList entry together, as Windows does it:
   `Get-CimInstance Win32_UserProfile | Where-Object SID -eq $sid | Remove-CimInstance`.
3. The account: `Remove-LocalUser -Name wptest2`.
4. OneDrive's three per-user scheduled tasks, named with the SID:
   `Get-ScheduledTask | Where-Object TaskName -like "*$sid*" | Unregister-ScheduledTask -Confirm:$false`.
5. What the profile removal could not delete: `cmd /c rd /s /q C:\Users\wptest2` (`rd`
   does not follow the profile's junctions; `Remove-Item` in PowerShell 5.1 can).
6. With Norton, `AppData\Roaming\Norton` stays: Norton's self-protection refuses even an
   administrator. To remove it, turn off Norton Product Tamper Protection for 15 minutes in
   Norton's settings, run the `rd` again, and turn it back on. Or leave it: a few KB that
   nothing uses (the owner left both, 2026-11-29).

Checks, each `False` or nothing: `Get-LocalUser wptest2 -ErrorAction SilentlyContinue`,
`Test-Path "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList\$sid"`,
`Get-ScheduledTask | Where-Object TaskName -like "*$sid*"`, `Test-Path C:\Users\wptest2`
(`True` while the Norton folder stays).

CI runs the same refusal without a second sign-in: it installs the service for another
account and checks that the elevated runner itself is refused, then LOCAL SERVICE and
NETWORK SERVICE (`.github/workflows/ci.yml`, job `service`).
