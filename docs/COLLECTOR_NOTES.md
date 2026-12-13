# Collector notes

Windows APIs the collectors use, with sources, in the same spirit as
`docs/PROTOCOL_NOTES.md`: layouts and behaviour are written from documentation and checked
by the compiler where possible, not from memory.

## 1. Processes and threads: `NtQuerySystemInformation(SystemProcessInformation)`

Source: Microsoft Learn, "NtQuerySystemInformation function (winternl.h)",
`https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation`
(read 2026-11-26).

- Class 5, `SystemProcessInformation`. The buffer holds one `SYSTEM_PROCESS_INFORMATION`
  per process, each "immediately followed in memory by one or more
  `SYSTEM_THREAD_INFORMATION` structures" for its threads. The next process starts at the
  current one plus `NextEntryOffset`; the last has `NextEntryOffset` 0.
- If the buffer is too small the call fails and `ReturnLength` gives the size needed.
  (The page does not name the status; ours is `STATUS_INFO_LENGTH_MISMATCH`,
  `0xC0000004`, from the SDK's `ntstatus.h`.) We grow the buffer by the returned size plus
  256 KiB, at most five times.
- The page says there is no import library and to use `GetProcAddress` on `ntdll.dll`,
  and that the function "may be altered or unavailable in future versions of Windows".
  We look it up at run time; if it is missing the collector fails with an I/O status.
- The public header names only some fields and hides the rest in `Reserved` arrays. Our
  own struct (`src/core/proc_snapshot_win.c`) names them; compile-time asserts check
  every field the public header *does* name sits at the same offset, and the sizes match
  (0x100 and 0x50 bytes on x64). The fields we read from the reserved parts:

  | Field | Public header | Meaning |
  |---|---|---|
  | `WorkingSetPrivateSize` | `Reserved1[48]`, bytes 0–7 | private working set, bytes |
  | `CreateTime`, `UserTime`, `KernelTime` | `Reserved1[48]`, last 24 bytes | 100-ns units |
  | `InheritedFromUniqueProcessId` | named in the docs page, `Reserved2` in older SDKs | parent pid |
  | `Read/Write/OtherTransferCount` | `Reserved7[6]`, items 3–5 | bytes of I/O since start |
  | thread `KernelTime`, `UserTime`, `CreateTime` | `Reserved1[3]` | 100-ns units |
  | thread `ContextSwitches` | `Reserved3` | 32-bit counter |

- Works unelevated and returns every process, including other users' and protected ones,
  because nothing is opened. So this collector has nothing to report in `degraded[]`.
- Process CPU times include threads that have already exited. Context switches exist only
  per thread, so a process's switch rate covers the threads alive at the end of the window.
- pid 0 (the Idle process) has no image name; we call it `System Idle Process`, like
  Task Manager. Its CPU time is idle time.
- **Thread identities are not always unique.** On the owner's 24-thread machine the Idle
  process reports 72 threads, of which 24 (one per logical processor) have tid 0 and
  create time 0; the other 48 have unique tids. Observed 2026-11-26 on the owner's first
  run: matching the tid-0 threads anyway paired the wrong ones (`hottest_thread_pct`
  369 850, 3.4e10 context switches/s). After the fix: `threads_without_baseline` 24,
  `hottest_thread_pct` 0.0, `ctx_switches_per_s` 3.0, `counters_went_backwards` false. `proc_delta.c` now leaves out
  any thread whose tid + create time is shared, in either snapshot, and counts it in
  `threads_without_baseline` (regression test `test_shared_thread_identity`).

## 2. Window timing

- `QueryPerformanceCounter` / `QueryPerformanceFrequency`: a monotonic counter, frequency
  fixed at boot. Read immediately before and after each snapshot call; the snapshot's
  time is the midpoint, and `snapshot_call_ms_*` reports the call's length.
- `GetSystemTimePreciseAsFileTime` (wall clock, same epoch and unit as process create
  times) is read before the call and only used to decide whether a process or thread was
  created after the first snapshot.
- `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` gives the logical processor count used
  for `cpu_pct_total`.

## 4. PDH (performance counters)

Sources (read 2026-11-26): Microsoft Learn, "PdhAddEnglishCounterW function (pdh.h)" and
"PdhGetFormattedCounterArrayW function (pdh.h)". Library `pdh.lib`.

- `PdhAddEnglishCounterW` takes the English (language-neutral) path; `PdhAddCounter` would
  need the localized one. Available since Windows Vista.
- **A path with an instance that does not exist is accepted** (ERROR_SUCCESS), because the
  instance may appear later. So "added" does not mean "has data": we report what the read
  returns, per counter, and a counter with no data or a refused path goes to `degraded[]`
  with its PDH status.
- `PdhGetFormattedCounterArrayW` (wildcard instances): call with a NULL buffer and size 0,
  get `PDH_MORE_DATA` and the size, allocate, call again. Instance name strings live inside
  the same buffer. Each value has its own `CStatus`; we accept `PDH_CSTATUS_VALID_DATA` and
  `PDH_CSTATUS_NEW_DATA`.
- Values above 100 are capped unless `PDH_FMT_NOCAP100` is passed; we always pass it
  (`% Processor Performance` exceeds 100 under turbo).
- Rate counters need two `PdhCollectQueryData` calls; values read after the second cover
  the time between them. Raw counts (the memory list byte counters) need one.
- `\Processor Information(*)` instances are `group,number` (`0,5`), plus `_Total` and one
  `group,_Total` per processor group, which we skip.
- **Short windows are noisy.** PDH processor times and `GetSystemTimes` both advance at
  the ~15.6 ms clock tick, not continuously. Measured 2026-11-27: the two machine totals
  differ by up to about 2 points over 500 ms windows (once 5.3) and under 0.6 over 2 s
  windows (`docs/ORACLE.md`). Per-core figures, with one processor each, are noisier
  still. Phase 4's `cpu_core_activity` (minimum window 1 s) should say so in its
  description.
- **Cost.** Opening a query and adding counters takes 100+ ms of CPU (measured: `--dump
  system` 0 → 188 ms with one PDH query added). So queries are opened before a window, never
  between two readings that must be simultaneous, and Phase 3 keeps them open.
- Observed on the owner's i7-13700F (2026-11-26): all 14 Processor Information counters
  present, including the three C-states; `% Processor Performance` about 230 on cores
  0–15 and about 175 on 16–23, i.e. roughly 4.8 GHz and 3.7 GHz against the 2.1 GHz
  nominal `Processor Frequency` — matching the 8 performance cores (16 logical) and 8
  efficiency cores.

## 5. Event logs (wevtapi)

Sources (read 2026-11-26): Microsoft Learn, "EvtQuery function (winevt.h)", "Consuming
Events" (the XPath subset), "EvtRender function", "EvtFormatMessage function". Library
`wevtapi.lib`.

- `EvtQuery(NULL, channel, xpath, EvtQueryChannelPath | EvtQueryReverseDirection)`, one
  query per log: a compound XPath over 20 expressions, or a query over several sources,
  needs a structured XML query instead, which we avoid.
- The XPath uses only the documented forms: `(Level=1 or Level=2 ...)` and
  `TimeCreated[timediff(@SystemTime) <= N]`, N in milliseconds (timediff without a second
  argument compares with the current system time). The page does not document
  `Provider[@Name=...]`, so **provider filtering is done after reading**, in
  `eventlog_group.c`. The query text is built only from numbers.
- Values are read with `EvtCreateRenderContext(4 paths, EvtRenderContextValues)` and
  `EvtRender(..., EvtRenderEventValues, ...)`: one `EVT_VARIANT` per path, in path order
  (documented). Sizes are in **bytes**. A missing value is a NULL variant, so every
  variant's type is checked; an event that cannot be rendered is counted in
  `events_unreadable`, never guessed at.
- Messages: `EvtOpenPublisherMetadata` + `EvtFormatMessage(..., EvtFormatMessageEvent, ...)`.
  Sizes are in **characters**. A NULL buffer with size 0 returns `ERROR_INSUFFICIENT_BUFFER`
  and the needed size. Formatted only for the newest event of each group (we read newest
  first), because formatting is the slow part. Publisher handles are cached per read.
- Levels: 1 critical, 2 error, 3 warning, 4 information, 5 verbose, 0 "log always";
  0, 4 and 5 are reported as `info`.
- Event ids are the low 16 bits (what Event Viewer shows).
- Messages are untrusted text: CR/LF/tab collapse to one space, other control characters
  and the invisible direction/width controls (U+200B–U+200F, U+202A–U+202E,
  U+2066–U+2069) become `?`, and the text is cut after 300 characters. (Phase 2 rule;
  replaced in Phase 3 by §6, which covers these and every other string.)

### SIDs in messages (Phase 4)

Event messages often name accounts by SID. `ev_mask_sids` (`core/eventlog_group.c`) masks
them in the raw message, before cleaning and the 300-character cut. Owner's rules
(2026-11-27, made default-deny 2026-11-28):

1. **Kept:** a fixed allow-list of well-known SIDs, plus every builtin alias
   `S-1-5-32-<alias>`.
2. `S-1-5-21-<a>-<b>-<c>-<RID>` becomes `S-1-5-21-*-<RID>` (the three sub-authorities
   name the machine or domain; the RID, 500 administrator, 1001 first user, still tells
   accounts apart). A `S-1-5-21` SID of any other length becomes `S-1-5-21-*`.
3. Any other SID with **more than two sub-authorities** becomes
   `S-1-<authority>-<first sub-authority>-*`: Entra ID accounts `S-1-12-1-*`, service SIDs
   `S-1-5-80-*`, logon sessions `S-1-5-5-*`, capability SIDs `S-1-15-3-*`, and any shape
   not seen yet.
4. One or two sub-authorities and not on the list (`S-1-5-90-0`, `S-1-16-12288`): kept.
   Such a SID is too short to name a machine, domain or person. (The rules mask only "more
   than two"; say if these should be masked too.)

A SID is `S-1-<authority>` then any number of `-<digits>`, the `S` in either case, the
revision exactly 1, the authority decimal or `0x` + hex. No word boundary is required, so
a SID glued to other text is still found; a sub-authority of any length counts (an 11-digit
"RID" is no RID, so rule 2 masks it all). Structure from the source below: "S-R-X-Y1-...-Yn",
revision, identifier authority, then sub-authorities, the last of which is the RID.

**The allow-list**, the fixed values on Microsoft's "Security identifiers" page
(`https://learn.microsoft.com/windows-server/identity/ad-ds/manage/understand-security-identifiers`,
read 2026-11-28), and its second copy in `tests/test_eventlog.c`:

| SIDs | Names on the page |
|---|---|
| `S-1-0-0`, `S-1-1-0`, `S-1-2-0`, `S-1-2-1` | Null, World (Everyone), Local, Console Logon |
| `S-1-3-0` ... `S-1-3-4` | Creator Owner, Creator Group, Owner Server, Group Server, Owner Rights |
| `S-1-4`, `S-1-5` | Non-unique Authority, NT Authority |
| `S-1-5-1` ... `S-1-5-4`, `S-1-5-6` ... `S-1-5-15`, `S-1-5-17` | Dialup, Network, Batch, Interactive, Service, Anonymous Logon, Proxy, Enterprise Domain Controllers, Self, Authenticated Users, Restricted Code, Terminal Server User, Remote Interactive Logon, This Organization, IUSR |
| `S-1-5-18`, `S-1-5-19`, `S-1-5-20` | System, LocalService, NetworkService |
| `S-1-5-80`, `S-1-5-80-0`, `S-1-5-83-0` | NT Service, All Services, Virtual Machines |
| `S-1-5-113`, `S-1-5-114` | Local account, Local account and member of Administrators |
| `S-1-5-64-10`, `-14`, `-21` | NTLM, SChannel, Digest authentication |
| `S-1-5-32-<alias>` (any) | Builtin groups: Administrators 544, Users 545, ... Remote Management Users 580 |

- The page gives no fixed value for TrustedInstaller (only that its SID owns most system
  files), so `S-1-5-80-956008885-...` is masked to `S-1-5-80-*` by rule 3.
- Logon sessions `S-1-5-5-X-Y` are on the page as a pattern, not a fixed value: masked.
- Every allow-listed SID has at most two sub-authorities, so today the list changes
  nothing that rule 4 would not keep; it is there so that rule 4 can be tightened later
  without losing these.
- Not done: telling masked SIDs apart (two different users both read `S-1-12-1-*`).
  Issue "per-call labels for masked SIDs".

## 3. System CPU and memory

Sources (read 2026-11-26): Microsoft Learn, "GetSystemTimes function
(processthreadsapi.h)" and "PERFORMANCE_INFORMATION structure (psapi.h)".

- `GetSystemTimes`: idle, kernel and user time in 100-ns ticks, summed across all
  processors. **Kernel time includes idle time**, so busy = (kernel − idle) + user.
  On machines with more than 64 processors the sum covers only the calling thread's
  primary processor group; `accounted_pct` would then be far below 100. Not a concern on
  the target machines (24 logical), but the self-check would show it.
- **`accounted_pct` needs a long enough window** (measured 2026-11-30, release build,
  10 runs each). Windows adds CPU time in clock ticks of about 15.6 ms, and each busy
  processor can be off by up to a tick at either end of the window, so the error grows with
  the load and shrinks with the window. Over 300 ms: 94.7-107.0 on a quiet PC, and 112.75 and
  115.23 beside a build (two `stdio_e2e` failures). Over 2 s: 99.0-101.1 quiet and 99.5-100.3
  beside a build, the overlap confirmed with `history` (total CPU 34-52 %, peaks 82 %). The
  e2e check uses 2 s since, with its 90-110 % range unchanged (owner's decision).
- `GetPerformanceInfo`: memory figures are in **pages**; multiply by `PageSize`.
  `PhysicalAvailable` is the standby + free + zero lists; `SystemCache` is the standby
  list plus the system working set; `CommitLimit` is a soft limit when the page file can
  grow. With `_WIN32_WINNT` ≥ Windows 7 the SDK maps the call to `K32GetPerformanceInfo` in
  kernel32; we still link `psapi.lib`, which is harmless.
- `GlobalMemoryStatusEx`: only `dwMemoryLoad` is used (0–100).
- `GetLogicalProcessorInformationEx(RelationProcessorCore)`: one variable-length record
  per physical core; walked by each record's `Size`.
- `GetTickCount64`: uptime in milliseconds.

## 6. Invisible characters in untrusted text (Phase 3)

Every string from other software goes through `text_clean` (`src/core/text.c`), which
replaces each of these code points with `?`:

- **Unicode general category Cf (Format)**, Unicode **18.0.0**: 170 code points in 21 ranges.
- The blank fillers **U+115F** HANGUL CHOSEONG FILLER, **U+1160** HANGUL JUNGSEONG FILLER,
  **U+3164** HANGUL FILLER, **U+FFA0** HALFWIDTH HANGUL FILLER. They are category Lo but
  are drawn as nothing, so they can make text look empty or different from what it holds.

Source: `https://www.unicode.org/Public/18.0.0/ucd/extracted/DerivedGeneralCategory.txt`
(`DerivedGeneralCategory-18.0.0.txt`, dated 2026-06-29), section `General_Category=Format`,
"Total code points: 170". The same table was generated independently from
`unicodedata2` 18.0.0 (PyPI) and matched line for line (2026-11-27).

```
U+00AD, U+0600–U+0605, U+061C, U+06DD, U+070F, U+0890–U+0891, U+08E2, U+180E,
U+200B–U+200F, U+202A–U+202E, U+2060–U+2064, U+2066–U+206F, U+FEFF, U+FFF9–U+FFFB,
U+110BD, U+110CD, U+13430–U+1343F, U+1BCA0–U+1BCA3, U+1D173–U+1D17A, U+E0001,
U+E0020–U+E007F
```

- The table in `text.c` is these ranges, sorted, checked by binary search. A unit test
  holds the same list and tests the first, last and one-past-each-end code point of every
  range, so a typo in either copy fails.
- When a new Unicode version adds Cf characters, update the table, the version above and
  the test together.
- **Exception, event messages only (Phase 12 item 4, the engineering team's decision
  2026-12-05; `src/core/eventlog_marks.c`):** the direction marks U+200E LEFT-TO-RIGHT MARK,
  U+200F RIGHT-TO-LEFT MARK and U+061C ARABIC LETTER MARK are removed before the masks and
  `text_clean` when at least one neighbour (the nearest non-mark character on that side) is
  not part of a word: the start or end of the text, or an ASCII character other than a
  letter, digit or `*` (a mask). Any non-ASCII neighbour counts as part of a word. A mark
  between two word characters is kept and shows as `?`. Windows formats dates with them
  (`<LRM>2026<LRM>-<LRM>11<LRM>-<LRM>29`): in the owner's 30 days, 4 717 marks in 853
  messages, all U+200E, all at a word edge (surveys M9 and M10). Overrides, embeddings,
  isolates, zero-width characters, tags and the rest keep their `?`.
- Side effect: Cf includes U+00AD (soft hyphen), U+200C/U+200D (zero-width non-joiner and
  joiner, used in Persian, Indic scripts and emoji) and the Arabic number signs, so text
  containing them shows `?` there.

## 7. Access rights on other processes (Phase 3)

Sources (read 2026-11-27, Microsoft Learn): "Process Security and Access Rights",
"Thread Security and Access Rights", and the reference pages of each function below.

| Function | Right named on its page |
|---|---|
| `QueryFullProcessImageNameW`, `GetPriorityClass` | `PROCESS_QUERY_LIMITED_INFORMATION` (listed with that right on the access-rights page) |
| `GetProcessAffinityMask` | `PROCESS_QUERY_INFORMATION` or `PROCESS_QUERY_LIMITED_INFORMATION` |
| `GetPackageFullName` | `PROCESS_QUERY_INFORMATION` or `PROCESS_QUERY_LIMITED_INFORMATION` |
| `GetProcessInformation` | at least `PROCESS_QUERY_LIMITED_INFORMATION` |
| `GetMappedFileNameW` | `PROCESS_QUERY_INFORMATION` (not `PROCESS_VM_READ`): returns the name of the mapped file containing an address in the target, so a thread's start address resolves to its module without reading the target's memory or module list |
| `NtQueryInformationThread(ThreadQuerySetWin32StartAddress)` | none named. To be measured in Phase 3 and recorded here |
| `EnumProcessModules`, `EnumProcessModulesEx` | none named on their pages. Not used. |

- A handle with `PROCESS_QUERY_INFORMATION` is automatically granted
  `PROCESS_QUERY_LIMITED_INFORMATION`; likewise for the thread rights.
- Protected processes refuse `PROCESS_QUERY_INFORMATION`, `PROCESS_VM_READ` and
  `THREAD_QUERY_INFORMATION` from other processes. The limited rights are not on that list.
- No documented class of `NtQueryInformationProcess` returns another process's command
  line (the page lists classes 0, 7, 26, 27, 29, 64, 75), and the documented alternative
  reads the target's memory. Command lines are not collected (Issue #4). Phase 9 changed that by
  measurement: see "Command lines" at the end of this section.

### The collector (`src/core/proc_info_win.c`, Phase 3)

One `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` per process, then (sources: Microsoft
Learn, read 2026-11-27):

- `GetProcessTimes`: the creation time, "100-nanosecond time units" since 1601-01-01 UTC,
  the same clock as the snapshot's create time. If it differs, the pid was reused between
  the snapshot and the open: no field is read (`same_process` false).
- `QueryFullProcessImageNameW(h, 0, ...)`: flag 0 is "the Win32 path format"; sizes are "in
  characters". The page does not say what a too-small buffer gives; we try 1040 characters,
  and on `ERROR_INSUFFICIENT_BUFFER` once more with 32 768. Cut to 520 characters, cleaned
  with `TEXT_KEEP_SPACES`.
- `GetPackageFullName`: `APPMODEL_ERROR_NO_PACKAGE` means "The process has no package
  identity", a normal answer (`package: null`, not degraded). Lengths are characters
  including the terminator; 127 is `PACKAGE_FULL_NAME_MAX_LENGTH` ("Identity constants").
- `GetPriorityClass`: 0 on failure; values IDLE 0x40, BELOW_NORMAL 0x4000, NORMAL 0x20,
  ABOVE_NORMAL 0x8000, HIGH 0x80, REALTIME 0x100 (checked against `windows.h` at compile time).
- `GetProcessAffinityMask`: process and system masks.
- `GetProcessInformation(ProcessPowerThrottling)` into `PROCESS_POWER_THROTTLING_STATE`.
  Microsoft documents the structure only for *setting* the state ("used by the
  SetProcessInformation function"); neither page says how to read `ControlMask` and
  `StateMask` back. `--dump access` therefore reports the raw masks, and `eco_qos` is
  decided from what processes in Efficiency mode actually show (to be recorded here).

### Thread start modules (opt-in)

- `OpenProcess(PROCESS_QUERY_INFORMATION)` (a second handle, only with
  `include_thread_modules`), `OpenThread(right)`, `NtQueryInformationThread(t,
  ThreadQuerySetWin32StartAddress, &pvoid, sizeof pvoid, NULL)`, then `GetMappedFileNameW`
  and the file-name part of the native path it returns.
- The page documents `ThreadQuerySetWin32StartAddress` ("returns the start address of the
  thread"; the buffer holds a PVOID) but gives no number; 9 is its value in the kernel's
  public symbols. It also says "This function has no associated import library": it is
  looked up in ntdll at run time.
- Which thread right is enough is not documented: `--dump access` probes the server's own
  threads with `THREAD_QUERY_LIMITED_INFORMATION` and with `THREAD_QUERY_INFORMATION`. The
  probe resolving our own threads to our `.exe` or a system `.dll` also checks the value 9.

### Measured on the owner's machine (2026-11-27, release build)

`build\access-user.json` (unelevated, 482 processes) and `build\access-admin.json`
(elevated, 486 processes):

| | Unelevated | Elevated |
|---|---|---|
| `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` succeeds | 309 | 485 |
| refused, error 5 (access denied) | 172: 165 in session 0 (87 `svchost.exe`, `services`, `lsass`, `spoolsv`, `SearchIndexer`, `NortonSvc`, ...), 7 in session 1 (`csrss`, `winlogon`, `dwm`, `fontdrvhost`, ...) | 0 |
| refused, error 87 (invalid parameter) | 1: pid 0, System Idle Process | 1: the same |
| `image_path` read, of those opened | 309 of 309 | 480 of 485 |
| `image_path` error 31 (`ERROR_GEN_FAILURE`) | (refused at open) | 5: System, Secure System, Registry, Memory Compression, vmmem: minimal processes with no image file |
| `GetPackageFullName` error 5 | 3: `audiodg.exe`, 2 x `SamsungMagician.exe` | 1: System |
| priority, affinity, power throttling | every opened process | every opened process |

- So unelevated, the limited right covers the user's own session and almost none of the
  services: protection is not the main limit, the services' security descriptors are.
- **Thread right:** `THREAD_QUERY_LIMITED_INFORMATION` gives NTSTATUS `0xC0000022`
  (`STATUS_ACCESS_DENIED`) for the start address on every thread, elevated or not;
  `THREAD_QUERY_INFORMATION` resolves every thread (to `ntdll.dll` for thread-pool
  workers, `winperf-mcp.exe` for the main thread), which also confirms class value 9. The
  opt-in path therefore uses `THREAD_QUERY_INFORMATION`.
- **Power throttling, read back** (version 1 throughout), (control, state):
  `(0x0, 0x0)` 194 / 365, `(0x1, 0x1)` 90 / 95 (mostly `chrome.exe`, `msedge.exe`,
  `msedgewebview2.exe`), `(0x5, 0x5)` 11 / 10, `(0x4, 0x0)` 14 / 15. Bit 0x1 is
  `PROCESS_POWER_THROTTLING_EXECUTION_SPEED`. Rule: `eco_qos` is true when that bit is set
  in both masks (the process asked for EcoQoS), false otherwise. Bit 0x4 is not
  interpreted.

### Command lines (Phase 9, Issue #4 option (b); `core/proc_cmdline*.c`, 2026-12-03)

Sources (Microsoft Learn, read 2026-12-03): `NtQueryInformationProcess` still lists only classes
0, 7, 26, 27, 29, 64 and 75, names no access right, and says the function "may be altered or
unavailable in future versions of Windows". `ProcessCommandLineInformation` is **60** in the
kernel's public symbols (Windows 8.1 and later). The answer is a `UNICODE_STRING` (x64: Length
and MaximumLength in bytes, padding, the Buffer pointer; 16 bytes) followed by the text it points
at; it is bounds-checked by `pc_parse` before anything is read (the pointer must land inside our
own buffer, after the header, on an even offset). A first try with 2 KiB; on
`STATUS_INFO_LENGTH_MISMATCH`, `BUFFER_TOO_SMALL` or `BUFFER_OVERFLOW`, one more with the length
Windows asked for, believed up to 16 + 65 536 bytes (a command line is at most 32 767 units).

**Measured on the owner's PC** (release build of d47143b, `--dump access`, which gives only each
command line's visible length and FNV-1a 32 hash; `tests\oracle\compare_cmdline.ps1` against
`Get-CimInstance Win32_Process`; `build\p9-access-*.json`):

| | Unelevated | Elevated |
|---|---|---|
| identical to Win32_Process (length and hash) | 206 (205 on the rerun) | 370 (373 with the NUL rule) |
| read by us only | 13 (14 on the rerun) | 14 |
| read by Win32_Process only | 0 | 0 |
| refused at OpenProcess | 177 (error 5) + pid 0 (error 87) | pid 0 |
| refused by the class | none | 5 `STATUS_NOT_FOUND` 0xC0000225 (System, Secure System, Registry, Memory Compression, vmmem: no image file, as `image_path` error 31), 2 `STATUS_PARTIAL_COPY` 0x8000000D (LsaIso.exe, NgcIso.exe: isolated user mode) |

- **The limited right is enough**, unelevated and elevated: the class refused nothing that the
  right opened except the 7 above. Identical hashes against `Win32_Process` confirm class 60.
- **Read by us only:** unelevated, the user's own programs running elevated (SamsungMagician,
  MSI, SteelSeries, Discord's helper, nvsphelper, an elevated PowerShell and Task Manager, ...)
  and audiodg.exe (LocalService, session 0): Windows grants the limited right on them, while
  `Win32_Process` reads process memory, which a medium-integrity token does not get on a
  higher-integrity process. Elevated, protected processes too (lsass, csrss, smss, wininit,
  services, Defender's and Norton's services). Accepted by the owner (batch 1, A).
- **The NUL rule.** Elevated, 5 differed. `--dump access units_pid=` listed their units
  (`tests\oracle\cmdline_units.ps1`):

  | pid | process | Length (units) | MaximumLength (bytes) | first NUL | NULs | Task Manager |
  |---|---|---|---|---|---|---|
  | 11912, 12164 | WmiPrvSE (LOCAL / NETWORK SERVICE) | 57 | 116 | 37 | 2 | 37 characters |
  | 12488 | WmiPrvSE (SYSTEM) | 48 | 98 | 37 | 1 | 37 |
  | 12612 | WmiPrvSE (SYSTEM, 32-bit) | 48 | 98 | 37 | 1 | **48** |
  | 9664 | audiodg | 69 | 140 | 50 | 1 | 50 |

  The NULs stand where the spaces between arguments were
  (`wmiprvse.exe<NUL>-secured<NUL>-Embedding`, `AUDIODG.EXE 0x...590<NUL>0x...594`): these
  programs split their own command line in place, and Length and MaximumLength (Length + 2) are
  still the original allocation. Task Manager and `Win32_Process` stop at the first NUL. So the
  visible text is the units before the first NUL; nothing after it is shown, counted or hashed
  (owner's rule: never more than Task Manager; a program that blanks a password in its own
  command line must keep it hidden). Our cleaning would have shown a NUL as `?` and gone on.
- **12612**, the 32-bit host: the class returns the copy with the NUL at 37, Task Manager and
  `Win32_Process` one with the space still there (the same `sysWOW64` path). Reading theirs
  would need `PROCESS_VM_READ`; we show 37 characters where Task Manager shows 48 (accepted by
  the owner: less, never more).
- With the rule: elevated 373 identical, 4 cut at a NUL, 1 shorter (12612); unelevated 205
  identical, 1 cut at a NUL. 27 of 227 readable command lines unelevated were over 1 024 units
  (Electron apps); the longest 14 463 (a claude.exe).

## 8. Thread wait reasons, services per process, foreground window (Phase 3)

### Suspended processes

`SYSTEM_THREAD_INFORMATION` carries each thread's `ThreadState` and `WaitReason` (already
in our compile-checked struct, §1); the snapshot copies both. They are the kernel's
`KTHREAD_STATE` and `KWAIT_REASON` values.

- **Names (Phase 4):** Microsoft lists both enumerations for the CSwitch ETW event
  (`https://learn.microsoft.com/windows/win32/etw/cswitch`, `OldThreadState` and
  `OldThreadWaitReason`, read 2026-11-27): states 0 Initialized ... 5 Waiting, 6
  Transition, 7 DeferredReady; wait reasons 0 Executive, 1 FreePage, 2 PageIn,
  3 PoolAllocation, 4 DelayExecution, **5 Suspended**, 6 UserRequest, 7 WrExecutive ...
  **12 WrSuspended**, 13 WrUserRequest, 14 WrEventPair, 15 WrQueue ... 36 WrRundown,
  37 MaximumWaitReason. `core/proc_info.c` names 0-36 and `tests/test_core.c` holds a
  second copy of the list. State 5 keeps the name `Wait` (the .NET name used since Phase 3).
- **37 and up are not named.** 37 on that page is the end marker of the kernel it
  describes; later kernels added real reasons after it (System Informer's `phnt` headers
  list `WrAlertByThreadId` 37 and more), which Microsoft does not document. They are
  written `"code N"`.
- Phase 3 used `System.Diagnostics.ThreadWaitReason` (Microsoft Learn) for 0-6, whose
  names for 3 and 4 are SystemAllocation and ExecutionDelay, and whose values from 7 on
  (EventPairHigh ..., Unknown 13) are not the kernel's. Live output then showed `code 13`
  and `code 15`: WrUserRequest and WrQueue.

Rule (`proc_is_suspended`, `core/proc_delta.c`): a process is suspended when it has at
least one thread and every thread is in state 5 with wait reason 5 or 12.
`tests/spinner` (`suspended-child` mode) starts a process with `CREATE_SUSPENDED`;
`spinner_e2e` checks it is reported as suspended and prints the raw values.

Observed on the owner's machine (2026-11-27, Windows 11 10.0.26300, unelevated): the
`CREATE_SUSPENDED` child has one thread, `{"state":5,"wait_reason":5}`, so the documented
values (Wait, Suspended) are what Windows reports. Value 12 (WrSuspended) has not been
seen; it stays in the rule on the strength of the kernel symbols only. The same run found
141 processes hosting services, and the process collector's cost with the service list
read was 31 ms CPU (Phase 2 without it: 16-31 ms).

### Services per process

Sources (Microsoft Learn, read 2026-11-27): "EnumServicesStatusExW", "OpenSCManagerW",
"ENUM_SERVICE_STATUS_PROCESSW", "SERVICE_STATUS_PROCESS".

- `OpenSCManagerW(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE)`: the handle "must have the
  SC_MANAGER_ENUMERATE_SERVICE access right" for the enumeration; `SC_MANAGER_CONNECT` is
  implied. Closed with `CloseServiceHandle`.
- `EnumServicesStatusExW(SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, ...)`:
  services of type own-process and share-process that are running, pending or paused.
  "The maximum size of this array is 256K bytes"; with a smaller buffer the call fails with
  `ERROR_MORE_DATA` and the resume handle says where the next call continues. We use one
  256 KB buffer and loop on the resume handle (at most 64 calls).
- `dwProcessId` is "the process identifier of the service"; 0 means not running. Services
  in a system process have `SERVICE_RUNS_IN_SYSTEM_PROCESS`.
- Service names are at most 256 characters; cleaned with `text_clean` like all text from
  other software.
- "If the caller does not have the SERVICE_QUERY_STATUS access right to a service, the
  service is silently omitted": unelevated, a few services may be missing from a row.
- A failure leaves rows without service names and adds a `degraded[]` entry.

### Foreground window

`GetForegroundWindow` then `GetWindowThreadProcessId(hwnd, &pid)`. "If the window handle is
invalid, the return value is zero", and the pid variable is "unchanged" on failure, so it
starts at 0. No window (a locked workstation, a secure desktop) gives 0: no process is
marked. In the Phase 6 service (session 0) this has to come from the stdio proxy.

## 9. System snapshot: counters, volumes, power plan (Phase 3)

### PDH counters (`core/sys_counters.c`)

One long-lived set (`tool_ctx.system`), ten English paths: `\Processor Information(*)\%
Processor Time` (the busiest `group,number` instance; `_Total` and group totals skipped;
ties to the lowest), `\Processor Information(_Total)\` `% DPC Time`, `% Interrupt Time`,
`% Processor Performance`, `\System\Context Switches/sec`, `\Memory\Page Reads/sec`,
`\Memory\Pages Input/sec` and the three standby lists (summed; known only if all three
are). Collected at both ends of the window, read after the second; a failed collect or
read closes the set for the 60 s retry wait (§4, `tool_ctx.h`).

- `Page Reads/sec` vs `Pages Input/sec`, from the counters' own explain text (read on the
  owner's machine, 2026-11-27, `PerformanceCounter.CounterHelp`): Page Reads/sec counts
  disk *read operations* that resolved hard page faults, "without regard to the number of
  pages retrieved in each operation", including faults in the file system cache and in
  mapped files; the text calls it a primary indicator of faults that cause system-wide
  delays. Pages Input/sec counts the *pages* read for them (Windows reads several
  contiguous pages per fault). So `hard_faults_per_s` = Page Reads/sec is correctly named
  (one read per resolved hard fault), and Pages Input >= Page Reads; their ratio is pages
  per read. First real reading: 4 reads/s, 63.2 pages/s on an idle desktop. Under a
  `Get-FileHash` load: 1 550 reads/s, 47 080 pages/s = 193 MB/s, matching the hashing
  process's 192 MB/s of reads. So both counters are dominated by ordinary file reads
  whenever a program reads files: they indicate paging only with low available memory and
  no file I/O to explain them (ORACLE.md, 2026-11-27).
- `max_core_pct` is a per-processor figure: the scheduler can move a saturated thread
  between processors during the window, spreading its 100% over several. The process
  view (`top.core_peg`, from thread times) does not have that problem, so it is the one
  the spinner e2e checks.

### Volumes (`core/volumes_win.c`)

Sources (Microsoft Learn, read 2026-11-27): GetLogicalDriveStringsW, GetDriveTypeW,
GetVolumeInformationW, GetDiskFreeSpaceExW, SetThreadErrorMode.

- `GetLogicalDriveStringsW`: "C:\<NUL>D:\<NUL><NUL>"; the return value is the length "not
  including the terminating null", or larger than the buffer when it is too small. A
  buffer for 26 letters is always enough; anything else is reported as an error.
- Only `DRIVE_FIXED` (3). Removable (2), network (4), CD-ROM (5) and RAM disks (6) are
  skipped: a disconnected share or an empty drive can block or ask for media.
- `GetVolumeInformationW` buffers: "Maximum is MAX_PATH+1" for the label and the file
  system name. "To suppress [the insert-media message box], call SetErrorMode with
  SEM_FAILCRITICALERRORS": we use `SetThreadErrorMode` around the loop and restore the
  previous mode (the page recommends the thread form for a temporary change).
- `GetDiskFreeSpaceExW`: `free_bytes` is `lpFreeBytesAvailableToCaller` ("if per-user quotas
  are in use, this can be less than the total free bytes"), `total_bytes` is
  `lpTotalNumberOfBytes` ("total bytes on the disk for the calling user"). With quotas both
  are the user's view, which is what "my disk is full" means.
- Not covered: volumes without a drive letter (mounted in a folder, or not mounted).
- Checked on the owner's machine (2026-11-27) against `Get-Volume`: C: (NTFS, 25.5% free),
  D: (NTFS, 72.9%) and E: (exFAT, 45.6%) match `SizeRemaining / Size` to the decimal shown;
  the two partitions without a letter (a 1 GB recovery partition and `BIOS_RVY`) are
  absent, as expected. E: is a Samsung T7 Shield, an external USB SSD: Windows reports it
  as `DRIVE_FIXED`, not removable, so external disks are included. A sleeping external
  disk may add its spin-up time to the call; not seen so far (second call 46 ms).
- Power plan: "Balanced", matching `powercfg /getactivescheme`.

### Power plan (`core/power_plan_win.c`)

Sources (Microsoft Learn, read 2026-11-27): PowerGetActiveScheme ("The memory allocated
for the GUID must be released with LocalFree"), PowerReadFriendlyName. Library
`PowrProf.lib`.

- Scheme GUID given, subgroup and setting `NULL`: "the friendly name of the power scheme".
- The page does not say whether `BufferSize` counts bytes or characters; `Buffer` is a
  `PUCHAR`, so we pass the size in bytes of a 129-character buffer minus one character,
  and terminate the string ourselves. A longer name returns `ERROR_MORE_DATA`
  (`degraded[]`). Cleaned with `text_clean` like all text from other software.

## 10. GPU: counters, adapters, NVML (Phase 4)

Measured with `--dump gpu` before any tool depends on it. Everything marked
**to measure** is filled in from the owner's runs.

### PDH counters (`core/gpu_counters.c`)

`\GPU Engine(*)\Utilization Percentage`, `\GPU Process Memory(*)\Dedicated Usage` and
`\Shared Usage`, `\GPU Adapter Memory(*)\Dedicated Usage` and `\Shared Usage`. Windows
added these sets in Windows 10 1709 for Task Manager (Microsoft DirectX blog, "GPUs in the
task manager", 2017). The instance name format is **not documented** on Microsoft Learn;
the parser accepts exactly:

| Counter | Instance |
|---|---|
| GPU Engine | `pid_<pid>_luid_0x<hi>_0x<lo>_phys_<n>_eng_<n>_engtype_<type>` |
| GPU Process Memory | `pid_<pid>_luid_0x<hi>_0x<lo>_phys_<n>` |
| GPU Adapter Memory | `luid_0x<hi>_0x<lo>_phys_<n>` |

- Numbers must fit 32 bits; a LUID half is `0x` plus 1 to 8 hex digits; nothing may follow
  a process or adapter name. Anything else is counted as not parsed, never guessed at
  (`tests/test_gpu_counters.c`).
- `engtype` is driver text, kept up to 32 bytes. Seen on the owner's machine (2026-11-28),
  RTX 4060 Ti, 14 engines: `3D` (eng 0), `LegacyOverlay` (1), `VideoDecode` (2), `Copy`
  (3, 4, 9-12), `Security` (5), `VideoEncode` (6), `OFA_0` (7), `VR` (8), `Security_1` (13).
  The Basic Render Driver: 25 engines, all `3D`. So engine types repeat (six `Copy`) and
  carry suffixes (`_0`, `_1`): grouping by type is by the exact string.
- First check against Task Manager (2026-11-28, 4K video in a browser, `--dump gpu
  window_ms=5000`): VideoDecode 29.05%, 3D 16.7% (pid 44008 the browser: 29.05 and 13.78);
  Task Manager's one-second instant showed Video Decode 26%, 3D 25%, Utilization 26%, the
  larger of the two, as the busiest-engine rule says. Idle: 3D 0.94%, the rest 0-0.6%.
  Dedicated memory 3 936 550 912 bytes = 3.67 GiB; Task Manager "3.7 GB" (binary units).
  The real comparison over one window is Part B's oracle (ORACLE.md, GPU).
- The name's `<hi>_<lo>` is LUID HighPart then LowPart, DXGI's order: the RTX 4060 Ti is
  `0x00000000_0x20B788AF` in both (measured 2026-11-28, `luid_in_engine_counters` true for
  both adapters).
- **Instance names were cut at 63 bytes before Phase 4, and a longer name came back empty**,
  because the UTF-8 conversion failed for lack of room. Engine names are about 60 to 80
  bytes. `PDH_INSTANCE_MAX` is now 160, conversions are bounded by length, and each item
  says `instance_cut`.
- Busiest engine as Task Manager's GPU %: the DirectX blog says an average across engines
  "felt misleading", so Task Manager picks the busiest engine. `--dump gpu` sums each
  engine (luid, phys, eng) over processes; checking that against Task Manager: **to measure**.
- **Measured 2026-11-28** (owner's machine, release build, unelevated, two runs):
  712-804 engine instances (35-39 processes; 14 engines on the RTX 4060 Ti, 25 on the
  Microsoft Basic Render Driver), 56 process-memory and 2 adapter-memory instances; every
  name parsed, none cut, the longest 71 bytes (so every engine name was "" before the
  limit was raised). PDH open 176-193 ms (before the window); a collect 0.5-1.1 ms; reading
  all five counters 0.8-1.4 ms. The cost of several hundred instances is small: the raw-array
  fallback considered in the design is not needed.
- The Basic Render Driver (`DXGI_ADAPTER_FLAG_SOFTWARE`) has counter instances too, all at
  0 in these runs; the tools leave software adapters out.

- **A counter fault, confirmed at the source (2026-11-28):** `\GPU Process Memory(*)\Dedicated
  Usage` for one `NVIDIA Overlay.exe` (pid 36196) read 3 453 719 130 112 bytes in two
  `gpu_activity` runs, and `Get-Counter` straight from Windows read 3 464 807 821 312 for
  `pid_36196_luid_0x00000000_0x20b788af_phys_0`: about 3.46 TB on a 16 GB card, while the
  adapter's total in use was a plausible 4.1 GB. So the value is Windows', not our
  arithmetic. `gpu_activity` treats any memory figure above the adapter's size as a counter
  fault (`null` + `degraded[]`, TOOLS.md section 5).
- `Get-Counter` (.NET) writes the LUID's hex digits in lower case (`0x20b788af`), PDH through
  `PdhGetFormattedCounterArrayW` in upper case (`0x20B788AF`); the parser accepts both.

### Adapters (`core/gpu_adapters_win.c`)

`CreateDXGIFactory1`, then `IDXGIFactory1::EnumAdapters1` until `DXGI_ERROR_NOT_FOUND`,
and `IDXGIAdapter1::GetDesc1` (Microsoft Learn, read 2026-11-28). From
`DXGI_ADAPTER_DESC1`: `Description` (`WCHAR[128]`), `VendorId` / `DeviceId` /
`SubSysId` / `Revision` ("If the value is less than or equal to 0xFFFF, it is a PCI ID;
otherwise, it is an ACPI ID"), `DedicatedVideoMemory`, `DedicatedSystemMemory`,
`SharedSystemMemory`, `AdapterLuid` ("A unique value that identifies the adapter") and
`Flags` (`DXGI_ADAPTER_FLAG_SOFTWARE`: the Basic Render Driver). Linked: `dxgi.lib`,
`dxguid.lib` (the interface id `IID_IDXGIFactory1`).

- Adapter memory from the counters (RTX 4060 Ti, 2026-11-28): 3.67 GB dedicated in use,
  129 MB shared; DXGI: 16.9 GB `DedicatedVideoMemory` (a 16 GB card),
  17.1 GB `SharedSystemMemory`.
- PCI location by LUID (`core/gpu_location_win.c`): `d3dkmthk.h` is in the owner's SDK
  (10.0.26100.0, `shared` folder). Sources (Microsoft Learn, read 2026-11-28):
  `D3DKMTOpenAdapterFromLuid` (Windows 8+, `Gdi32.lib`, `STATUS_SUCCESS` on success),
  `D3DKMTQueryAdapterInfo` with `KMTQAITYPE_ADAPTERADDRESS`, whose `pPrivateDriverData`
  "points to a D3DKMT_ADAPTERADDRESS structure that contains information about the physical
  location on the PCI bus of the adapter" (`BusNumber`, `DeviceNumber`, `FunctionNumber`),
  and `D3DKMTCloseAdapter` for every successful open. An `NTSTATUS` below 0 is a failure
  (as in `proc_snapshot_win.c`). Not looked up for software adapters. Task Manager shows the
  same location ("PCI bus 1, device 0, function 0" for the RTX 4060 Ti).

### NVML (`core/nvml_win.c`)

- Loaded **only** from `<GetSystemDirectoryW()>\nvml.dll` (owner's rule; NVIDIA lists it
  there for DCH drivers and under `%ProgramW6432%\NVIDIA Corporation\NVSMI\` for standard
  installs, which we do not try). `LoadLibraryExW(path, NULL,
  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)`: Microsoft Learn says
  `DLL_LOAD_DIR` "temporarily added to the beginning of the list of directories that are
  searched for the DLL's dependencies. Directories in the standard search path are not
  searched", requires a fully qualified path, and `SEARCH_SYSTEM32` adds System32. No
  signature check (owner's decision, 2026-11-27).
- No NVIDIA header is used. Declared from NVIDIA's reference: `nvmlReturn_t` an int,
  `NVML_SUCCESS` 0 (`NVML_ERROR_UNINITIALIZED` 1, `INVALID_ARGUMENT` 2, `NOT_SUPPORTED` 3,
  `DRIVER_NOT_LOADED` 9); `nvmlDevice_t` an opaque handle; `nvmlPciInfo_t` as
  `busIdLegacy[16]`, `domain`, `bus`, `device`, `pciDeviceId` ("the combined 16-bit
  device id and 16-bit vendor id"), `pciSubSystemId`, `busId[32]` (68 bytes, asserted).
- Step 1 calls only `nvmlInit_v2`, `nvmlDeviceGetCount_v2`, `nvmlDeviceGetHandleByIndex_v2`,
  `nvmlDeviceGetName` (96 bytes with the terminator), `nvmlDeviceGetPciInfo_v3`,
  `nvmlErrorString`, `nvmlShutdown` (one per successful init; the library counts them).
- **Measured 2026-11-28:** `C:\WINDOWS\system32\nvml.dll` exists and loads (0.3-0.6 ms);
  `nvmlInit_v2` 10-13 ms; one device, "NVIDIA GeForce RTX 4060 Ti", domain 0, bus 1,
  device 0, bus id `00000000:01:00.0`, `pciDeviceId` 0x280310DE and `pciSubSystemId`
  0x51731462, the same ids DXGI reports (0x10DE / 0x2803 / 0x51731462); the first name and
  PCI queries 13-19 ms. Whether later reads are cheaper once a device is open: to measure
  with the vendor block.
- **Vendor block** (`gpu_vendor.h`, `gpu_vendor_nvml` in `nvml_win.c`, Phase 4 step 2):
  - Enum values from NVIDIA's reference (archived R550 "Device Enums", read 2026-11-28; the
    current page lists the names without numbers): `NVML_TEMPERATURE_GPU` 0;
    `NVML_CLOCK_GRAPHICS` 0, `NVML_CLOCK_SM` 1, `NVML_CLOCK_MEM` 2, `NVML_CLOCK_VIDEO` 3;
    `nvmlReturn_t` 0-29 and `NVML_ERROR_UNKNOWN` 999 (named in `degraded[]`).
  - Temperature uses `nvmlDeviceGetTemperature(device, NVML_TEMPERATURE_GPU, &t)`, which
    the current reference marks **deprecated** in favour of `nvmlDeviceGetTemperatureV`.
    The V form takes `nvmlTemperature_v1_t` with a version from `NVML_STRUCT_VERSION`,
    neither of which the reachable pages define, so the deprecated call stays until they
    are read; it is still exported, and a library without it would fail `open` by name
    ("nvml.dll has no ...").
  - Fan: `nvmlDeviceGetFanSpeed`, "the intended operating speed", percent of the maximum
    noise-tolerance speed, may exceed 100 (NVIDIA; `nvidia-smi --help-query-gpu` says the
    same). Power: `nvmlDeviceGetPowerUsage`, milliwatts, the board, averaged over 1 s on
    Ampere and newer. Clocks: `nvmlDeviceGetClockInfo`, MHz.
  - **Match:** an NVML device serves an adapter when its PCI vendor and device ids equal
    DXGI's and its domain 0 / bus / device equal D3DKMT's location (D3DKMT gives no PCI
    domain; a second PCI segment is not expected on a desktop). Without a location, by
    vendor, device and subsystem id, and only if exactly one device has them. Two
    candidates: no match, never a guess.
  - **Measured 2026-11-28, idle** (`--dump gpu`, then `nvidia-smi --query-gpu=...` straight
    after): D3DKMT location bus 1, device 0, function 0 (Task Manager and NVML's
    `00000000:01:00.0` agree); matched NVML device 0, the only candidate. Reading vs
    nvidia-smi: temperature 43 vs 43.03 °C, fan 0 vs 0 % (zero-RPM fans at idle), power
    11.2 vs 11.23 W, clocks 210 / 405 vs 210 / 405 MHz; no field refused. `open` (load, init,
    handles) 14.9 ms, once per server; a read 0.48 ms. The comparison under load is part of
    the Part B oracle (ORACLE.md, GPU).
  - The clock-event reason bits come after this block is verified against `nvidia-smi`.

## 11. CPU topology (Phase 4, `core/cpu_topology_win.c`)

Sources (Microsoft Learn, read 2026-11-28): `GetLogicalProcessorInformationEx`,
`SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX`, `PROCESSOR_RELATIONSHIP`, `GROUP_AFFINITY`.

- One `RelationProcessorCore` record per physical core, walked by each record's `Size` (as
  `sys_snapshot_win.c` already does for the core count). Its `GroupMask` array
  (`GroupCount` entries) lists the core's logical processors: a group number and a 64-bit
  mask, one bit per processor number.
- `Flags`: `LTP_PC_SMT` "if the core has more than one logical processor".
- `EfficiencyClass` "specifies the intrinsic tradeoff between performance and power ... A core
  with a higher value for the efficiency class has intrinsically greater performance and less
  efficiency than a core with a lower value"; "only nonzero on systems with a heterogeneous
  set of cores"; Windows 10 and later. (MinGW's headers lack the member; the Windows SDK has
  it.)
- The physical core index is the record's position in Windows' order, starting at 0: stable
  within a boot, not a hardware id.
- **Measured 2026-11-28** (owner's i7-13700F, `cpu_core_activity`, spinner running): 24
  logical processors on 16 cores. Processors 0-15 are 8 cores of two (class 1, `perf_pct`
  about 230), 16-23 are 8 single cores (class 0, about 175): the performance and efficiency
  cores, as expected. Totals: PDH 15.77%, GetSystemTimes 15.74% over the same 5 s. First
  call 187 ms (the PDH open). C3 0 on every core, C2 the deep state in use; 18 of 24
  processors parked at the end of the window, some of them with 10-23% load over it.
- **An invalid processor now and then (2026-11-28).** In `cpu_core_activity` with
  1 s windows, PDH marked one of the 24 processors' `% Processor Time` invalid in 3 of 10
  calls (elevated run), and in 1 of 10 in an earlier run under a WebGL load. A 5 s
  window, the default, has not shown it.
  - This is most likely PDH's calculation status for a short interval: a negative
    difference, or a denominator from a processor that was idle or parked. That is not
    confirmed, because `pdh_item` keeps only `valid`, not the CStatus.
  - The tool handles it as designed (`total_pct` null for that core, a `degraded[]`
    entry). Keeping the CStatus code and putting it in the reason is Issue #14 (done in
    Phase 5, below).
  - **Phase 5 (Issue #14):** `pdh_item` now keeps each value's `CStatus`, and the
    `degraded[]` reason names the processors and PDH's status for each, with its meaning
    from Microsoft's "Checking PDH Interface Return Values" (read 2026-11-28), e.g.
    `PDH marked % Processor Time invalid on 1 of 24 processors: 0,7
    PDH_CSTATUS_INVALID_DATA (the raw value was lower than the previous one, or the system
    timer was off; ...)`. The names and values are a pure table (`core/pdh_status.c`);
    `pdh_set_win.c` checks each value against the SDK's `pdhmsg.h` at compile time. Which
    status the live case gives is to be read from the next occurrence.
  - **Phase 7 (2026-12-01):** it showed in `--dump cores` (2 s window, asan run): processor
    `0,5`'s `total_pct` null, and `stdio_e2e` failed on it. `--dump cores` now adds a
    `degraded[]` entry per processor and counter that PDH read but marked invalid
    (`cores[0,5].total_pct`, "PDH status 0x..."), and the test accepts a null only when such an
    entry explains it; an unexplained null, or a field null on every processor, still fails
    (owner, 2026-12-01). The status of the next occurrence will be in the test's note line.

## 12. Disks, network interfaces, endpoints (Phase 4)

Measured with `--dump disknet window_ms=3000` on 2026-11-28 during a large browser
download, unelevated and elevated (`build\disknet-*.json`, not committed).

Sources (Microsoft Learn, read 2026-11-28): `GetIfTable2`, `MIB_IF_ROW2`,
`GetExtendedTcpTable`, `GetExtendedUdpTable`, `MIB_TCPROW_OWNER_PID`,
`MIB_TCP6ROW_OWNER_PID`, `MIB_UDPROW_OWNER_PID`, `MIB_UDP6ROW_OWNER_PID`.

**PhysicalDisk counters** (`core/disk_counters.c`):
- All eight counters open unelevated. There are 5 instances: `0 D:`, `1 C:`, `2 E:`, `3`
  and `_Total`. The name is the disk number followed by its drive letters. A disk with
  no lettered volume is just its number (`3`). These names come from Windows and go
  through `text_clean` like any other text.
- `% Idle Time` can read slightly above 100 (`100.01` on idle disks), so busy % is
  `100 - idle` clamped at 0.
- `_Total` is an *average* over the disks for the percentages (C: 29.4% busy, _Total
  7.5%) but a *sum* for the byte and transfer rates. Tools report per-disk rows and take
  rates, not busy %, from `_Total`.
- Cost: the set opens in 179–204 ms (a D9 slot, paid once); a read takes 25 µs.

**Interfaces** (`core/netif_win.c`):
- `GetIfTable2` returns 49 rows here, read in 1.1–1.7 ms with no elevation needed.
- The filter is `HardwareInterface && ConnectorPresent && !FilterInterface`. It leaves 2
  rows: `Ethernet 3` (Realtek 2.5GbE, up) and `Wi-Fi 2` (Intel AX211, oper status 2 =
  down, link speed 0).
- Each lightweight filter on the Ethernet adapter (WFP Native MAC, QoS Packet
  Scheduler, WFP 802.3 MAC) is its own row carrying the *same* byte counts. Summing all
  rows would count the download four times; the filter is what stops that.
- Under the download, `Ethernet 3` received 76.1 MB/s (unelevated run) and 50.5 MB/s
  (elevated run), against a 2.5 Gbit/s link.

**Endpoints** (`core/endpoints_win.c`):
- 382–384 endpoints across 62 processes. All four tables read with error 0 unelevated,
  so elevation adds nothing. The whole read takes 0.66 ms.
- TCP states seen: LISTEN 73, ESTABLISHED 125–129, TIME_WAIT 21–23, CLOSE_WAIT 5,
  SYN_SENT 1–2.
- Remote scope of the non-listening TCP rows: public 90–92, loopback 53–61, private 7–8.
- **pid 0 owns exactly the TIME_WAIT rows** (21 of 21, 23 of 23). These connections are
  already closed and belong to no process any more, so Windows lists them under the
  System Idle Process. Tools count them separately as `time_wait` and do not show them
  as pid 0's connections.
- The busiest owner is chrome.exe, with 57 TCP and 56–59 UDP endpoints in one process
  (the browser's network service).

## 13. Drive identity and health (Phase 5, `core/drive_health*.c`)

Sources (Microsoft Learn, read 2026-11-28): CreateFileW ("Physical Disks and Volumes":
`dwDesiredAccess` 0 lets an application "query device attributes without accessing a
device"), IOCTL_STORAGE_QUERY_PROPERTY with `StorageDeviceProperty`,
`StorageDeviceSeekPenaltyProperty`, `StorageDeviceTemperatureProperty` and
`StorageDeviceProtocolSpecificProperty` ("Working with NVMe drives"),
IOCTL_STORAGE_PREDICT_FAILURE (WDK: SMART failure prediction; "fails with
STATUS_INVALID_DEVICE_REQUEST" when unsupported), IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS.

- **D13:** `\\.\PhysicalDriveN` and `\\.\C:` are opened with access 0. Each IOCTL's control
  code is checked at compile time to carry `FILE_ANY_ACCESS` (bits 14-15).
  `SMART_RCV_DRIVE_DATA` needs a read/write handle and is not used.
- **The NVMe health log** (log identifier 02h) is parsed from its raw 512 bytes by byte
  offset (`nvme_health_parse`, unit-tested with the owner's drive's values), not through
  `nvme.h`'s struct.
- **No serial number** is read out of the device descriptor.
- Seen before the collector existed (smartctl 7.5, 2026-11-28, **unelevated**): the MSI M450
  NVMe health log and the WD HDD's SMART attributes were readable without elevation; the
  two USB disks (ASMedia and JMicron bridges) refused the open with error 5. smartctl opens
  with read access; whether access 0 behaves the same is what `--dump drive` measures.
- **Measured 2026-11-28** (`--dump drive`, release build): **unelevated and elevated give the
  same answers.** All four disks open with access 0.

  | Disk | Bus | Identity | SSD/HDD | Temperature | Health | Wall time, first call |
  |---|---|---|---|---|---|---|
  | 0 WDC WD20EZBX (D:) | sata | ok | HDD | 39 °C, warning 60, critical -32768 (none given) | PredictFailure: false | 50-60 ms |
  | 1 MSI M450 1TB (C:) | nvme | ok | SSD | 63-65 °C, warning 83, critical 85 | NVMe log: ok | 7.5 ms |
  | 2 Samsung PSSD T7 Shield (E:) | usb | ok | SSD | error 1117 (I/O device error) | NVMe log and PredictFailure: error 1 (invalid function) | 147 ms, then 2 ms |
  | 3 JMicron "Tech" (no volume) | usb | ok | error 1 | error 1117 | error 1 | 510 ms, then 1.4 ms |

  - So the internal disks need no elevation, and the USB bridges refuse the health
    requests whatever the rights (smartctl elevated would need `-d sntasmedia` /
    `-d sntjmicron` pass-through, which D13 does not use). The tool reports those as
    "not passed through by the USB bridge" (errors 1 and 1117), not as a rights problem.
  - A critical temperature of -32768 means "not reported" and becomes null.
  - The USB disks' first query took 0.15-0.5 s of wall time (the bridges waking); CPU
    cost stayed at 0 ms. The HDD answered in 50-60 ms without a spin-up delay at the time
    (it was spinning).
  - Against smartctl 7.5 (unelevated, 25 minutes earlier, so a preview, not the scored
    oracle): model, firmware, percentage used (2), spare (100 / 5), unsafe shutdowns (17),
    media errors (0), error-log entries (0) and power-on hours (9 833) equal; data units
    read / written +0.005% / +0.015%; HDD 39 °C equal, PASSED vs PredictFailure false.

## 14. WMI-Activity/Operational (Phase 5, `core/wmi_activity*.c`)

Sources: Microsoft Learn, "Troubleshoot WMI high CPU issues" (event 5857 fields
HostProcess, ProcessID, ProviderPath; per-query events 11/12 are in the Trace channel, off
by default), "Tracing WMI Activity" ("By default, WMI events are not traced"); the event
ids 5857-5861 and their names from NXLog's documentation; the XML element names from the
owner's log (probe, 2026-11-28).

- **Readable unelevated** on the owner's PC: the channel's SDDL grants `IU` (interactive
  users) 0x3 (read). 1 MB, circular: it held about 6.5 h (857 events: 776 × 5858,
  81 × 5857; no 5859-5861).
- **5857** `<Operation_StartedOperational>`: ProviderName, Code, HostProcess, ProcessID
  (the WmiPrvSE pid), ProviderPath. **5858** `<Operation_ClientFailure>`: Id, ClientMachine,
  User, ClientProcessId, Component, Operation, ResultCode, PossibleCause.
- Each event is rendered once for EventID and TimeCreated (values) and once as XML for the
  UserData fields, whose element names differ per event id. The fields are pulled out of
  the XML by `wmi_xml_field` (pure, tested), entities decoded, then cleaned.
- Masking: query string literals become `'...'`; ProviderPath keeps its file name; a user
  name becomes "user account" unless it is SYSTEM, LOCAL SERVICE or NETWORK SERVICE.
- The Trace channel is never enabled (D7).
- **Measured 2026-11-28** (`--dump wmi minutes_back=1440`): readable unelevated; 890 events
  (107 × 5857, 783 × 5858, none 5859-5861), all rendered, every one with a pid; 0-16 ms CPU.
  32 host pids (the table's cap: short-lived WmiPrvSE processes loading `dnsclientcim` one
  after another) and 16 clients. The tool keeps only hosts still running.
- What the log showed (FINDINGS.md): three processes failing the same storage query
  (`MSFT_PhysicalDiskToStorageReliabilityCounter`, 0x80041003 access denied) 347, 172 and
  8 times; Adobe's AGMService (pid 8456) asking for `Win32_Process.ExecutablePath` 68 times
  (0x80041032, cancelled); WSLService deleting firewall rules 84 times.

## 15. Startup entries (Phase 5, `core/startup*.c`, `core/tasks_win.c`)

Sources (Microsoft Learn, read 2026-11-28): RegOpenKeyExW, RegEnumValueW, RegGetValueW,
"Registry Key Security and Access Rights", "Accessing an Alternate Registry View",
SHGetKnownFolderPath, IShellLinkW, IPersistFile::Load, GetFileVersionInfoSizeExW /
GetFileVersionInfoExW / VerQueryValueW, the Task Scheduler 2.0 interfaces (ITaskService,
ITaskFolder, IRegisteredTask, ITaskDefinition, ITrigger, IExecAction), and the WinRT
`StartupTaskState` enumeration.

- **StartupApproved** (undocumented): 12-byte binary values. Observed 2026-11-28: first
  byte 02 or 06 on enabled entries, 03 on entries disabled in Task Manager with a FILETIME
  in bytes 4-11 (EADM, RemotePC.lnk), 01 on Docker Desktop with no time. Rule: odd =
  disabled; no entry = enabled. **Task Manager's list decides** (ORACLE.md).
- **Packaged apps** (undocumented storage): `HKCU\Software\Classes\Local Settings\...\
  AppModel\SystemAppData\<family>\<task>\State`, a DWORD. Seen: 0 and 2. Read with the
  numbers of the documented `StartupTaskState` (0 Disabled, 1 DisabledByUser, 2 Enabled,
  3 DisabledByPolicy, 4 EnabledByPolicy).
- `.lnk` targets are read with `GetPath(SLGP_RAWPATH)`; `Resolve` is never called (it can
  search the disk and the network).
- Version resources give Task Manager's display names (FileDescription) and the
  self-reported company. A leading `%ProgramFiles%`, `%SystemRoot%` ... is replaced by its
  known folder, never from the server's environment; relative programs are not looked up.
- Scheduled tasks with a logon or boot trigger: `Get-ScheduledTask` took 656-702 ms (CIM).
- **Measured 2026-11-28** (`--dump startup`): 86 entries unelevated, 107 elevated (the
  difference is all scheduled tasks: 51 against 72; no task definition was refused, the
  others are simply not listed to the user). Every source read without error.
  - **Tasks cost 281 ms (unelevated) and 336 ms (elevated) of wall time**, over the 150 ms
    first-call budget, so scheduled tasks sit behind `include_tasks` (default false), as
    the design said they would.
  - Version resources: 19 ms the first time, 3 ms warm. The whole dump: 63-78 ms CPU.
- **Against Task Manager's Startup apps** (screenshots, 2026-11-28; ORACLE.md):
  - Task Manager names a Run or folder entry by its **program's file name without the
    extension** ("steam", "AvLaunch" for NortonUI.exe, "Update" for Discord, "updater" for
    Google), not by the value name or the FileDescription. Packaged entries show the app's
    display name.
  - **All 19 Run / folder entries Task Manager lists have the same state in ours**,
    including Docker Desktop's `01` (Disabled) and the two `03` entries (EALauncher,
    RemotePCUI). Task Manager leaves out RunOnce entries (2 here) and EPSDNMON, whose
    command is 2 characters long.
  - **Packaged: 10 of 13 match on `State` alone.** Three entries whose `State` is 2 (HP
    Display Center and both Microsoft Teams tasks) are shown Disabled by Task Manager.
    Spotify's two tasks are one row in Task Manager. All four packages are installed
    (`Get-AppxPackage`).
  - Each task key holds `State`, `UserEnabledStartupOnce` and, on some, `ShowNotification`.
    The three mismatches have `ShowNotification` 1; the two `State` 2 tasks Task Manager
    shows Enabled (MSI Center, Mobile devices) have no `ShowNotification`. **Rule adopted
    (observed, undocumented):** enabled when `State` is 2 or 4 and `ShowNotification` is
    not 1. It gives 13 of 13 here, but it was fitted to these 13 entries, so it is not yet
    an independent test. `UserEnabledStartupOnce` (0 on all but Office Hub's 1) does not
    take part.

### Version resources: the fixed part, and why the exe needs a manifest (Phase 9, item 4; `core/file_version_win.c`)

Sources (Microsoft Learn, read 2026-12-03): GetFileVersionInfoExW (the flags: with
`FILE_VER_GET_NEUTRAL` the strings come from the MUI file if there is one and the fixed part
from the language-neutral file; the page says nothing about how the file is loaded),
VerQueryValueW, VS_FIXEDFILEINFO (`dwSignature` 0xFEEF04BD), LoadLibraryExW (for comparison:
`LOAD_LIBRARY_AS_DATAFILE` is documented to do nothing "to execute or prepare to execute the
mapped file"), "Targeting your application for Windows" (an app not targeting Windows 8.1 or
later gets the Windows 8 version, 6.2, from GetVersion and GetVersionEx; the `supportedOS` id
`{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}` covers Windows 10 and Windows 11).

- **No code of the file runs:** `test_file_version_win` reads the version of a DLL whose
  `DllMain` leaves a marker file; no marker appears, and `LoadLibraryW` of the same DLL (the
  positive control) leaves one. The DLL has no version resource: error 1813
  (`ERROR_RESOURCE_TYPE_NOT_FOUND`).
- **Without a manifest the numeric version of Windows' own files is wrong.** The first run
  (2026-12-03, release build with no manifest) read kernel32.dll as **6.2**.26100.9974 while
  its FileVersion text and its Properties tab say 10.0.26100.9974. Over the whole PC
  (`--dump versions`, `tests\oracle\compare_versions.ps1` against .NET's FileVersionInfo, which
  runs in PowerShell, a manifested program): elevated, 75 of 232 distinct files had different
  parts, every one a Windows file read as 6.2 (unelevated 55 of 200). Learn's page names only
  GetVersion and GetVersionEx; the version-resource case is reported in Microsoft Q&A, "Why
  does GetFileVersionInfo return incorrect File Versions for DLLs?" (2025-05-28): 6.2.22621.2506
  for a System32 DLL whose Properties tab showed 10.0.22621.2506, and 10.x once the calling
  program had a manifest with that `supportedOS` id. The explanation there comes from an MVP and
  other community members, **not Microsoft staff**, and the mechanism is not confirmed; only the
  fix was tested, independently, by two of them. What we measured ourselves is above, and
  `tests/manifest_check.cmake` and `test_file_version_win` now hold it.
- **The manifest** (owner's decision A, 2026-12-03; `src/winperf-mcp.manifest`): exactly the
  Windows 10/11 `supportedOS` id and `requestedExecutionLevel asInvoker`; the linker's own
  default entry is off (`/MANIFESTUAC:NO`). The code calls none of GetVersion, GetVersionEx or
  VerifyVersionInfo.
- **Text and numbers disagree for some third-party files**, independently of the manifest (the
  first run, elevated): the fixed part has four 16-bit numbers, the texts are free-form.
  `eaanticheat.gameservice.exe` text 1.0.12317156.0, parts 1.0.61924.0 (12 317 156 modulo
  65 536); `lghub_agent.exe` 2026.8.1032159 against 2026.8.2159.0; NVIDIA Broadcast UI 1.4.0.29
  against 219.0.0.0; DiscordSystemHelper 0.1.0 against 1.0.0.0; NVIDIA's containers' ProductVersion
  `gcomp_rel 36602504`. An advisory usually quotes the text (or the product's own version), so a
  tool shows both.
- **The texts differ from .NET's for many Windows files** (46 elevated): ours, the build in the
  fixed part (10.0.26100.9818), .NET's an older one or `.1` (10.0.26100.1): .NET reads the
  strings from the MUI file. Ours agrees with the fixed part and the Properties tab (to confirm
  with the owner's screenshots). Where a file has strings only in a table other than its
  translation's first (NVIDIA containers, EasyAntiCheat), we find them through the US English
  fallback and .NET gives none.
- Cost (elevated): 414 process paths 54 ms, 315 service programs 39 ms, 59 startup programs
  7.5 ms.
- **Local fixed drives only** (owner, batch 4): the reader classifies the resolved path first
  (`fv_classify`): `\\server\share` and `\\?\UNC\` are network paths, `\\.\` and other `\\?\`
  forms device paths, and a drive letter is read only when `GetDriveTypeW` on its root says
  `DRIVE_FIXED` (it takes the root directory, not the file).
  `DRIVE_REMOTE` (a mapped drive), `DRIVE_REMOVABLE`, `DRIVE_CDROM`, `DRIVE_RAMDISK` and unknown
  types are skipped with a reason. The rule follows Windows' own drive type, not the bus: the
  owner's USB Samsung T7 Shield (E:) reports type 3, fixed (`Win32_LogicalDisk`, 2026-12-04),
  so programs on it are read.
- **The tools against .NET and Properties** (build 0b8731d, 2026-12-04, through the service;
  `tests\oracle\check_versions_tool.ps1`): `iCUE.exe` (process_detail), `iCUEUpdateService` and
  `EAAntiCheatService` (services_overview), the `Corsair iCUE5 Software` and `Steam` startup entries:
  all five fields the same as `Get-Item ... .VersionInfo`; `iCUEUpdateService.exe`'s Properties tab
  shows File version 5.54.46.0 and Product version 5.54.46, as ours. The wrap case reads text
  1.0.12317156.0, parts 1.0.61924.0, exactly as .NET (`FileBuildPart` 61924). `crashpad_handler.exe`:
  five nulls and no `degraded[]` entry; its Properties tab has no version lines. Steam shows why
  the text and the parts are both needed: product version text `01.00.00.02`, parts 1.0.0.2, while
  the file version is 11.23.65.88.
- **Sizes, measured on the PC:** `services_overview filter=all top_n=200` 69 741 characters, with
  `include_versions` 112 157 (+42 416 for 200 rows, about 212 a row, about 62 tokens);
  `startup_items` 14 189, with `include_versions` 19 377 (+5 188 for 59 entries, 14 of them
  without a program); `process_detail` 1 581-1 602 characters with the fields.
- **With the manifest** (build b9f28debaa04b71e, 2026-12-04 00:10-00:25 UTC): `mt.exe` shows
  exactly the two entries; kernel32.dll reads 10.0.26100.9974, as its Properties tab; parts
  differ from .NET's for **0** files (231 elevated, 201 unelevated; 75 and 55 before). Nothing
  else moved: `--dump startup`, `access` (every field of the 408 processes in both runs,
  command-line lengths and hashes included), `services` (only three on-demand services
  starting or stopping between the runs) and `drive` (only live counters) are identical before
  and after; the system, events and command-line oracles pass; services match `Get-Service` and
  `Win32_Service` (states and pids 315 of 315); the processes oracle passed with the old exe and
  twice with the new one, after one run with five memory figures outside the 1 MiB limit (busy
  processes between the two readings: svchost, NortonSvc, AGMService). The service starts with
  the manifest under its cut-down token (SeChangeNotifyPrivilege only, write-restricted), its
  process-event session running.

## 16. Services and their configuration (Phase 5, `core/services_cfg*.c`)

Sources (Microsoft Learn, read 2026-11-28): OpenSCManagerW, EnumServicesStatusExW,
OpenServiceW, "Service Security and Access Rights", QueryServiceConfigW,
QueryServiceConfig2W (`SERVICE_CONFIG_DELAYED_AUTO_START_INFO`,
`SERVICE_CONFIG_TRIGGER_INFO`), GetSystemWindowsDirectoryW.

- Rights: `SC_MANAGER_ENUMERATE_SERVICE`, then `SERVICE_QUERY_CONFIG` per service.
- `origin` is "windows" when the program is under the Windows directory (or written
  `\SystemRoot\`, `%SystemRoot%\`, `%windir%\`); the company is self-reported and read only
  for the others.
- Accounts: LocalSystem, LocalService, NetworkService by name; `NT SERVICE\...` is
  "service account"; any other is "user account".
- **Measured 2026-11-28** (`--dump services`): 314 services, 153 running, 29 auto-start with
  origin "other". Unelevated, one configuration was refused (`McmSvc`); elevated, none.
  The list and every configuration: 70-80 ms wall; version resources 65 ms cold, 8 ms
  warm; CPU 0-31 ms. Microsoft products outside the Windows folder (ClickToRunSvc,
  Defender's MDCoreSvc, WSLService, edgeupdate) show `origin: other` with company
  Microsoft, as designed.

## 17. Service, named pipe and token (Phase 6, `src/svc/`)

Read on Microsoft Learn 2026-11-29, before any code that depends on it (design section 13,
owner's condition). Each entry: what the page says, then what we do. "Measure" marks what
the documentation leaves open; Part B measures it on the owner's PC before the code that
needs it is fixed.

1. **Required privileges** (`SERVICE_REQUIRED_PRIVILEGES_INFOW`). If a list is set, the SCM
   removes the privileges not in it from the process token when the process starts.
   SeChangeNotifyPrivilege is never removed. The change takes effect at the next service
   start. The page does not say what an empty list means. **We list
   `SeChangeNotifyPrivilege` explicitly**, so the list is never empty. After start, the
   service logs its token's privileges, and a test of the install checks that only that one
   remains.
2. **Service SID type** (`SERVICE_SID_INFO`). `SERVICE_SID_TYPE_RESTRICTED` (3) adds the
   service SID, World (S-1-1-0), the service logon SID and the write-restricted SID
   (S-1-5-33) to the token's restricted SID list. The page says **the change takes effect
   the next time the system is started**, not at the next service start. Install says so.
   Part B measures whether the first start after install already has the restricted token.
   If not, it reboots once before the token checks. Measure: `CreateNamedPipeW`, PDH, NVML,
   DXGI and the log write under the restricted token. If one fails, the owner is told before
   any change to `SERVICE_SID_TYPE_UNRESTRICTED` (owner's condition for A1).
3. **Identification without SeImpersonatePrivilege** (`ImpersonateNamedPipeClient`). All
   impersonate functions allow the requested impersonation if the requested level is below
   SecurityImpersonation (such as SecurityIdentification), among other cases. So a service
   with no SeImpersonatePrivilege can identify a client that connected at Identification
   level. If the function fails, the client is not impersonated and no request may be
   executed: we refuse the connection. Impersonation uses the context of the last message
   read, so it is called after the first frame's bytes are read and **before** they are
   parsed.
4. **`FILE_CREATE_PIPE_INSTANCE`** ("Named Pipe Security and Access Rights").
   `FILE_APPEND_DATA` and `FILE_CREATE_PIPE_INSTANCE` have the same definition, so
   `FILE_GENERIC_WRITE` also grants permission to create a pipe instance. Use the individual
   rights. **The user's ACE therefore lists individual rights:** `FILE_READ_DATA`,
   `FILE_WRITE_DATA`, `FILE_READ_ATTRIBUTES`, `FILE_READ_EA`, `READ_CONTROL`, `SYNCHRONIZE`.
   It does not include `FILE_WRITE_ATTRIBUTES` / `FILE_WRITE_EA`, which a client does not
   need. The values come from `winnt.h` at build time, written as the named constants, never
   as a typed-in mask. A unit test asserts that the mask lacks 0x4.
5. **Owner check on the client side** (`SE_OBJECT_TYPE`, `GetSecurityInfo`).
   `SE_KERNEL_OBJECT` is "a local kernel object; GetSecurityInfo and SetSecurityInfo support
   all types of kernel objects". "To retrieve a named pipe's security descriptor, call the
   GetSecurityInfo function." So the call is `GetSecurityInfo(pipe, SE_KERNEL_OBJECT,
   OWNER_SECURITY_INFORMATION, ...)`. The client handle needs `READ_CONTROL`, which item 4's
   ACE grants and the client requests explicitly. Measure: a client handle without
   `READ_CONTROL` is refused (expected), with it accepted.
6. **Session ids and remote clients** (`CreateNamedPipeW`, `GetNamedPipe*SessionId`).
   - `FILE_FLAG_FIRST_PIPE_INSTANCE`: a later instance fails with `ERROR_ACCESS_DENIED`.
     The same error comes back when instance settings differ, so the service tells the two
     apart by attempting a client connection (design 3.1).
   - `PIPE_REJECT_REMOTE_CLIENTS` (8): remote connections are rejected automatically.
   - `nMaxInstances` 1-255, the same in every instance.
   - `nDefaultTimeOut` 0 means 50 ms for `WaitNamedPipe(NMPWAIT_USE_DEFAULT_WAIT)`. We pass
     an explicit wait instead.
   - `GetNamedPipeServerSessionId` / `GetNamedPipeClientSessionId` return the session id for
     a pipe handle.
   - **Wording to measure:** both pages say the handle "must be created by the
     CreateNamedPipe function", which reads as the server end. The proxy calls
     `GetNamedPipeServerSessionId` (and `GetNamedPipeServerProcessId`) on its **client**
     handle (design 3.2), and the service does the same when it reports who holds a taken
     name.
     - Part C measures it on a client handle against the running service: it should give
       session 0 and the service's pid.
     - If the call fails on a client handle, the proxy's session check needs another source,
       and the owner is told before the check is changed.
   - With `NULL` security attributes, a pipe grants read to Everyone and anonymous. We
     always pass an explicit descriptor.
7. **Integrity label** ("Mandatory Integrity Control").
   - An object without an integrity SID is treated as medium.
   - By default, objects are created with `SYSTEM_MANDATORY_LABEL_NO_WRITE_UP`.
   - "Objects you create receive your integrity level". For a service, that could mean a
     **System**-level label, which a Medium client could not write to.
   - So the explicit `S:(ML;;NW;;;ME)` is required, not just tidy.
   - The page does not cover setting a label below one's own level. Measure: the pipe's
     label read back (`LABEL_SECURITY_INFORMATION`) is Medium, a Medium client can write,
     and a Low one cannot.
8. **`TokenElevation`** (`TOKEN_ELEVATION`): "nonzero if the token has elevated
   privileges". Nothing on Learn covers a cut-down LocalSystem token. Measure: the value in
   the service. If it is 0, the envelope's `elevated` in service mode is "the token holds the
   SYSTEM SID" (design 5.5).
9. **QPC across sleep** ("Acquiring high-resolution time stamps"). QPC counts "including the
   time when the machine was in a sleep state such as standby, hibernate, or connected
   standby". It is monotonic, and its frequency is fixed at boot.
   - So **a delta that spans a sleep would be divided by the sleep time too**.
   - The ring buffer never computes one: a suspend or resume, or an interval over twice the
     nominal one, is a gap.
   - (`QueryUnbiasedInterruptTime` excludes sleep. It is not used for rates, because tools
     already use QPC.)
   - Tool windows: a window aborted by a suspend is a tool error (design 1.6).
10. **Control codes** (`LPHANDLER_FUNCTION_EX`, `SERVICE_DELAYED_AUTO_START_INFO`, "System
    power states").
    - **POWEREVENT** (0xD): `dwEventType` is a `WM_POWERBROADCAST` wParam (`PBT_*`).
    - **SESSIONCHANGE** (0xE): `lpEventData` is a `WTSSESSION_NOTIFICATION`. A logon is
      reported only if the service is fully loaded first.
    - **TIMECHANGE** (0x10): `SERVICE_TIMECHANGE_INFO`.
    - **STOP**: the service must stop and return `NO_ERROR`; no further codes follow.
    - **SHUTDOWN**: about 20 s are available.
    - **The handler is invoked by the control dispatcher in the service's main thread**, must
      return at once, must not take a lock, and the SCM reports an error after 30 s. This is
      exactly design section 7: it sets an event or an atomic flag and returns.
    - **Delayed auto-start**:
      - "after other auto-start services are started plus a short delay"; MS-SCMR:
        "approximately two minutes";
      - "no specific time guarantee";
      - the change takes effect at the next system start;
      - `ServiceMain` runs at `THREAD_PRIORITY_LOWEST` until the service reports
        `SERVICE_RUNNING`.
      - So we report RUNNING as soon as the pipe and the sampler are set up, before the
        first (heavier) PDH work.
    - **Fast Startup**:
      - It "logs off user sessions, but the contents of kernel (session 0) are written to
        hard disk".
      - On resume from hibernation, "drivers and services are notified but aren't
        restarted".
      - A full shutdown (S5) happens on Restart or when an application calls a shutdown API.
      - So **"Shut down" then power on restores the running service (same pid, ring buffer
        intact) and must show a sleep-type gap. "Restart" starts a new process with an empty
        ring.** This sets the expected results of Part C's two reboot tests (owner's addition
        3).
11. **DXGI and NVML in session 0.** Nothing on Learn covers DXGI adapter enumeration from
    a service. "DXGI overview" says the first adapter returned is the one showing the
    desktop's primary display, which session 0 does not have. Measure (Part B, step 7):
    `--dump gpu` run inside the service account (a `--probe` mode of the service). If DXGI
    enumerates no hardware adapter there, the GPU tools move to the front-end list
    (design section 6).

**Measured on the owner's PC (2026-11-29, first install, release build).** From the
install's output, `sc.exe qc / qprivs / qsidtype / qfailure`, `icacls`, and the service's
start log:

- **Item 1 (required privileges): confirmed.** The token holds 1 privilege,
  `SeChangeNotifyPrivilege`. SeDebugPrivilege and every other privilege are absent.
  `sc.exe qprivs` shows the same list.
- **Item 2 (SID type): write-restricted on the very first start**, before any restart:
  `token: write-restricted yes`. Learn's "takes effect the next time the system is started"
  did not hold here; the service start was enough. The log write under the restricted token
  worked: the data folder grants the service SID modify.
- **Item 8 (`TokenElevation`): `TokenIsElevated 1`** for the cut-down LocalSystem token. So
  the envelope's `elevated` needs no special case in service mode.
- **The first pipe instance was created**, with the Medium label (item 7: creating with a
  label below the creator's level works). **The second failed, with error 5.** Creating an
  instance of an existing pipe is an access check against that pipe's DACL, and the rights
  asked for (duplex read and write, and `FILE_CREATE_PIPE_INSTANCE`) include writes. A
  write-restricted token must also pass the check against its restricting SIDs (the service
  SID, World, the logon SID, the write-restricted SID), and the DACL named only SYSTEM and
  the user.
  - **Fix:** the DACL grants the service's own SID `FILE_GENERIC_READ | FILE_GENERIC_WRITE`
    (which includes `FILE_CREATE_PIPE_INSTANCE`). Only processes running with that SID,
    which means this service, hold it.
  - The user's rights, the owner (SYSTEM) and the proxy's owner check are unchanged. D14
    stays as approved, with no unrestricted SID.
- **Folders:** `C:\Program Files\winperf-mcp` inherits Program Files' list (TrustedInstaller,
  SYSTEM, Administrators full; Users, ALL APPLICATION PACKAGES read and execute; CREATOR
  OWNER inherit-only). `C:\ProgramData\winperf-mcp` has exactly SYSTEM F, Administrators F,
  `NT SERVICE\winperf-mcp` M and the user R, nothing inherited. Both pass
  `svc_dir_admin_only`.

**Measured with `--probe-pipe` (2026-11-29, debug client as the user, release service).**

- **Item 6: `GetNamedPipeServerSessionId` and `GetNamedPipeServerProcessId` work on a
  client handle.** They gave `session 0` and `pid 21484`, the service's pid in its own log.
  The pages' wording ("created by CreateNamedPipe") is narrower than the behaviour, and the
  proxy's session check stands as designed (3.2).
- **Item 5: the owner read on a client handle** (`GetSecurityInfo(SE_KERNEL_OBJECT,
  OWNER_SECURITY_INFORMATION)`, with `READ_CONTROL` in the requested rights) **is
  LocalSystem.**
- **Client rights:** the client asks for exactly `SVC_PIPE_USER_MASK`. A generic write
  (`FILE_GENERIC_WRITE`) would also ask for append (create-instance), write-attributes and
  write-EA, which the pipe does not grant.
- **Item 11: DXGI and NVML work in session 0.** `gpu_activity` through the service listed
  "NVIDIA GeForce RTX 4060 Ti" (DXGI) with its engines and memory, and NVML's temperature
  (42 C), fan, power (13.4 W) and clocks, with `degraded: []`. The GPU tools stay routed to
  the service (svc_policy.c); no change.
- **What elevation adds, seen:** `process_detail` on `lsass.exe` through the service gave
  `image_path`, `priority_class` and `affinity_mask`, with `degraded: []`, `via_service
  true` and `elevated true`. Unelevated, `lsass` refuses `PROCESS_QUERY_LIMITED_INFORMATION`
  (COLLECTOR_NOTES 7).
- **Routing again in the service:** `startup_items` sent by the probe got `unknown_tool`
  and a WARN line; it never ran.

**DLL loading in the service** (owner's addition 2; "Dynamic-link library search order",
`SetDefaultDllDirectories`, `/DEPENDENTLOADFLAG`):

- `/DEPENDENTLOADFLAG:0x800` (`LOAD_LIBRARY_SEARCH_SYSTEM32`) limits the search for a
  module's **static imports** to System32. It is honoured from Windows 10 1607, and DUMPBIN
  `/LOADCONFIG` shows it.
- `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)` sets the process-wide default for
  later loads. It cannot be undone, and a `LoadLibraryEx` with explicit `LOAD_LIBRARY_SEARCH`
  flags overrides it. The page does not say whether plain `LoadLibrary` follows it. We have
  no plain `LoadLibrary` (grep: the only explicit load is NVML's `LoadLibraryExW` with
  `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32` and a full System32
  path).
- Both apply to the one exe, in every mode. `SetDefaultDllDirectories` is the first call in
  `wmain`.
- **Exception: the `asan` preset**, whose `/MD` runtime and ASan DLL load from Visual
  Studio's folder, not System32. The link flag is left off there, and a test checks the flag
  in release and debug with `dumpbin /loadconfig`.
- COM in-process servers (shell link, Task Scheduler) are loaded by COM from their
  registered full paths. They are not affected and need no change.

**Part C measurements** (2026-11-29, the owner's PC, Windows 11, build `d8c6915f3251e4e8`;
scripts `scripts\pipe-limits.ps1` and `scripts\service-state.ps1`, snapshots in the
git-ignored `build\p6-reboot.txt`):

- **Other accounts are refused by the pipe's access list.** `--probe-pipe` as LOCAL SERVICE
  (a scheduled task), and as two temporary standard accounts signed in with fast user
  switching (wptest, wptest2 in session 2): `state: refused`, Windows error 5, every time.
  Nothing reaches the service, so nothing is logged.
- **D16 holds.** Through the service (`via_service` and `elevated` true), `process_detail`
  on wptest2's `powershell.exe` (session 2) gave `image_path`, `package`, `priority_class`,
  `affinity_mask`, `eco_qos` and every `start_module` as `null`, with "belongs to another
  user's session; not revealed by the service". The same call on the owner's own
  `powershell.exe` (session 1) read them all. The process-list facts (name, session,
  memory, threads) were shown for both.
- **Frame limits.** A length header over 64 KiB, of 4294967295 or of 0: `too_large`. A body
  of exactly 65536 bytes is read in full (`bad_frame`: not JSON), so the cap is exact. A call
  before the hello: `bad_frame`. A partial frame and a silent connection are dropped after
  5.0 s. After an error the service waits for the client to close (CLOSING): a client that
  sends more meanwhile is disconnected at once and Windows discards the unread reply, so
  the client of an oversized body sees only the close (the log says `too_large`). The
  service served normally afterwards.
- **A stop during a call**, first measurement: the window was aborted, but the service
  exited 1 ms later and its `stopping` reply was lost. `DisconnectNamedPipe` discards what
  the client has not read, and the proxy reads the length before the body. Fixed: a last
  reply waits for the client to close during a stop too, for at most 2 s (`STOP_DRAIN_MS`).
  After the fix: the front-end got `stopping`; `Stop-Service` took 262 ms; exit code 0.
- **Sleep during a call:** `power: suspend`, the window aborted 19 ms later, and
  `aborted_sleep` was read by the front-end after the wake (about 35 s asleep), which ran the
  call again itself. The same process served afterwards.
- **Restart:** the service stopped cleanly at shutdown ("stop requested", "service
  stopped"). After boot it was `Stopped` with exit code 1077 (never started since boot)
  until the delayed start, 2 min 16 s after boot, as a new process. Meanwhile calls ran
  in-process.
- **Shut down with Fast Startup on:** the service is **hibernated, not stopped**. The same
  pid and the same `LastBootUpTime` after power-on, and the log shows `power: suspend`, then
  "the system time was changed", then `power: resumed`. It served at once after sign-in,
  with no delayed-start gap. History (PR 2) must therefore expect a suspend/resume pair and
  a clock change, not a new process, after a power-on; and a new process with a gap of
  2 minutes or more after a restart.
- **Clients:** Claude desktop and Antigravity, with the installed front-end updated, both
  report `service.state: running`, `via_service: false` for `server_info` and `true` for
  `top_processes`.

## 18. History sampler cost (Phase 6 part 2, `--dump sampler`, `core/sampler_sys*.c`)

Read on Microsoft Learn 2026-11-29:

- **`QueryThreadCycleTime`** counts "cycles spent in both user mode and kernel mode", and
  Learn says: do not convert them to elapsed time, because CPUs implement the timer
  differently. So `--dump sampler` measures the rate on this machine (a 200 ms busy loop at
  the start and the end) and reports `GetProcessTimes` over the whole loop as an
  independent check. Neither the dump nor the service assumes a rate.
- **`MEMORYSTATUSEX`:** `ullAvailPageFile` is "the maximum amount of memory the current
  process can commit", and the page points to `GetPerformanceInfo` for the system-wide
  figures. So the sampler's light read is `GetSystemTimes` + `GetPerformanceInfo`
  (`CommitTotal`, `CommitLimit`, `PhysicalAvailable`), not `GlobalMemoryStatusEx`. The idle
  run below still used `GlobalMemoryStatusEx`; the busy run measures the corrected read.

**Measured idle** (2026-11-29 19:54-20:04 UTC, release, unelevated, 400 processes, 7 749
threads, 599 ticks at 1 s, `build\p6-sampler-idle.json`). Microseconds per tick:

| Stage | mean | p50 | p95 | max |
|---|---|---|---|---|
| `sys_light` (GetSystemTimes + GlobalMemoryStatusEx) | 73 | 54 | 156 | 296 |
| `free` (the snapshot from two ticks ago, the delta's scratch) | 135 | 110 | 287 | 585 |
| `proc_take` (one process snapshot) | 5 806 | 4 811 | 9 289 | 10 787 |
| of which the `NtQuerySystemInformation` call (wall) | 4 775 | 3 952 | 7 749 | 8 795 |
| `delta` (proc_delta_compute + top 5 CPU, top 3 I/O) | 381 | 343 | 553 | 927 |
| `tick` (the four above) | 6 395 | 5 304 | 10 200 | 11 961 |
| `sys_full` (sys_snapshot_take, for comparison) | 150 | 146 | 198 | 296 |

- Calibration 2 058.5 and 2 093.1 cycles/us. `GetProcessTimes` over the loop: 6 641 us per
  tick including `sys_full`, so 6 491 us without it, 1.5 % above the cycle figure. 0 late
  ticks; intervals 0.984-1.016 s.
- **At 1 Hz the whole tick is 0.64 % of one core, 6.4 times the 0.1 % target** (DESIGN.md
  section 4). Three quarters of it is inside Windows' process-list call, so no change on our
  side can close the gap.
- **Owner's decision (2026-11-29): system totals every 1 s, process snapshot every 10 s.**
  Cost, with `free` counted in the 1 Hz part (conservative: it belongs to the process tick,
  and the ring buffer allocates its snapshot buffers once):
  - 1 Hz part: 73 + 135 = 208.5 us/s = 0.021 %;
  - process part: (5 806 + 381) / 10 s = 618.7 us/s = 0.062 %;
  - **total 0.083 % of one core**; with the `GetProcessTimes` figure (+1.5 %), 0.084 %.
- **p95.** The full tick's p95 over 10 s is 10 200 / 10 = 0.102 %, but that counts the 1 Hz
  part once per 10 s. Counted every second, a 10 s period whose process tick is at p95
  costs (9 289 + 553) / 10 + 208.5 = 1 193 us/s, **about 0.12 %** (a sum of the stages' p95s,
  so slightly high). The budget is an average: the adaptive rule (design 8.3) judges a
  rolling average, not single ticks.
- The p50-p95 spread (5.3 vs 10.2 ms) is consistent with the thread running on a P-core or
  an E-core of the i7-13700F; not measured separately.
- **Brief processes:** 274 starts and 279 exits in the 10 idle minutes (about 27 a minute),
  seen at 1 Hz. At 10 s, a process that lives less than 10 s is usually not seen at all
  (FINDINGS, the WmiPrvSE/TPM note; A7).
- One snapshot's arena: 1.5 MB at most; the delta's scratch 64 KiB.

**Measured busy** (2026-11-29 20:19-20:29 UTC, the same build with the corrected light read,
`build\p6-sampler-busy.json`): a YouTube video playing, a browser and an IDE open, and the
debug preset rebuilt from scratch in a loop. 420 processes, 8 179 threads, 599 ticks:

| Stage | idle mean | busy mean | busy p95 |
|---|---|---|---|
| `sys_light` (idle: GlobalMemoryStatusEx; busy: GetPerformanceInfo) | 73 | 266 | 441 |
| `free` | 135 | 95 | 166 |
| `proc_take` | 5 806 | 5 904 | 9 054 |
| of which the Windows call (wall) | 4 775 | 4 992 | 8 584 |
| `delta` | 381 | 473 | 731 |
| `tick` | 6 395 | 6 738 | 10 273 |
| `sys_full` | 150 | 228 | 415 |

- **Cost per thread is flat:** `proc_take` 0.749 us per thread idle, 0.722 busy; the
  Windows call alone 0.616 and 0.610. The load added 5.5 % threads (7 749 -> 8 179) and
  `proc_take` grew 1.7 %. A build's load is short processes, not threads: **7 033 starts
  and 7 036 exits** in the 10 minutes (about 12 a second), which is what grew `delta`.
- **Budget at B1's rates:** 1 Hz part (266 + 95) = 361 us/s = 0.036 %; process part
  (5 904 + 473) / 10 s = 638 us/s = 0.064 %; **total 0.100 %**. With `GetProcessTimes`
  (7 240 us per tick, 7 012 without `sys_full`, 4.1 % above the cycle figure): **0.104 %**.
  So under this load 10 s is at the target, and B2's step is what keeps the sampler in
  budget: at 15 s the same figures give 0.079 %.
- **The 1 Hz part grew most** (73 -> 266 us). The read changed between the two runs
  (GlobalMemoryStatusEx -> GetPerformanceInfo), so load and source cannot be told apart
  from these two runs alone. `sys_light` runs first after the sleep, and `sys_full` right
  after the tick's work, so the two are not a fair comparison of each other either.
- Intervals 0.895-1.112 s, 0 late. The last tick's busiest process was `WmiPrvSE.exe` at
  107 % of one core (one tick; FINDINGS 2a).

**Measured idle again, with the corrected read** (2026-11-29 20:33-20:35 UTC, 119 ticks,
409 processes, 7 983 threads, `build\p6-sampler-idle2.json`): `sys_light` 190 us mean
(p95 289), `free` 60, `proc_take` 4 513 (Windows call 3 737), `delta` 350, `tick` 5 112;
calibration 2 092.0 / 2 096.6 cycles/us.
- So `GetPerformanceInfo` costs about 117 us more than `GlobalMemoryStatusEx` at idle (190
  vs 73), and the busy load added about 76 us more (266). Learn's commit figures need it.
- `proc_take` was 22 % lower than in the 10-minute idle run (4 513 vs 5 806) on about the
  same thread count: runs vary that much. Budget at 10 s from this run: (190 + 60) +
  (4 513 + 350) / 10 = 736 us/s = **0.074 %**. From the 10-minute run with the corrected
  1 Hz read: (190 + 135) + 618.7 = **0.094 %**. The ring buffer allocates its snapshot
  buffers once, so its `free` is near 0; the one-hour run (Part C) measures the real figure.
- With the step-down threshold at 0.090 % (design 8.3), an idle PC near 0.094 % would stay
  at 15 s after a load. That is within budget, only slower to return.


## 19. The process-event session's permissions (Phase 7, A7 / D20, `svc/svc_etw_*_win.c`)

**The refusal (2026-11-30 14:22 UTC, release build of `phase-7-etw`, service pid 10144).** With
the switch on, `sc start winperf-mcp probe-etw`: the token lines show 1 privilege
(SeChangeNotifyPrivilege), TokenIsElevated 1, write-restricted yes; `StartTrace` returned
**5 (access denied)** for a real-time session, keyword 0x10, 48 x 8 KiB buffers; nothing after
it was reached (the log said 0 for those steps; now "not reached"). `logman query -ets`
afterwards: no `winperf-mcp` session.
The same session started from an elevated terminal (`--dump procevents`, unrestricted admin
token) without error.

**Owner's decision (2026-11-30): option 1, first grant only.** `NT SERVICE\winperf-mcp` gets
rights on our own session's GUID, `{F7188795-0DF9-4EE9-912E-66A0C80FC2AD}` (set as
`Wnode.Guid`; made for this project, used by nothing else). No generic-all; each right named:

| Right | Value | What Learn says it allows (EventAccessControl, Rights) | Set on | Measured (round 1) |
|---|---|---|---|---|
| `TRACELOG_CREATE_REALTIME` | 0x20 | starting or updating a real-time session | session GUID | **granted, needed**: the refused call was `StartTrace` |
| `TRACELOG_ACCESS_REALTIME` | 0x400 | consuming events in real time | session GUID | not granted: `OpenTrace` and `ProcessTrace` succeeded without it |
| `WMIGUID_QUERY` | 0x1 | querying information about the session | session GUID | not granted: `ControlTrace` QUERY succeeded without it |

Source: Microsoft Learn, *EventAccessControl function (evntcons.h)*, the Rights parameter and
Remarks (read 2026-11-30): by default only administrators, Performance Log Users and services
running as LocalSystem, LocalService or NetworkService may control sessions; real-time
consumers need `TRACELOG_ACCESS_REALTIME` or Performance Log Users. *EVENTSECURITYOPERATION*:
`EventSecurityAddDACL` adds an entry and keeps the current DACL (`SetDACL` clears it).
*EventAccessRemove*: removes the stored permissions, and the defaults apply again.
Not documented on those pages: which right stopping a session needs, and what "the current
DACL" is for a GUID with no stored value. Both are measured, not assumed (`--etw-access show`
before and after; the probe logs the STOP code).

**The minimum is measured, round by round** (each `grant` first removes the previous one, so
each round has exactly the rights named): `create_realtime` alone, then adding
`access_realtime`, then `query`, until StartTrace, OpenTrace, ProcessTrace, QUERY and STOP all
succeed. The result replaces the provisional `INSTALL_RIGHTS` (all three) in
`svc_etw_access_win.c`.

**Results (2026-11-30, release build of `phase-7-etw`, switch on):**
- **Before any grant** (`--etw-access show`, no stored value): ETW's default DACL for a GUID,
  owner and group Administrators; Everyone 0x1800; SYSTEM, LOCAL SERVICE, NETWORK SERVICE and
  Administrators 0x00120FFF each; Performance Log Users 0x0EE5; Performance Monitor Users 0x4;
  ALL APPLICATION PACKAGES and one capability SID (S-1-15-3-1024-...) 0x1800. The service SID
  is not in it. SYSTEM already holds every session right, so the first refusal can only come
  from the write-restricted token: its restricting SIDs (the service SID among them) are
  checked for write-type rights only.
- **`EventSecurityAddDACL` on a GUID with no stored value starts from that default DACL** and
  appends our entry: every default entry was kept, Administrators included (so an
  administrator can still stop our session with `logman`). Measured with the before/after
  print; not documented on the pages above.
- **Round 1, `grant create_realtime`** (service pid 35552, 14:53:58-14:54:08 UTC): StartTrace
  0, EnableTraceEx2 0, OpenTrace 0, consumer thread 0, ControlTrace QUERY 0, ControlTrace STOP
  0, CloseTrace 0, ProcessTrace 0, thread not timed out; 52 events in 10 s (26 starts, 26
  exits); 48 buffers of 8 KiB (min 48, max 64); 0 lost, 0 real-time buffers lost, 38 buffers
  written. `logman query -ets` afterwards: no `winperf-mcp` session.
- **So the minimum is `TRACELOG_CREATE_REALTIME` alone**, and `--install-service` grants only
  that. Stopping needed no right beyond it. `EnableTraceEx2` passed on the provider's own
  descriptor (SYSTEM 0x00120FFF; `TRACELOG_GUID_ENABLE` is not a write-type right), so **no
  grant on the Kernel-Process provider GUID is needed**, and none is proposed.
- The SDDL shows our entry as `(A;;WP;;;S-1-5-80-...)`: SDDL spells mask 0x20 with the
  directory-service letters `WP`. It is 0x20, `TRACELOG_CREATE_REALTIME`; the readable line
  above it says so.
- **Control round** (2026-11-30 15:05 UTC, service pid 31784): `--etw-access remove` (done, 0;
  the value absent afterwards, the default DACL printed), then the probe: `StartTrace` **5**
  again, every later step not reached. Then `grant create_realtime` again (done, 0; the same
  descriptor as round 1). So the grant, and nothing else, is what lets the service start it.

**The Kernel-Process provider's own descriptor, read 2026-11-30 (not changed).** Value
`22fb2cd6-0e7b-422b-a0c7-2fad1fd0e716` under `HKLM\SYSTEM\CurrentControlSet\Control\WMI\Security`,
REG_BINARY, 124 bytes, decoded by hand and by script: self-relative (control 0x8004: DACL
present, no SACL); owner and group `BUILTIN\Administrators` (S-1-5-32-544); DACL revision 2,
three allow entries: SYSTEM (S-1-5-18) 0x00120FFF; LOCAL SERVICE (S-1-5-19) 0x00000080
(`TRACELOG_GUID_ENABLE` only); Administrators 0x001207FF. The owner's reading, confirmed.
A grant on this GUID is **not approved**. If the rounds show `EnableTraceEx2` refused, the
proposal goes to the owner first: one added entry for `NT SERVICE\winperf-mcp` with 0x80 only,
the three entries and the owner unchanged, the original bytes saved twice and verified, and
"remove" restoring exactly those bytes (never deleting the value).

## 20. Process events: delivery, loss and cost (Phase 7 Step 0, `--dump procevents`)

Elevated, release build of `phase-7-etw`, session `winperf-mcp-procevents-dump-<pid>` (no fixed
GUID), keyword 0x10, level 4, real-time, FlushTimer 1 s, 8 KiB x 48 buffers (2 per logical
processor; max 64), per-processor buffering, TDH parsing of every property on (`tdh=1`).

| | idle (14:24-14:34 UTC) | busy (15:07-15:17 UTC) |
|---|---|---|
| load | none | `scripts\build-loop.ps1`: the debug preset rebuilt from scratch 91 times in 11.1 min (about 7 s each, all exit 0), covering the whole run |
| Kernel-Process events delivered | 2 874 (1 436 start, 1 438 stop) | 7 476 (3 871 start, 3 605 stop) |
| events lost (`EventsLost`, at stop) | 0 | **84 668**, the first seen 10 s in |
| real-time buffers lost | 0 | 0 |
| `RTLostEvent` notices (Lost_Event provider, opcode 32) | 0 | 158 |
| buffers (number, free at the lowest reading) | 48, 42 | 48-49, 24 |
| delivery delay, event to callback, ms: p50 / p95 / p99 / max | 1 837 / 2 432 / 2 786 / 3 014 | 1 516 / 3 362 / 3 809 / 4 106 |
| consumer thread, us per delivered event: floor / ceiling (TDH) | 5.17 / 33.48 | 2.63 / 22.63 |
| consumer thread, % of one core: floor / ceiling | 0.0025 / 0.016 | 0.0033 / 0.0288 |

- **Under the build, 92 % of the events were lost** (84 668 of 92 302): delivered plus lost is
  about 154 events a second, roughly 77 process starts a second. The consumer kept up (no
  real-time buffer lost), the pool never reached its maximum (49 of 64) and readings every 10 s
  always found free buffers, so the cause is not shown by these figures. It is measured next,
  not guessed: the same load against four buffer settings (`scripts\procevents-matrix.ps1`:
  per-processor or shared buffering, 8 or 64 KiB), with readings every 2 s.
- **The busy cost per event is not the cost at the full rate.** It is per *delivered* event, at
  12.7 delivered a second; at 154 a second, batching may change it. The gate (design 2.6) is
  recomputed only from a run without loss.
- `RTLostEvent` arrives in the stream before the events of a buffer that had losses (Learn,
  RT_LostEvent): an in-band, timestamped loss marker for the fallback periods of design 2.3. Its
  events have id 0 and no payload; the parser keys on the provider GUID, never on the id alone.
- `CloseTrace` returned 7007 in the busy run: `ERROR_CTX_CLOSE_PENDING`, which Learn defines as
  success (ProcessTrace delivers what it already holds, then returns).
- **Layouts on this PC (TDH, both runs):** ProcessStart is id 1 **version 4**, ProcessStop id 2
  **version 2**; every field the history needs (ProcessID, ProcessSequenceNumber, CreateTime,
  ParentProcessID; on stop also ExitTime and ExitCode) is at a fixed offset before the first
  string. ImageName is a UTF-16 string on start (a full NT path) and an 8-bit string on stop.
- **Times:** CreateTime and ExitTime are FILETIMEs at 100 ns resolution, not clock ticks. Of the
  15 393 values in the two runs, 0 falls on a 15.625 ms tick, 1 is a whole millisecond, and
  13 784 (89.5 %) are not even whole microseconds. The burst test's tolerance therefore comes
  from the reference it is compared with (design section 5), not from the clock tick.

**The buffer matrix** (2026-11-30 15:27-15:35 UTC, `scripts\procevents-matrix.ps1`, 120 s each,
`tdh=0`, readings every 2 s, the same build loop running; `build\p7-matrix-*.json`):

| run | buffering, size, count (min-max) | delivered | lost | share lost | kernel memory |
|---|---|---|---|---|---|
| a | per processor, 8 KiB, 48-64 | 1 911 | 16 365 | 89.5 % | 49 x 8 = 392 KiB |
| b | shared, 8 KiB, 4-64 | 968 | 16 939 | 94.6 % | 4 x 8 = 32 KiB |
| c | per processor, 64 KiB, 48-64 | **0** | 18 311 | 100 % | 48 x 64 = 3 072 KiB |
| d | shared, 64 KiB, 4-32 | **0** | 18 197 | 100 % | 4 x 64 = 256 KiB |

- Every step returned 0 in every run (start, enable, open, ProcessTrace, query, stop, close).
- **Not a buffer shortage, as far as these readings show:** the loss rate was about 150 a second
  in all four runs, from the first reading (c: 321 lost by 2 s), while every reading found free
  buffers and the pool never grew past its minimum (b and d stayed at 4 of 64 and 32).
  `BuffersWritten` kept rising in c (2 470) and d (117) with nothing delivered, and the
  consumer thread used 5.2 ms (c) and 1.8 ms (d) in total. In a, delivery stalled for whole
  stretches (530 delivered from 6 s to 12 s while the loss rose from 458 to 1 372).
- **A leftover session was running during the runs:** `logman` at the end listed
  `winperf-mcp-procevents-dump-34100`, a pid that is none of the four runs (25488, 34712, 27172,
  35140) nor the idle (19040) or busy (33280) dumps. A dump stopped with Ctrl+C left its session
  behind (fixed: the dump now stops its session on Ctrl+C, Ctrl+Break or a closed window).
  Whether the leftover affects the loss is not known; the next runs stop it first and repeat a
  and c idle and busy.

**Second round** (15:48-15:55 UTC, the leftover session stopped first; `logman` listed no
`winperf-mcp` session before or after; `build\p7-matrix-*-idle.json`, `*-busy2.json`):

| run | condition | delivered | lost | share lost |
|---|---|---|---|---|
| a (per processor, 8 KiB) | idle, 60 s | 312 | 0 | 0 % |
| c (per processor, 64 KiB) | idle, 60 s | 290 | 0 | 0 % |
| a | build loop, 120 s | 1 457 | 16 616 | 91.9 % |
| c | build loop, 120 s | 1 194 | 16 872 | 93.4 % |

- The leftover session was not the cause of the loss (the 64 KiB runs now deliver; their earlier
  zero may have been). **The load is**, and the buffer setting makes no difference.
- **Events are lost while buffers are free, before any delivery:** run a under load, 272 lost by
  2 s with nothing delivered yet and 29 of 48 buffers free. A starved consumer would fill the
  buffers first; at about 150 events a second over 24 processors and a 1 s flush, even 8 KiB
  buffers do not fill. So neither our buffers nor our consumer explain it.
- **The lead, from Learn (Logging Mode Constants, EVENT_TRACE_INDEPENDENT_SESSION_MODE):** without
  that flag, "if an event cannot be published to one of the sessions that a provider is enabled
  to, the event will not get published to any of the sessions". Kernel-Process may be enabled in
  other sessions on this PC (about 40 run; Norton, Defender and Diagtrack among them): one of
  them failing under the build would lose the event for ours too. To test: run g (setting a plus
  the flag) under the same load, and `scripts\etw-sessions-with-provider.ps1` lists the other
  sessions with the provider. Runs e and f (the consumer thread raised to highest and time
  critical) test the starvation reading, which the figures above argue against.

**Third round: the cause** (16:09-16:15 UTC, the build loop 11:08:42-11:14:42 local, so run g had
about 88 s of its 120 s under load; `build\p7-matrix-*-busy3.json`):

| run | setting a plus | delivered | lost | share lost | consumer, us per event (floor / total) |
|---|---|---|---|---|---|
| a | nothing | 1 596 | 16 578 | 91.2 % | 2.99 / 31.57 |
| e | consumer thread at THREAD_PRIORITY_HIGHEST | 1 166 | 16 893 | 93.5 % | 4.71 / 38.17 |
| g | **EVENT_TRACE_INDEPENDENT_SESSION_MODE** | **13 332** | **0** | **0 %** | **0.41 / 0.55** |

- **The cause is another session, not ours.** With the flag, nothing was lost (and no
  `RTLostEvent` arrived) under the same build; without it, 91-94 % were. Learn, Logging Mode
  Constants: without the flag, an event that cannot be published to one of the sessions the
  provider is enabled to is published to none of them. Raising the consumer's priority (e) did
  nothing: the consumer was never the bottleneck.
- **Six other sessions have Kernel-Process enabled on this PC** (`scripts\etw-sessions-with-provider.ps1`,
  16:07 UTC): Diagtrack-Listener (64 KiB, keywords 0x800), Windows-Compat-Inventory-InstallMon
  (128 KiB, 0x10), Admin_PS_Provider (64 KiB, 0x70), Terminal-Services-LSM-ApplicationLag-15048
  (64 KiB, 0x8000000000000010), Steam Event Tracing (64 KiB, 0x10), WinDiag-Realtime-Session
  (16 KiB, 0x10); `logman` showed 0 buffers lost for each. Which of them refused the events is not
  known: `logman` does not show a session's events lost. It no longer matters for ours.
- **Cost at the real rate:** 111 events a second delivered, the consumer thread 7.3 ms in 120 s:
  **0.0061 % of one core** in total (0.0046 % without the first-event layout capture), 0.41 us per
  event. The higher per-event figures of the lossy runs (2.6-5.2 us) were per-wakeup costs spread
  over the few events delivered. The design's gate (at most 9 us per event, 2.6) passes.
- Delivery delay with the flag: p50 1 586, p95 2 451, p99 2 787, max 3 017 ms.
- Buffers with the flag: 48-49 of 8 KiB, never fewer than 25 free: the 8 KiB setting has room.
- To confirm over a full load: one 10-minute run with the flag (and TDH on, for the parsing
  ceiling at this rate) under an 11-minute build loop.

**Microsoft's wording** (Learn, *Logging Mode Constants*, `EVENT_TRACE_INDEPENDENT_SESSION_MODE`,
0x08000000, read 2026-11-30): a session with this flag is not affected by `EventWrite` failures in
other sessions. Without it, when an event cannot be published to one of the sessions the provider is
enabled to, "the event will not get published to any of the sessions". Supported from Windows 8.1
and Server 2012 R2; not for private logger sessions.

**The six other sessions with Kernel-Process enabled** on the owner's PC (2026-11-30 16:07 UTC,
`scripts\etw-sessions-with-provider.ps1`; buffer size, `logman`'s buffers lost, keywords):

| session | buffer | buffers lost | keywords (any) |
|---|---|---|---|
| Diagtrack-Listener | 64 KiB | 0 | 0x800 |
| Windows-Compat-Inventory-InstallMon | 128 KiB | 0 | 0x10 |
| Admin_PS_Provider | 64 KiB | 0 | 0x70 |
| Terminal-Services-LSM-ApplicationLag-15048 | 64 KiB | 0 | 0x8000000000000010 |
| Steam Event Tracing | 64 KiB | 0 | 0x10 |
| WinDiag-Realtime-Session | 16 KiB | 0 | 0x10 |

**Confirmation run, full length** (2026-12-01 15:42-15:52 UTC, `independent=1`, TDH on; the build
loop 10:41:59-about 10:53:05 local, 89 builds, covering the whole run;
`build\p7-procevents-busy-indep.json`):
- **88 045 events delivered, 0 lost**, no `RTLostEvent`: **146.7 events a second**, between 124 and
  158 in every 10 s reading. 44 020 starts, 44 025 stops.
- **Delivery delay** (event time to the dump's callback, ETW's own delay): p50 1 546, p95 2 201, p99 2 549, **max 2 997 ms**. With the approved margin
  (`complete_through_utc` = now - 5 s), no event of this run would have been late.
- **Cost:** delivery alone (floor) **0.39 us per event, 0.0057 % of one core**; with TDH parsing of
  every property 12.97 us per event, **0.19 %** of one core: TDH alone would break the budget, so
  the service parses at fixed offsets (design 2.2) and never calls TDH per event.
- Buffers: 48-49 of 8 KiB, never fewer than 24 free. `CloseTrace` 7007 (success).
- Still to do (owner's condition): the like-for-like check, `independent=0` and `=1` alternated
  twice each under one loop (`scripts\procevents-alternate.ps1`). D20 changes only after it.

**Buffers, approved 2026-12-01:** 8 KiB each, 48 to 64 of them (48 is Windows' floor here: at
least 2 per logical processor without `EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING`, Learn,
EVENT_TRACE_PROPERTIES). **Kernel memory 384 KiB, at most 512 KiB** (measured: 48 buffers idle,
49 under the build). A session orphaned by a crash keeps those buffers until it is stopped
(`logman stop <name> -ets`, or the service's restart, which stops its own name) or until reboot.

**The like-for-like check** (owner's condition; 2026-12-01 16:04-16:12 UTC,
`scripts\procevents-alternate.ps1`; the same setting each run: 8 KiB, 48-64, per processor, TDH off,
readings every 2 s; one build loop, 11:03:26-11:13:29 local, 82 builds, all exit 0;
`build\p7-alt-*.json`):

| run | independent | delivered | lost | total | events/s | lost % | loop covered |
|---|---|---|---|---|---|---|---|
| 1 | 0 | 1 505 | 16 216 | 17 721 | 147.7 | 91.5 | yes |
| 2 | 1 | 17 681 | 0 | 17 681 | 147.3 | **0.0** | yes |
| 3 | 0 | 913 | 16 916 | 17 829 | 148.6 | 94.9 | yes |
| 4 | 1 | 17 862 | 0 | 17 862 | 148.9 | **0.0** | yes (see below) |

- The total load was the same in all four runs (147.3-148.9 events a second), and the result splits
  exactly by the flag: 91.5 and 94.9 % lost without it, 0 with it.
- **Run 4 was first printed "NO", wrongly.** The script read the loop's log the moment the run
  ended, and the loop writes a build's line only when the build finishes, so the build running at
  the end was missing. In the complete log, the same rule finds builds 57-73 back to back from
  11:10:11 to 11:12:23, no gap, around the run's 11:10:14-11:12:15; and the run's own delivery
  never dropped (114-226 events a second in its last 40 s). The script now waits for that line
  (up to 60 s) before judging.
- **So D20 takes the flag** (owner's approval of 2026-12-01, conditional on this check).

## 21. Turning process events on and off without a restart (Phase 7, D20, `svc/`)

**Owner's decision (2026-12-01):** `--process-events on|off` changes the switch and then sends the
running service a user-defined control code meaning only **"reload the ProcessEvents parameter"**.
The registry value (`HKLM\SYSTEM\CurrentControlSet\Services\winperf-mcp\Parameters`,
`ProcessEvents`) is the single source of truth; the code never carries on or off. The history in
memory survives (a restart would empty it).

**Who may send it** (Microsoft Learn, *Service Security and Access Rights*, read 2026-12-01):
`SERVICE_USER_DEFINED_CONTROL` (0x0100) is "required to call the ControlService function to
specify a user-defined control code". In the default security of a service, **local authenticated
users** (LocalService and NetworkService included) and LocalSystem hold it; Administrators hold it
through `SERVICE_ALL_ACCESS`; remote authenticated users do not. `--install-service` does not
change the service's security descriptor, so **any signed-in user, not only an administrator, can
send our code.** Hence it may cause nothing but a re-read: an unelevated sender can change the
state only if the registry value changed, and only administrators can write that value (the
Parameters key keeps the Services key's access list).

**Measured on the owner's PC** (2026-12-01, `sc.exe sdshow winperf-mcp`, after `--install-service`):
`D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)`.
`CR` (SERVICE_USER_DEFINED_CONTROL) is held by SYSTEM, Administrators, **IU** (interactive users:
anyone signed in at the PC) and **SU** (service logon users: any service). Not by remote users.
IU and SU have no `RP` or `WP` (start, stop): sending control codes and reading the status and
configuration is all they can do. So the conclusion stands, with the holders named exactly:
anyone signed in, and any service, can send code 200, and it must cause nothing but a re-read.
Tested 2026-12-01 from an unelevated PowerShell: one `sc.exe control winperf-mcp 200`, then 20 in
a row, with the registry value unchanged: each accepted, and no state line in the log.

**The handler** (Learn, *LPHANDLER_FUNCTION_EX*): user-defined codes are "Range 128 to 255", defined
by the service; return NO_ERROR for a handled code; the handler "is intended to receive
notification and return immediately" and must not block. Ours sets one bit in the existing
`pending` LONG and the existing auto-reset `wake` event (D18 unchanged); the service thread does
the reload. **Code 200** is ours.

**Reloads that arrive during a reload** set the same bit again, so they are merged into **one**
further re-read once the current one ends, never a queue of them. (Dropping such a reload outright
could miss a registry change made just before it, and the state would stay wrong until the next
reload; merging costs at most one extra registry read.) Each change of state is logged once.

## 22. What the service's memory holds after tool calls (Phase 7, `scripts/memory-per-tool.mjs`)

**Why measured:** the service's log showed private bytes rising from about 9 MiB to about 35 MiB
at the first calls and staying there, above the 24 MiB alarm (FINDINGS 2f). The owner asked for
each tool's cost, a second identical call to tell one-time state from growth, and a 60-minute
rotation for the per-call slope (2026-12-01).

**Method.** Private bytes read from outside (`Get-Process`'s `PrivateMemorySize64`, the figure the
log line reads with `GetProcessMemoryInfo`), each "before" and "after" the median of five reads
one second apart, because the history sampler moves the figure by a few hundred KiB between
reads. Every call checked to come back with `via_service: true` from a service of the same
build. Claude desktop and Antigravity were quit (Claude desktop was open but idle during the two
per-tool runs). `server_info` and `startup_items` are left out: the front-end answers them.

**Per tool, service just restarted** (KiB; the first call's delta, then the second's):

| Order | First-use state | Second identical calls |
|---|---|---|
| forward (`system_snapshot` first) | `system_snapshot` 26 924; every other tool -256 to +652 | -624 to +156; summed -1 996 |
| reverse (`history` first) | `gpu_activity` **22 848**; `disk_net_activity` **3 720**; `system_snapshot` 1 228; every other tool -712 to +484 | -336 to +624; summed +936 |

Totals over all calls: +27 768 KiB (forward), +27 488 KiB (reverse). A snapshot includes the GPU
and disk summaries, so in the forward order it opens everything at once.

**The GPU part split** (`local` mode: fresh front-ends with `--no-service`, the same tool code in
the user's process; `cpu_core_activity` first, then `gpu_activity` twice):

| Front-end | `cpu_core_activity` (pdh.dll and a small set) | `gpu_activity` 1st | 2nd |
|---|---|---|---|
| as is | 3 044 | 22 536 | 28 |
| `--gpu-vendor off` | 3 188 | 1 404 | 0 |

So the **GPU vendor library (nvml.dll and what it loads) keeps 21 132 KiB**, and the GPU counter
set with the DXGI adapter list 1 404 KiB (this cannot separate those two).

**What the step is** (reverse order, KiB): vendor library about 21 100; pdh.dll and the first
counter set 3 000-3 700; the GPU counter set and adapter list 1 400; `system_snapshot`'s own set
1 228; the rest within noise. **All of it is state D9 keeps on purpose** (the four PDH slots, the
vendor slot, the adapter list). Without the vendor library the service after every tool would be
about 9.4 + 6.2 = 15.6 MiB; with it, 37-38 MiB.

**The 60-minute rotation** (2026-12-01 20:42-21:42 UTC, service pid 38568, 14 calls a round, 259
rounds, 3 626 calls, no tool errors, one reading after each round):

| Readings | Slope per call | Slope per hour |
|---|---|---|
| from round 2 (258) | 0.36 ± 0.03 KiB | 1 308 ± 126 KiB |
| first half | 0.88 ± 0.08 KiB | 3 177 ± 287 KiB |
| second half | 0.27 ± 0.10 KiB | 983 ± 375 KiB |
| from 10 minutes on | 0.23 ± 0.05 KiB | 834 ± 162 KiB |

Medians of the 10-minute blocks: 37.36, 37.55, 37.86, 37.80, 37.83, 37.96 MiB. Single readings
jump by up to 3 MiB while a round's memory is still held (36.02 at the start, 40.66 the last).
Most of the rise is in the first 20 minutes, but the second half's slope is still about 2.6
standard errors above zero.

**Our own allocations, 3-hour rotation** (2026-12-01 22:10-01:11 UTC, a fresh service, pid 42460,
779 rounds, 10 906 calls, no tool errors; the log line's new figure, `core/mem.h`):

| | Bytes our code holds, lowest in each 10-minute window |
|---|---|
| 16 windows with calls (604-609 calls each, the script alone) | 7 149 704 - 7 165 608 |
| 4 windows after the calls stopped | 7 149 240 - 7 155 304 |

A spread of about 16 KB with no upward trend (about 10 KB lower at the end). During calls the
count read 8.75-8.86 MB: a call in flight holds about 1.6 MB and gives it back. **Our allocations
do not grow with calls.**

Private bytes in the same run: 0.08 ± 0.01 KiB a call from round 2 (297 ± 40 KiB an hour at that
rate; the per-call rule passes); halves 0.06 ± 0.04 and 0.21 ± 0.03. The rise came in steps, not
as a slope: about 39.6 MiB after 10 minutes, about 38.8 MiB from 60 to 150 minutes, then **one
step of about +1.4 MiB near round 660 (152 minutes, about 00:42 UTC)**, flat at 40.2 MiB to the
end. After the calls stopped: 39.1-40.9 MB over four quiet windows. The screen saver (TMOG.scr)
ran from 00:26:52 to about 01:51:31 UTC (history, `metric=processes`, owner's reading), so the
step came about 15 minutes after it started: near, not simultaneous.

**Overnight run with every heap measured** (2026-12-02 02:15-06:15 UTC, a fresh service, pid
32104, 1 034 rounds, 14 476 calls, no tool errors; then 5 h 20 min without calls; the screen
saver started by hand at 03:17:28 and stopped at 04:47:28 UTC). From the 10-minute lines (6 heaps,
all read every time; the default heap holds all but about 55 KB of the allocated bytes):

| Figure | While calls ran (02:30-06:11, 23 lines) | After the calls (06:31-11:41, 32 lines) |
|---|---|---|
| ours, lowest in the window | 7 161 064 - 7 252 152 | 7 177 352 - 7 188 712 |
| default heap allocated | 14 290 565 - 14 475 625 (with a call's blocks) | 12 805 149 - 12 825 085 |
| default heap committed | **17 149 952 -> 20 058 112, in steps** | 19 005 440, flat |
| outside heaps | 21 032 960 - 24 309 760, no trend | 19 947 520 - 22 151 168, no trend |
| private bytes | 40 013 824 - 44 429 312 | 39 022 592 - 41 226 240 |

A reading lands either while a call's blocks are held (default heap allocated 14.29-14.49 MB) or
between calls (12.82-12.87 MB), so committed is compared within each kind:
- readings during a call: committed 17 149 952 (02:30) -> 17 555 456 (03:00) -> 17 698 816
  (03:10) -> 18 665 472 (03:20) -> 18 857 984 (04:00) -> 18 997 248 (04:10) -> 20 058 112
  (04:30), then 20 058 112 on every such reading to 06:11; allocated 14 290 565 - 14 475 625
  throughout;
- readings between calls: committed 16 756 736 (03:40), 19 005 440 (04:50, 05:00), 19 075 072
  (06:21 and all 32 lines after the calls); allocated 12 805 149 - 12 881 981 throughout.
Both kinds: committed up about 2.3-2.9 MB, allocated flat. The steps stopped by 04:30, two hours
into the calls; for the following 5 hours without calls the heap kept 19.1 MB committed for
12.8 MB allocated. Memory outside the heaps (the vendor library's 21 MB is there) moved between two levels
about 3 MB apart and did not grow. The growth check, judged over the 32 quiet readings, read
**-46 KiB an hour**.

**Result (owner's rule, 2026-12-01): heap fragmentation in the default heap.** Committed rose
2.3-2.9 MB over four hours of calls while allocated stayed flat; our own allocations stayed
flat; nothing grew outside the heaps; without calls nothing grew. The steps stopped after about
two hours of calls (none in the last hour and three quarters).

**The screen saver** (a lead from the 3-hour run): it added 14 GPU engine and 2 process-memory
counter instances (749/110 to 763/112) 17 s after it started, and the counts stayed at 763/112
after it stopped. The committed steps came before it started (03:00, 03:10), in the window it
started (03:20) and while it ran (04:00-04:30), none after it stopped. Not a cause the run can
show: the steps began before it, and the instance counts did not move at the other steps.

**The heap figures** (Microsoft Learn, read 2026-12-01; `svc/svc_heaps_win.c`), added to the
10-minute line for that measurement:
- `GetProcessHeaps(n, buffer)` returns the number of heaps in the process and stores up to `n`
  handles: the default heap "plus handles to any additional private heaps created by calling the
  HeapCreate function on any thread in the process". A return value above `n` means the buffer
  was too small; 0 is a failure. Learn calls it "primarily useful for debugging", because a heap
  another part of the process created "may be destroyed after GetProcessHeaps returns" and a
  stale handle is undefined behaviour. We read once per 10 minutes, and a failing heap is
  counted as not read (MSVC `__try`), never trusted.
- `HeapSummary(heap, 0, &summary)` fills `HEAP_SUMMARY`: `cbAllocated` "the size of the
  allocated memory", `cbCommitted` "the size of the committed memory", `cbReserved` "the size of
  the reserved memory", `cbMaxReserve` "the size of the maximum reserved memory". It needs
  Windows 10 build 20348 or later; we look it up at run time and say so when it is missing.
  Learn gives no more detail than that. We read allocated as blocks handed out and not freed
  (ours, the C runtime's and every library's that uses the heap), and committed as memory the
  heap holds from the system, used or not.
- The line shows the heaps read of those listed; allocated and committed summed over them; the
  default heap's pair (the C runtime's `malloc`, so our arenas are inside it: its allocated
  should be at least "ours"); the other heap with the most committed, by handle value (stable
  for the life of the heap, so two lines can be compared); and **outside heaps** = private bytes
  minus the heaps' committed: memory not in any heap (a library's own `VirtualAlloc`, private
  pages of loaded modules, thread stacks).
- How the result will be read (owner, 2026-12-01): committed rising while allocated is flat is
  fragmentation; allocated rising is a library holding more (in which heap, if the default
  heap's or the largest other's pair moves); neither, while private bytes rise, is growth
  outside the heaps.

**Decisions (owner, 2026-12-01):** the alarm is 24 MiB without a vendor library and 48 MiB with
one; the growth limit of 256 KiB an hour applies to windows without calls only, plus under 1 KiB a
call in the rotation (DESIGN.md section 4). Unloading the vendor library when idle is an Issue,
with these numbers; its reload time is to be measured there.

## 23. How far back the process events reach (Phase 7, D20, the history ring)

**Why measured:** decision C3 kept the ring at 16 384 event rows, one per process, on an estimate
that this holds "about 23 minutes of a build" (23.4 events a second, from the Step 0 gate). The
first busy run of the service with process events in the ring showed the estimate was far off.

**Run:** 2026-12-02, service pid 11948 (started 12:20:23 UTC), `scripts\build-loop.ps1 -Minutes
11` from 12:37 UTC: 98 clean rebuilds of the debug preset, 6-8 s each. The 10-minute line for
12:30-12:40 UTC, which holds about 3.4 minutes of the loop: **17 686 starts and 17 666 stops**,
and **2 826 ring rows overwritten** (the ring had already wrapped). Nothing lost, dropped,
unsupported or malformed; no LOSS period opened during the whole loop.

**Reach:** about 85 starts a second during that build, so 16 384 rows hold about **3.2 minutes**.
At idle, 2.3 starts a second (FINDINGS 2c), about **2 hours**. `history` covers at most 60
minutes, so the reach matters only under heavy process churn, where the events may reach back
only minutes.

**Cost in the same window:** the ETW thread 0.0043 % and the service thread's draining into the
ring 0.0018 % of one core, together about 1.0 us per event (36.6 ms of CPU for about 35 350
events), against the design's gate of 9 us.

**Decision (owner, 2026-12-02):** keep 16 384 rows in Phase 7, and have `history` always state
the events' reach (`oldest_utc`, schema 4). Ways to extend it (more rows, smaller rows, or
coalescing bursts of short-lived processes) are an open Issue, to be decided with real use.

## 24. Process-event delays: ETW's and ours (Phase 7, D18 / D20, `core/procev_delay.c`)

**Why measured:** the first service runs timed each event's delay when the service thread drained
it, and saw up to 4.62 s at idle and 4.55 s during a build (122 and 562 events over 4 s, none over
5 s). That figure adds two delays: ETW's own delivery, and the time the event then waited in our
queue for the next drain. Decision C (owner, 2026-12-02) separates them: the ETW thread stamps each
event with the QPC time it reached our queue, late is judged on ETW's delay alone, and each
`history` call drains the queue first, so the queue wait never makes an answer miss an event.

**Run:** 2026-12-02, service pid 38972, installed about 13:34:35 UTC. Two consecutive 10-minute
lines: the first covers the service start, idle, and the first 88 s of
`scripts\build-loop.ps1 -Minutes 11` (from 08:43:07 local); the second covers 9.5 minutes of the
same loop (97 clean rebuilds of the debug preset in all, 6-8 s each, until 08:54:07 local).
Figures in 10 ms bins; max exact.

| window (UTC) | starts / stops | ETW delay p50 / p99 / max | over 4 s / over 5 s | queue wait p50 / p99 / max |
|---|---|---|---|---|
| 13:34:35-13:44:35, start + idle + 88 s of build | 8 744 / 8 713 | 1.54 / 2.55 / **3.04 s** | 0 / 0 | 0.84 / 1.97 / 2.00 s |
| 13:44:35-13:54:35, build | 47 643 / 47 673 | 1.49 / 2.33 / **2.90 s** | 0 / 0 | 0.80 / 1.99 / 2.00 s |

Nothing lost, dropped, unsupported or malformed in either window; 40 023 ring rows overwritten in
the second (79 starts a second over the window, which held 9.5 minutes of build; section 23). ETW thread 0.0034 % and 0.0088 % of one core,
into the ring 0.0011 % and 0.0044 %.

**Headroom:** ETW's delay stayed at or under 3.04 s, agreeing with the Step 0 dump's 2.997 s
(section 20). Against the 5 s margin that leaves 1.96 s; against the 4 s warning, 0.96 s.
**Decision (owner, 2026-12-02):** the rule was "at or under 4 s confirms 5 s"; it held, so the
margin stays 5 s.

**Queue wait reaches 2.00 s, not 1 s:** the drain is meant to run at 1 Hz, but
`svc_procev_tick` scheduled its next tick from the time it ran (`now + 1 s`), and the loop's wait
did not stop at that due time; a wake landing just before it skipped the tick, so the drain
sometimes ran 2 s apart. This changed no `history` answer (calls drain first; late is judged on
ETW's delay). Fixed with every other periodic schedule (owner, 2026-12-02): section 25.

## 25. Periodic schedules in the service (Phase 7, `core/sched.c`)

**Why:** two schedules counted their next due time from the moment they ran, not from the time
they were due: the process snapshot in Phase 6 (56-58 snapshots in 600 s, not 60) and the
process-event drain in Phase 7 (section 24: 2 s apart at times). The owner asked for an audit of
every periodic schedule and one rule for all of them (2026-12-02).

**The rule** (`core/sched.h`, one function used everywhere): the next due time is the previous
due time plus the period. After a stall (a long call, a debugger, a sleep the clock counts) the job
runs once and its next due time is the first point of its grid after now: no burst of catch-up
runs. Tested in `tests/test_sched.c`: 600 runs in 600 s with every wake 3 ms late and the grid
unmoved; one run and then exactly one per period after an hour's stall; one run and the next
within a period after a 9-hour sleep gap at a large uptime; and the service loop simulated with
the 1 s sample and the 1 s drain sharing it (wakes 2 ms early to 16 ms late): 599-600 drains in
600 s, none more than 20 ms after its due time. The code as it was, run through the same
simulation (negative control), gives 384 drains with 2 s gaps.

**The loop's wait:** it already stopped at the system sample's due time; it now also stops at the
drain's (`svc_procev_wait_ms`). The other schedules are checked on every wake, at least once a
second, so they run up to about 1 s after their due time but stay on their grid.

**Audit** (every periodic schedule; "before" is the code at c98444e):

| schedule | where | period | before | now |
|---|---|---|---|---|
| system sample | `svc/svc_history_win.c` | 1 s | from the due time; from now when 1 s or more late | `sched_take` |
| process snapshot | `svc/svc_history_win.c` | 10 s or the budget's longer interval | from the due time; from now when a whole interval late | `sched_take` (the interval in force at that tick) |
| 10-minute log line | `svc/svc_history_win.c` | 600 s | **from now** (13:44:35.577, 13:54:35.582 UTC: +5 ms a window) | `sched_take`; the line's span is still measured from the previous line |
| budget evaluation | `core/hist_budget.c` | 60 s, from 30 min after start | **from now** | `sched_take` |
| process-event tick: drain, ETW cost | `svc/svc_procev_win.c` | 1 s | **from now**, and the wait ignored it: the 2 s gaps | `sched_take`, and the loop's wait stops at it |
| session counters and liveness | `svc/svc_procev_win.c` | 10 s | **from now** | `sched_take` |
| session retry while failed | `core/procev_ctl.c` | 10 min | **from each failure** | from the first failure, on that grid; a failure before the due time moves nothing |
| pipe name retry while taken | `svc/svc_main_win.c` | 60 s | **from each failure** | from the first failure, on that grid |

Not periodic, so unchanged (each a single deadline from a known event): the connection
timeouts (first byte 5 s, frame 5 s, write 10 s), the stop drains (2 s, 5 s), the first budget
evaluation (30 min), the memory growth check's start (90 min), the 5 s age at which a snapshot
start must have an ETW row, and a tool's `window_seconds`.

**Measured after the fix** (2026-12-02, service pid 41432, installed about 14:11:40 UTC; the
first line covers the start and idle, the second 9.8 minutes of `scripts\build-loop.ps1
-Minutes 11` from 09:21:50 local, 96 clean rebuilds of the debug preset):

| window (UTC) | system readings | snapshots | starts | queue wait p50 / p99 / max | ETW delay max |
|---|---|---|---|---|---|
| 14:11:40-14:21:40, start + idle | 601 (the first at start) | 61 | 1 546 | 0.53 / 0.99 / **1.00 s** | 3.03 s |
| 14:21:40-14:31:40, build | **600** | **60** | 48 807 | 0.55 / 1.00 / **1.00 s** | 3.03 s |

Before the fix (section 24, same loop): queue wait p50 0.80-0.84 s and max 2.00 s in both
windows. The p50 near 0.5 s is what a drain every second gives for events arriving at random.
Nothing lost, dropped, unsupported or malformed; 0 events over 4 s.

The two log lines are 600.016 s apart (14:21:40.359, 14:31:40.375). On the grid, each line is late
by at most one wake of the 1 s sample (Windows' timer tick, 15.6 ms), and that lateness no longer
adds up from line to line; more lines will show it stays within that bound.

## 26. When `complete_through_utc` may be given: liveness measured (Phase 7, D20, `core/procev_live.c`)

**Rule** (owner, 2026-12-02, P1-1 and P1-1a; DESIGN D20): live = the session is running and no
loss period is open; the session query succeeded within 15 s; the consumer thread was seen inside
`ProcessTrace` within 15 s; the last passing snapshot cross-check is no older than one process
interval plus 5 s. The 10-minute line counts each second by the first condition that fails.

**Run:** 2026-12-02, service pid 27328, installed about 15:31:59 UTC; the first line covers the
start and idle, the second 9.8 minutes of `scripts\build-loop.ps1 -Minutes 11` from 10:41:00
local (93 clean rebuilds of the debug preset).

| window (UTC) | starts | live | not live |
|---|---|---|---|
| 15:31:59-15:41:59, start + idle | 6 323 | 590 s of 601 | 1 s consumer thread not yet seen inside `ProcessTrace`; 10 s no cross-check yet |
| 15:41:59-15:51:59, build | 48 515 | **600 s of 600** | none |

Both not-live stretches are at the start, as expected: the thread had not yet entered
`ProcessTrace` at the first tick after the session started, and the first cross-check runs at the
second snapshot after the session becomes the source. Nothing was lost, dropped, unsupported or
malformed; ETW delay max 3.02 and 3.01 s; queue wait max 1.01 and 1.00 s.

## 27. Process events on the PC: the Phase 7 tests, sleep and Fast Startup (Phase 7, D20)

**The clocks, from Microsoft Learn** (this corrects a cause I first gave on 2026-12-03, "QPC
did not advance during the sleep", which was wrong):
- QueryPerformanceCounter counts every tick since Windows started, including time spent in
  standby, hibernate and connected standby (*Acquiring high-resolution time stamps*). Every history row and every event delay is on this clock, so a delay that spans a
  sleep includes the sleep.
- QueryUnbiasedInterruptTime does not include time spent in sleep or hibernation (its own page).
  QPC time minus unbiased time is therefore the time spent asleep since boot: it jumps by the
  length of each sleep and is flat otherwise. `core/procev_sleep.c` uses that (below).

**PC tests** (owner's PC, Windows 11, release build, 2026-12-02 and 2026-12-03):

| test | result |
|---|---|
| A: 200-process burst (`Invoke-Burst 200`, `Compare-Burst`) | all 200 listed with `start_source`/`exit_source` `etw`; exit codes match `GetExitCodeProcess`; start and exit times within 1 ms of `GetProcessTimes` (the output is to the ms); the burst took 2.2 s |
| B: session stopped by hand in the middle of a burst | state `failed` at "ProcessTrace (ended while running)", win_error 0; `--process-events on` retried and the session ran again; the `failed` period closed |
| C1: `taskkill /f` of the service with recovery on | log: "a session of the same name was left running (a crash?): stopped (0)"; one session afterwards |
| C2: the same with recovery off, then uninstall | uninstall stopped the leftover session by name; `logman query -ets` showed none |
| D: a second, unrelated ETW session running beside ours | 0 buffers lost; our session 327 680 bytes |
| CI dump on the PC (`--dump procevents`, elevated) | start id 1 v4 (49 events), stop id 2 v2 (51), both read |
| reach at idle overnight | about 1 h 54 min (section 23's estimate for idle: about 2 h) |
| CI runner (PR #28, run 47126135898, `service` job) | the version step raised none of its warnings ("not read", "not recorded", "no process events seen"): the runner's start and stop versions are ones this build reads |

**Sleep blocked:** the first sleep attempts did not sleep; `powercfg /requests` showed Logitech
G HUB's `lghub_agent` asking for away mode. Sleep worked once it was ended. winperf-mcp never
appeared in `powercfg /requests`.

**Sleep, 2026-12-03** (service log and System log; UTC):

| time | event | history |
|---|---|---|
| 11:57:36 | Sleep chosen (Kernel-Power 187) | |
| 11:57:40.275 | service: "power: suspend" | marks a sleep as coming |
| 11:57:40.279 | service: "the system time was changed": a time-zone refresh (Kernel-General 24) moved the clock by 0.3 ms (Kernel-General 1) | this notice opened a gap and, a sleep being marked, labelled it `sleep` and used the mark: a **1.1 s `sleep` gap** |
| to about 11:57:43.2 | readings continue; entering sleep (Kernel-Power 42) | |
| 11:57:43 to 11:59:52 | asleep (S3); the wall clock corrected at the wake | the wake's time-change notice opened a gap at the last reading; the mark was used, so: a **2 min 9 s `clock_changed` gap** |
| 11:59:54.135 | service: "power: resumed" | nothing left to mark |

The gap code is the same as v0.6.0. On 2026-11-30 (Phase 6's test, 12:28:19 to 12:32:13 UTC,
and a second sleep at 12:36:48 to 12:39:32) the System log shows one time change per sleep, at
the wake, and no time-zone refresh before it, so the one notice took the `sleep` label. **Not a
regression: the same logic met a different order of events.** Accepted as a known limitation for
v0.7.0 (owner, 2026-12-03; TOOLS.md section 12): rates and counts are unaffected. Fix, step 0 of
Phase 8 (Issue #29): the "sleep coming" mark may be used only by the resume notice or by a gap
longer than 2 s, so a clock change just before the sleep opens its own short `clock_changed` gap.

**Fast Startup, 2026-12-03** (shutdown with Fast Startup on, power on; UTC):
- Survived: the same service pid (32192), the ring, the session `running`, one session in
  `logman`. History: a `sleep` gap 12:12:00.670 to 12:12:49.549, then a 0.13 s
  `clock_changed` gap at the wake's clock correction.
- Service log: suspend 12:12:04.256; **12:12:49.552** "events lost (snapshot saw a start, at
  least 6)"; 12:12:49.637 time changed; **12:12:49.675** "ETW delivered an event 49.98 s after it
  happened"; 12:12:53.137 resumed; 12:13:13.684 "complete again after 75 s of loss".
- The 10-minute line at 12:15:48: session lost 0 events, 0 lost notices, 0 dropped; ETW delivery
  max 50.31 s, 16 late over 5 s (16 since start); queue wait max 48.78 s; live 512 s of 553
  (25 s events lost, 15 s no cross-check yet, 1 s cross-check too old).
- **Reading:** nothing was lost. ETW held the events from just before the shutdown through the
  hibernate and delivered them 0.12 s after the first snapshot after the wake had looked for
  them; that snapshot marked a loss period, back-dated to the last passing cross-check
  (12:11:58.675 to 12:13:13.682, `cross_check`, 6 at least). Conservative, as designed: the
  buckets there have `counts_exact` false. Both maximum delays are the hibernate itself.
- **Decisions (owner, 2026-12-03):** the 5 s margin stays. TOOLS.md says a loss period of about
  a minute after a Fast Startup wake is expected. In the Phase 8 Issue (#29): after a resume, wait for
  the session's first delivery before the lost-event check. In this PR: **an event whose delay
  spans a sleep or hibernate is counted apart** (`core/procev_sleep.c`): before every drain, and
  every tick, the service compares QPC with the unbiased interrupt time; a jump of more than 1 s
  marks a sleep between two checks, and an event whose ETW delay or queue wait overlaps it goes
  to "delivered across a sleep" (count and max, in the 10-minute line) instead of the delay
  figures, `late_events_since_start` and the over-4 s warning. Measured on the PC (pid 48940,
  a sleep of about 3 minutes): "a sleep or hibernate of 182.9 s seen" at 14:15:30.616, and one
  event delivered 185.46 s after it happened was counted apart (14:15:31.229); late stayed 0.
  The same wake showed the cross-check race again: the first snapshot, 10 ms after the sleep was
  seen, marked 1 start missing (loss back-dated over the sleep, 210 s); ETW delivered it 0.6 s
  later.

**`since_utc` moved between greetings** (`server_info`): …53.234 before the Fast Startup,
…53.228 after; earlier 0.7 s across a clock correction. It was worked out at each greeting as
the wall clock minus the state's age (GetTickCount64, 15.6 ms steps). Now recorded once per
state (`procev_since_utc`; owner, 2026-12-03, P4-2). Measured on the PC: 2026-12-03T14:09:00.260Z
at two greetings 10 s apart, after that 183 s sleep and its clock correction; the service log
has the start at 14:09:00.259.

**UTC of older rows after a clock correction:** the morning's sleep gap, queried again after the
Fast Startup, ended at 11:59:48.1 instead of 11:59:52.6: older rows are mapped to UTC as "query
time minus age", so the 12:12:49 correction moved them by 4.5 s (TOOLS.md section 12, Times).
Order, rates and gaps are on QPC and did not move. Goes in the sleep-labelling Issue.

**Unexplained: one missing start while awake.** 2026-12-03 13:56:36 UTC (pid 11716, during
`build-all`): "events lost (snapshot saw a start, at least 1)", complete again after 45 s. The
same 10-minute window: session lost 0 events, 0 lost notices, 0 dropped, ETW delay max 3.02 s
(a start is checked only once it is 5 s old). Which process it was is not known: that service's
ring ended with the reinstall at 14:09. Since commit 0b76c0e the log names the first missing start
of a failed check (pid, name, start, age at the check) and says so if its start then arrives
("late, not lost"). Rerun, 2026-12-03 15:00:56-15:11:56 UTC, 91 clean debug builds, service pid
45020: the window to 15:09:43 had 43 364 starts, 0 lost, 0 dropped, ETW delay max 3.03 s, live
590 s of 601 (the 11 s at the start), and **no miss**. Not reproduced; open in the Phase 8 Issue (#29, item 4).

**Delays across the sleep, counted apart** (pid 48940, the 3-minute sleep above): the 10-minute
line at 14:19:00 has "10 delivered across a sleep (max 186.12 s)" and 0 late over 5 s. Before
this change those 10 would have been counted late and raised the warning.

## 28. `spinner_e2e`'s window: the upper limit from measurements (C6, Phase 7)

**Why:** the test asks `--dump processes` for a 3 000 ms window and checks `window_ms_actual`.
The limit was [2990, 3250]. CI failed it twice: 3267 ms earlier, and 4510 ms on 2026-12-03 in
the debug job (2 cores; Windows Update's `TiWorker.exe` at 43.65 % of a core beside the
spinner). In both, the CPU figures were right (spinner 99.42 % of one core): they are computed
over the window that actually happened.

**Measured:**

| where | readings | min / median / max (ms) |
|---|---|---|
| owner's PC, during 64 clean debug builds (2026-12-03 09:37-09:45 local), release build under test | 20 | 3007 / 3016 / **3031** |
| CI debug job (2 cores), last 25 runs | 19 | 3003 / 3005 / 3018 |
| CI release job | 20 | 3002 / 3004 / 3018 |
| CI asan job | 19 | 3003 / 3006 / 3018 |
| CI failures | 2 | 3267, 4510 |

The CI readings are the "Spinner reading" step of each run's latest attempt.

**Reading:** all 78 normal readings are within 31 ms of the window. The 2-core job is not
slower, so it gets no limit of its own. The two failures are rare overloads of the runner,
about 2 jobs in 80.

**Decision C6 (owner, 2026-12-03), option (b):**
- The upper limit is **3100 ms**: 3031 measured, plus 69 ms (about twice the largest overrun).
- Over it, the test measures once more, and the second window must be within. This applies
  to the upper limit only: a window under 2990 ms fails at once.
- A retry prints both windows and the three busiest other processes in the test output. It
  also appends that line to `build\<preset>\spinner_retries.txt`. CI's "Spinner retries" step
  turns each line into a warning on the run.
- **Expected rate: about 2 jobs in 80.** A clearly higher rate is a reason to investigate, not
  to widen the limit.

## 29. Phase 8: Issue #29's fixes under a build loop, and the ETW sessions on the PC (2026-12-03)

**Build loop** (`scripts\build-loop.ps1 -Minutes 11 -Preset debug`, 12:24:26-12:35:33 local, 88
builds; the service of commit e7865d0, build `99a5b1569cd59c71`, pid 10840, installed 17:23:36
UTC; its log copied at 17:33 UTC, `build\p8-service-loop.log`, so the window below covers about
9 of the loop's 11 minutes):

| figure (10-minute line, 17:33:36 UTC) | v0.7.1 work (pid 10840) | v0.7.0, same loop (pid 45020, 15:09:43 UTC) |
|---|---|---|
| process starts / stops | 44 739 / 44 692 | 43 364 starts |
| lost notices, queue drops, unsupported, malformed, session lost | 0, 0, 0, 0, 0 | 0, 0, 0, 0, 0 |
| ETW delivery p50 / p99 / max | 1.49 / 2.43 / 3.00 s | max 3.03 s |
| live | 590 s of 601 (the 11 s at the start) | 590 s of 601 |
| "found no start" (a failed cross-check) | **none** | none |
| "a stop arrived before its start" | **none** | (not counted in v0.7.0) |
| sampler, by cycles | 0.1283 % of one core | 0.1213 % |

- **29.4 is neither confirmed nor ruled out.** The cause found in the code (a stop delivered
  before its start) did not occur in 44 739 starts, and neither did a miss. The one miss on record
  (13:56:36) came in a run of similar size; the v0.7.0 rerun of 43 364 starts had none. So it is
  rare, perhaps one in some 10^5 starts. The service now logs each case with the pid and name, so
  the next one will say whether this is the cause.
- **The sampler over 0.1 % in its first 10 minutes under a build** is the known first-30-minutes
  behaviour (the interval controller is first evaluated 30 minutes after start, B2): v0.7.0 read
  0.1213 % under the same loop and then lengthened its interval. 0.1283 % with 3 % more starts is
  within what two runs can tell apart; not a change from this work.

**ETW sessions** (`logman query -ets`, elevated, 17:23 UTC, `build\p8-logman.txt`): 41 running,
against Windows' usual limit of 64 (StartTraceW). They include the Circular Kernel Context Logger
(one of the two reserved SystemTraceProvider slots), `winperf-mcp-procevents`, Steam, Norton-IDP,
three NVIDIA sessions, Diagtrack, WinDiag and Admin_PS_Provider. `logman query -ets` does not show
which sessions are system loggers, so how many of the 8 system-logger slots are taken is not
known from it. Recorded for the deferred trace tools (ROADMAP).

**Still to run on the PC for #29.1 and #29.2:** sleep and Fast Startup, with the final v0.7.1
build (one run for both, after schema 5).

**Schema 5 on the PC** (commit 0da51a9, service reinstalled 18:54:35 UTC; my calls through Claude's
own connection to the installed copy, 19:00:43 UTC, 6 minutes after the start):
- `history metric=processes name=cuepkg.exe`: one run, `count` 141, `parent_pid` 13084,
  `every_s_median` 2.15 s, lifetimes 218 / 227 / 349 ms, `exit_codes` [0 x 141], no rows. The run
  entry is 354 characters (about 104 tokens) where the 30 rows were 8 791 (about 2 570); the
  whole answer is about 1 100 tokens, most of it the ten buckets.
- Unnamed, 5 minutes: 703 starts in the buckets, **5 runs** (crashpad_handler.exe under
  cuepkg.exe, 141, exit code 9 every time, 140 parents; conhost.exe under cuepkg.exe, 141;
  cuepkg.exe under iCUEUpdateService.exe, 141; conhost.exe under docker.exe, 140, 138 parents;
  docker.exe under Code.exe, 140) and **19 rows**, `truncated` false: every process of the
  5 minutes is in the answer, where schema 4's newest 30 covered 11 seconds.
- B1: the buckets end at `complete_through_utc` (19:00:38.3, 5 s before the call), all ten
  `counts_exact` true; `after_complete_through` 5 starts, 5 exits.
- **Seen in passing (Phase 7 behaviour, not this change):** rows that hold only an exit from the
  session carry the stop event's image name, which is the kernel's short name: `smartscreen.ex`
  for smartscreen.exe (an 8-bit string on stop, section 20). Such a row is a process that started
  before the session or beyond the recent-row index; `name=smartscreen.exe` does not match it.
  Draft Issue: `build\issue-stop-name-cut.md`.

**Sleep and Fast Startup on v0.7.1** (build `753bd1200df7a32b`, service pid 38316 from 19:36:30 UTC;
the owner's times 14:38:40, 14:40:59, 14:43:14 and 14:48:07 local; `build\p8-service-sleep.log`, and
`history` asked at 19:51:44 UTC):

| | service log | `history` gaps | process events |
|---|---|---|---|
| Sleep | suspend 19:38:50.573; "a sleep of 90.2 s seen" 19:40:24.609; **"after a wake, the cross-check waits for the next snapshot (1)"** 19:40:24.614; time changed 19:40:24.617; resumed 19:40:26.142 | **`sleep`** 19:38:53.487-19:40:24.609, then `clock_changed` 19:40:24.609-19:40:25.554 (the wake's correction, its own short gap) | no loss period; one event delivered 93.02 s after it happened, counted apart |
| Fast Startup | suspend 19:43:52.207; time changed and "a hibernate of 187.0 s seen" 19:46:55.638; **"... waits for the next snapshot (2)"** 19:46:55.643; resumed 19:46:59.303 | **`sleep`** 19:43:53.445-19:46:55.638; the same service pid survived | no loss period; one event delivered 189.68 s after, counted apart |

- **#29.2 verified:** `periods` empty, `events_lost_at_least` 0, `late_events_since_start` 0, every
  bucket from 19:36:45 to 19:51:39 `counts_exact` true. v0.7.0 opened a `cross_check` loss period
  after each wake (75 s after a Fast Startup, 210 s after a sleep).
- **#29.1:** this time Windows did not change the clock just after the suspend notice, so the
  order was the usual one, and the labels were right. The 2026-12-03 morning order is covered by
  the unit test only (`test_clock_change_just_before_sleep`).
- **#29.3 (C1):** the 19:40:24 correction did not move the earlier times: the sleep gap starts at
  19:38:53.487, the last reading's own clock.
- `logman query -ets` afterwards (`build\p8-logman-after.txt`): one `winperf-mcp-procevents`
  session.
- The service log was copied about a minute after the power-on, so it ends at 19:46:59; the
  later checks come from `history`, which found no loss period up to 19:51:39.


## 30. Link facts and Wi-Fi without location (Phase 9, item 2, `core/wifi*.c`, 2026-12-04)

**Sources** (Microsoft Learn, read 2026-12-03/04): `WlanOpenHandle`, `WlanEnumInterfaces`,
`WlanQueryInterface`, `WlanFreeMemory`, `WlanCloseHandle`, `WLAN_REALTIME_CONNECTION_QUALITY` and
`_LINK_INFO` (pre-release pages), and "Changes to API behavior for Wi-Fi access and location". The
layouts and opcode values come from the SDK's `wlanapi.h` (10.0.26100.0), copied to `build\` for
reading only and never committed; `core/wifi.h` declares the few types read, with size checks.

**What is called, and what never is** (owner's L1 and R1):
- Allowed: `radio_state` (4), `channel_number` (8), `realtime_connection_quality` (19), `rssi`
  (0x10000102). `wifi_opcode_allowed` refuses every other opcode; the lint keeps
  `WlanQueryInterface` inside `core/wifi_win.c` and fails on any network-name or access-point type.
- **Never** `current_connection` (7): it is the opcode Learn gates behind location consent (since
  Windows 11 24H2 it returns `ERROR_ACCESS_DENIED` without consent and may show a one-time prompt
  for an app in the user's context outside System32), and it carries the network name and the
  access point's address. Neither is ever read, so neither can reach an answer, a log or a dump.
- `wlanapi.dll` is loaded at run time from the system directory only (D19) and unloaded after
  each read. `--dump link` prints `link: calling ...` on stderr before each call, unbuffered.

**PC** (Windows 11 26H2, build 26300.9974; Intel Wi-Fi 6E AX211 160MHz; Realtek 2.5GbE on
Ethernet). The realtime query, documented as pre-release, **was present on build 26300.9974**.
No location prompt appeared in any run.

| Run | Location (system / desktop apps) | Result |
|---|---|---|
| Wi-Fi off | Allow / Allow | state 4 (`disconnected`), software radio off, hardware on, 6 PHYs: row `radio_off`. realtime, rssi, channel: Win32 5023 (`ERROR_INVALID_STATE`) |
| Wi-Fi on, not connected | Allow / Allow | state 4, both radios on: row `disconnected`. The same three 5023s |
| Connected, 6 GHz | Allow / Allow | all four answer; 3 rounds equal to netsh and Get-NetAdapter (below) |
| Connected, 6 GHz | Allow / **Deny** | all four answer, values as with Allow (88-89 %, -48 to -49 dBm, channel 37). **netsh returned none of its fields**: its own Wi-Fi commands are location-gated; ours are not |

- Not connected and radio off are normal states: nulls and a state, no `degraded[]` entry. A
  refused or failed `radio_state` is a `degraded[]` entry ("radio switches not read (Win32 error
  N); the adapter may be off"), owner 2026-12-04.
- Against `netsh wlan show interfaces` (fields filtered by `tests/oracle/compare_link.ps1`, which
  stops rather than print anything shaped like a hardware address): signal % = `ulLinkQuality`;
  RSSI = the link's `lRssi` = the `rssi` opcode; channel = `channel_number`; band from the
  frequency; radio type 802.11ax = PHY type 10 (`dot11_phy_type_he`).
- **Frequency is MHz**, as the member's name says; the pre-release page says kHz. 6135 is the
  centre of 6 GHz channel 37. `wifi_band` still accepts a kHz value.
- **Bandwidth is 0** on the AX211 although the offsets around it read right: reported as null
  (not known), not as 0 MHz.
- **Rates**: `ulRxRate`/`ulTxRate` are kbit/s and equal GetIfTable2's receive and send link
  speeds in every round (576/540, 1201/1201, 576/480 Mbps). They move from second to second, so
  an oracle must be read at the same moment (the script reads before and after each dump).
- **GetIfTable2 keeps the last link speed after Wi-Fi disconnects** (480 Mbps with the radio off,
  `oper_status` 2), while the first reading after a restart was 0. A speed is only meaningful when
  the interface is connected.
- Cost: the whole read took 1-3 ms (2.4 ms for the first realtime query of a process, 0.2-0.4 ms
  for each other query).
- **netsh is gated by the location setting; our four queries are not.** With desktop-app location
  denied, `netsh wlan show interfaces` printed none of its fields while all four of our queries
  answered as with Allow. Under either setting we read no network name and no access point
  address: the queries that carry them are never made.
- **Through the service (LocalSystem, session 0, elevated), 2026-12-04:** `disk_net_activity`
  read the same `wifi` values as the front-end (`--no-service`) a second apart, connected (86 %,
  -54 dBm, 802.11ax, 6 GHz, channel 37, 1081/1081 Mbit/s) and disconnected (both radios on, every
  value null), with no `degraded[]` entry: the WLAN queries work in session 0, so the `wifi`
  object needs no front-end fallback (P4) and `via_service` stays plainly true. Answer size with
  `window_seconds=1 include_endpoints=false top_n=1`: 1 966 characters through the service, 1 931
  in the front-end (connected); about 1 900 disconnected.
- Not yet measured: MLO (Wi-Fi 7) links.

## 31. Unloading the GPU vendor library: measured (Phase 9, item 3, Issue #31, 2026-12-04)

**Question** (Issue #31, D9): the NVIDIA library keeps about 21 MiB of private bytes for the
server's life (section 22). Would unloading it when idle give that back, at what reload cost,
and does loading and unloading repeatedly leak?

**Method:** `--dump gpuunload` (defaults: 50 cycles, 2 s waits, 10 loaded readings) loads,
reads and unloads `nvml.dll` in the dump process through the same `gpu_vendor_ops`
open / match / read / close the server's slot uses (`nvmlInit_v2` ... `nvmlShutdown`, then
`FreeLibrary`, once each per cycle). Our own private bytes, working set, handles, threads and
modules are read before the first load, loaded, right after the unload, after a 2 s wait, after
every cycle and at the end. RTX 4060 Ti, Windows 11 26300.9974; once unelevated, once elevated.

| | unelevated | elevated |
|---|---|---|
| before the first load | 2 488 KiB private, 142 handles, 4 threads, 33 modules | 2 428 KiB, 138, 4, 33 |
| loaded | 23 552 KiB, 162 handles, 43 modules | 23 484 KiB, 158, 43 |
| **unloaded, after 2 s** | **23 508 KiB, 162 handles, 43 modules** | **23 432 KiB, 158, 43** |
| after 50 cycles and 2 s | 23 528 KiB, 162, 4, 43 | 23 480 KiB, 158, 4, 43 |
| first load / later loads (median, max) | 19.0 ms / 17.4, 49.4 ms | 20.8 ms / 12.1, 38.2 ms |
| first reading after a load (median, max) | 0.9, 3.8 ms | 0.8, 20.1 ms |
| reading while loaded (mean) | 0.25 ms | 0.24 ms |
| unload | 1.3 ms | 1.25 ms |

- **The memory does not come back.** After `nvmlShutdown` and `FreeLibrary`, private bytes stay
  21 MiB above the baseline, and **none of the ten modules the load brought in leaves**: both
  `nvml.dll` entries (the System32 one and a second of the same name), PSAPI, SETUPAPI, msasn1,
  cryptnet, cryptbase, wldp, drvstore, devobj. Something keeps `nvml.dll` loaded after our one
  `FreeLibrary` matching our one `LoadLibraryExW`; the 20 handles it opened stay open too.
- **No leak over repeated cycles:** +20 KiB (unelevated) and +48 KiB (elevated) of private bytes
  over 50 cycles, handles, threads and modules unchanged. Every reading succeeded.
- A "reload" is therefore only `nvmlInit_v2` on a library that never left: 12-17 ms (median),
  under 50 ms at worst.
- **Conclusion:** unloading when idle cannot return the 21 MiB in our process. The only way to
  give it back would be to read NVML in a separate, short-lived process, which is a design change
  far larger than the Issue (a new process, its own pipe and failure modes) for 21 MiB.

## 32. The default route, Windows' pick on a tie, and the Speed & Duplex setting (Phase 10, item 1, `core/netroute*.c`, `core/speed_duplex*.c`, 2026-12-04)

**Sources (Microsoft Learn, read 2026-12-04).**
- `MIB_IPFORWARD_ROW2`: a route whose `DestinationPrefix` has prefix and length zero "is
  considered a default route", and there can be several; "the actual route metric used to compute
  the route preference is the summation of interface metric specified in the Metric member of the
  MIB_IPINTERFACE_ROW structure and the route metric offset". Read with `GetIpForwardTable2` and
  `GetIpInterfaceTable` (AF_UNSPEC); the next hop is never copied.
- **Ties.** Learn documents a tie rule only for Windows XP and Server 2003 (the Cable Guy,
  September 2003: the adapter "highest in the binding order"), a setting Windows 10 removed;
  `GetBestRoute2`'s page gives no selection rule. So on a tie the tool asks Windows.
- `GetBestInterfaceEx`: "retrieves the index of the interface that has the best route to the
  specified IPv4 or IPv6 address"; `pDestAddr` is "the destination IPv6 or IPv4 address ... in the
  form of a sockaddr structure". **Learn does not say whether the call sends a packet**; nor does
  `GetBestInterface`'s page, nor the IP Helper start page ("enables the retrieval and modification
  of network configuration settings for the local computer"). No name can be resolved: the input
  is a numeric address and there is no host-name parameter.
- "Enumeration keywords": `*SpeedDuplex`, values 0 (auto negotiation), 1-10 (10 Mbps half to 100
  Gbps full), and other speeds "set as a number that is the value directly in Mbps", at least
  1 000.
- "An explanation of the Automatic Metric feature for IPv4 routes": the Windows 10 and later
  metric tables by link speed (FINDINGS 2l).

**Measured, not documented: the lookup sends no packet** (owner's PC, Windows
10.0.26300.9974, `PktMon.exe` 10.0.26100.3624, elevated, 2026-12-04 14:48 UTC; owner's
conditions: counters only, no packet contents saved, printed or pasted).
- `pktmon filter add` with two filters, 192.0.2.1 and 2001:db8::1 (the probe addresses: RFC 5737
  TEST-NET-1 and RFC 3849), then `pktmon start --capture --counters-only`.
- `--dump route calls=300`: 300 IPv4 lookups (all picked `Ethernet 3`, if_index 17, 4.4 us each)
  and 300 IPv6 lookups (all failed with 1231, ERROR_NETWORK_UNREACHABLE: no IPv6 default route,
  2.2 us each). **`pktmon counters`: "All counters are zero."**
- Positive control, `ping -n 1 -w 1000 192.0.2.1` (output discarded; exit code 1): `pktmon
  counters` then showed **1 packet, 74 bytes, sent** through `Ethernet 3`'s stack (TCPIP, the WFP
  and QoS filters, the NIC). The capture sees a packet to the probe address when one is sent.
- Afterwards: capture stopped, filters removed, no `.etl` file left, `pktmon status` not running,
  no filters.
- So, on this build, the lookup is answered from the local routing table. If a later Windows
  build is in doubt, re-run the same commands (`build\p10-batch1.md`, the owner's list).

**Oracle agreement.** Unelevated, 14:47 UTC: our routes Wi-Fi 2 30, Ethernet 3 35 (no tie), and
the pick `Wi-Fi 2` (10 of 10); `Find-NetRoute -RemoteIPAddress 192.0.2.1`: `Wi-Fi 2`. Elevated,
14:48 UTC: both 35 (a tie), the pick `Ethernet 3`; `Find-NetRoute` (to 1.1.1.1 and 192.0.2.1),
run at 14:38: `Ethernet 3`. The automatic Wi-Fi metric moved between the two runs (FINDINGS 2l).

**When the tool asks.** Only when a family has a tie: a clear winner is decided by the metric, and
no IPv6 default route means no IPv6 lookup and `ipv6: null`, with no `degraded[]` entry. The probe
address is a constant built from bytes in `netroute_win.c`; it is never returned, logged or
printed, and neither is a gateway or a source address. A failed lookup, or a pick outside the
tied set, leaves every tied route `preferred: false, tied: true` with a `degraded[]` reason.

**The Speed & Duplex setting.** The adapter's device node is found in the Net class
(`CM_Get_Device_ID_ListW`, filtered to present devices), its driver key opened with
`CM_Open_DevNode_Key(..., KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, ..., CM_REGISTRY_SOFTWARE)`,
and matched by `NetCfgInstanceId` to the interface GUID. Measured on the owner's PC, unelevated,
nothing refused: `...\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0002`, `NetCfgInstanceId`
equal to `Get-NetAdapter`'s InterfaceGuid, **the chosen value at the top of the key**
(`*SpeedDuplex` = "0"; Learn's page names `Ndi\params\*SpeedDuplex\Value`, which this driver does
not use), the list under `Ndi\Params\*SpeedDuplex\enum` with value names 0, 1, 2, 3, 4, 6, 2500.
Only the value names are read; the display texts beside them are not. No device is opened (D13).

## 33. Watching for the next process by name: cost and catch share measured (Phase 10, item 4, Issue #43, `cli/dump_nextproc.c`, 2026-12-04)

**The dump.** `--dump nextproc name=<file name> [interval_ms=50 (10-1000)] [window_ms=10000
(1000-10000)] [rounds=3 (1-10)]`. Each round takes a baseline snapshot (`NtQuerySystemInformation`,
the same reader as `top_processes`), then polls on a deadline schedule with `Sleep`, a fresh 32 MB
arena per snapshot. Each new process with the name gets one `proc_cmdline_read` through
`PROCESS_QUERY_LIMITED_INFORMATION`, the reader `process_detail` uses; the text is not kept, only
stage, error, length, FNV-1a 32 hash and the read's time. Per round: polls, real interval and
snapshot time (mean and max), the process's CPU time and share of one core, catches (at most 64).

**Measured** (owner's PC, unelevated, `name=cuepkg.exe`, 3 rounds of 10 s each):

| `interval_ms` | Real interval, mean / max | Snapshot, mean / max | CPU, share of one core (3 rounds) | Caught | Latest sighting |
|---|---|---|---|---|---|
| 25 | 25.0 / 38.0 ms | 5.4 / 18.1 ms | 24.1, 23.3, 20.0 % | 14 | 16 ms |
| 50 | 49.8 / 65.4 ms | 6.2 / 14.7 ms | 11.1, 8.3, 13.5 % | 14 | 45 ms |
| 100 | 99.1 / 115.9 ms | 6.5 / 13.6 ms | 6.6, 10.2, 6.1 % | 14 | 78 ms |
| 200 | 196.3 / 210.7 ms | 6.7 / 15.5 ms | 4.9, 4.9, 1.9 % | 14 | 169 ms |

- The cost is the snapshot: about 6 ms of CPU per poll, so it scales with the polling rate.
  `Sleep` kept the schedule even at 25 ms. CPU time is counted in scheduler ticks, so a single
  round's share is noisy (1.9-4.9 % at 200 ms).
- **Catch share:** no gap of about 4.3 s between consecutive caught start times in any round
  (all 2.12-2.18 s), and every round's first catch came under 2.15 s after its start. One start
  may have fallen in the last 20 ms of one round, after its window. A `seen_after_ms` of -1 is a
  1 ms rounding difference between the creation time and the clock read after the snapshot.
- **Every read refused at the open,** error 5, 10-53 microseconds. `cuepkg.exe` is started by
  `iCUEUpdateService.exe` (session 0, a service), so it runs under the service's account; an
  unelevated caller cannot open it with any right. This matches `process_detail`'s documented
  refusal for services. The dump was not run elevated: the rules for #43 exclude it.

**Outcome:** no tool (owner's (a), STATUS decisions log); the dump stays to re-run the
measurement.

## 34. Driver facts and the event log's reach (Phase 10, item 6, `core/devdriver*.c`, `core/eventlog*.c`, 2026-12-04)

**Sources (Microsoft Learn, read 2026-12-04).**
- `CM_Get_DevNode_PropertyW` "retrieves a device instance property" for a device instance "bound
  to the local machine"; `ulFlags` reserved, 0. No elevation is mentioned; none was needed.
- `DEVPKEY_Device_DriverProvider` (string, the INF's Provider directive); `DriverVersion` (string)
  and `DriverDate` (FILETIME), both from the INF's DriverVer directive, whose version is w.x.y.z,
  "Each of w, x, y, and z must be an integer that is greater than or equal to zero and less than
  65535"; `InstallDate` (FILETIME): "when the device instance was last installed", which "changes
  for each successive update of the device driver", Windows Update named; `FirstInstallDate`.
- New in C here: `initguid.h` before `devpkey.h` in `devdriver_win.c` turns the property keys'
  declarations into definitions, in that one file only.

**Measured** (owner's PC, unelevated and elevated alike):
- 15 present Net-class devices, every property read, 0.25-0.8 ms each, 5.7 ms in all; every field
  equal to `Get-NetAdapter`'s driver fields and `Get-PnpDeviceProperty` (dates differ only by
  time zone). Built-in drivers (WAN Miniports, Wi-Fi Direct, Kernel Debug, Hyper-V switch,
  Bluetooth PAN) all dated 2006-06-21.
- The match to an interface is by the driver key's `NetCfgInstanceId` (as `speed_duplex`).
  Through the service: `Ethernet 3` Realtek 10.80.20.407, 2026-04-07, installed
  2026-08-22T14:36:34Z; `Wi-Fi 2` Intel 24.40.0.4, 2026-04-13, installed 2026-06-21T02:12:40Z.
- The logs: System 35 007 records, 20 MB of 20 MB, oldest 51.7 days back; Application 30 625,
  121.9 days; Setup 2 444, 1 MB, 81.7 days. `log_reach` read through the service matched.
- 30 days of System, every level: 21 466 events in 318-342 ms wall, 47 ms CPU; with 8 event ids in
  the query, 607 events in 60-63 ms (`Get-WinEvent`: 595 events, 190 ms). The query's ids also
  match other providers using the same numbers (Wininit 19, Kernel-General 20, Kernel-Boot 20).
- `messages_of` Windows Update 19 over 30 days: 277 in the period (the dump's group count), 30
  listed, about 5 000 characters: the short titles fit 30. Many were the same title
  (WindowsAppRuntime, 21 of 30): folding repeats was not taken (owner: B2 not now).

## 35. ICMP echo from the front-end: binding, the source lookup, and the timeout floor (Phase 11, item 1a, `core/ping*.c`, `cli/dump_ping*.c`, 2026-12-04)

Sources (Microsoft Learn, read 2026-12-04): IcmpSendEcho2Ex and Icmp6SendEcho2 (synchronous
when Event and ApcRoutine are both NULL; the number of replies is returned after at most
Timeout ms; 0 means no reply, with the reason from GetLastError; the reply buffer holds one
reply structure, the request data, 8 more bytes and an IO_STATUS_BLOCK; SourceAddress picks the
sending address), ICMP_ECHO_REPLY (Address, Status, RoundTripTime "in milliseconds"; "on a
64-bit platform, ICMP_ECHO_REPLY32 should be used": the first three fields have the same offsets
in both, and only they are read), GetBestRoute2 (an interface given by LUID; Learn does not say
the answer is restricted to it), GetIpForwardTable2. No privilege is documented for any of them.
The target literal is parsed by `RtlIpv4StringToAddressExA` (strict) and
`RtlIpv6StringToAddressExA`, after a character check that refuses anything but digits, hex
letters, `.` and `:` (so a name never reaches the parser, and nothing here resolves names).

**Measured on the owner's PC** (Windows 10.0.26300, release build of `phase-11-ping`, the user's
own unelevated terminal, 2026-12-04 22:11-22:16 UTC; target 1.1.1.1, chosen by the engineering
team for the measurement only; `pktmon` counters only, filtered to 1.1.1.1, no packet content
saved, printed or pasted; the oracle `ping -S`, summary lines only).

- **Unelevated works.** `IcmpCreateFile` and `Icmp6CreateFile` both open; every echo to the
  gateway and to 1.1.1.1 was answered (32 of 32), nothing refused. Measured in the front-end
  only: the engineering team ruled the service out (M3), so the service's token was not tried.
- **Norton:** no prompt, no block, for an unknown program sending ICMP from the user's account.
- **The gateway per interface** comes from the default routes' next hop: both `Ethernet 3`
  and `Wi-Fi 2` have one default route each, and the same gateway address (`gateway_shared`).
  The routes tied at metric 35 and Windows' own pick was `Ethernet 3` (`--dump route`).
- **The source lookup sends nothing:** 1 200 `GetBestRoute2` calls (300 per interface and target,
  about 5 us each) and `pktmon counters`: "All counters are zero." Every answer was a route on
  the interface given (1 200 of 1 200).
- **Binding works.** The positive control (one `ping`) counted 1 packet out and 1 in on the
  Realtek adapter. The echo run sent 16 requests to 1.1.1.1, 4 bound to each interface and 8
  unbound: the counters show 8 out and 8 in on each adapter. The 4 bound to each interface left
  through that interface's adapter: to the shared gateway, bound to `Ethernet 3` the call took
  0.5-0.6 ms and bound to `Wi-Fi 2` 1.5-5.6 ms, as `ping -S` gives for each (0-1 and 1-4 ms).
- **Unbound cannot be credited to an interface on a tie.** The 8 unbound requests split 4 and
  4, not all through Windows' pick. In three runs the unbound series went through either
  adapter with no fixed pattern (unbound to the gateway: 0.2-0.5 ms in some series, 1.2-2.2 ms
  in others, independent of which interface's block they were in).
- **Agreement with `ping -S`:** within 1 ms on every minimum and median (FINDINGS 2o).
- **Resolution:** RoundTripTime is whole milliseconds, so a wired gateway reads 0 ms; the call
  time by the steady clock (QPC) resolves 0.1 ms and was 0.2-0.6 ms for it.
- **Timeouts** (target 192.0.2.1, RFC 5737 TEST-NET-1, which nothing answers): every request
  returned `timed_out` (IP_REQ_TIMED_OUT, no Windows error). With Timeout 1 000 ms the call
  took 816-1 004 ms; **with 300 ms it took 390-510 ms**: Windows does not wait less than about
  500 ms, so a shorter timeout does not shorten a call. An answered request took 0.2-14 ms.
- **Times:** 32 answered requests with 200 ms between requests in a series: 5.2 s for the whole
  run, under 1 ms of CPU (`cost_ms` 0).
- IPv6 was checked only for opening (no IPv6 default route on this PC, COLLECTOR_NOTES 32).

**The built tool, checked** (item 1c, build c78d4392b9608145, front-end and service the same build;
Claude desktop's server started with `--enable-ping --ping-public 1.1.1.1`; 2026-12-04 22:43-22:56
UTC).
- **Against `ping -S`** (10 requests each, summary lines only, between two tool calls): every
  minimum and median within 1 ms, 0 % loss everywhere. Tool 22:43 (count 4) / oracle / tool 22:50
  (count 5): Ethernet 3 gateway 0/0/0, min 0 avg 0 max 1, 0/0/1 ms; Wi-Fi 2 gateway 1/1/3, min 1
  avg 2 max 18, 1/1/2 ms; Ethernet 3 public 11/11/11, min 11 avg 11 max 12, 11/12/12 ms; Wi-Fi 2
  public 12/12/13, min 13 avg 13 max 16, 12/12/13 ms. The maxima differ where the oracle's ten
  requests caught a Wi-Fi spike the tool's four or five did not: the small-count limit the
  description states.
- **Time and cost:** 16 requests in 728 ms, 20 in 969 ms; `cost_ms` 0 and 15 (one tick);
  `via_service` false, `degraded` empty.
- **Size:** the real answer on this PC is **1 099 characters** (about 320 tokens). A worst case
  built from its shape (4 interfaces, 128-character aliases, every target partly lost under three
  reasons, all three `degraded[]` reasons, a clamped input) is **3 280 characters** (about 960).
- **Nothing else sends.** The static guarantees: the lint rule (ICMP calls only in
  `core/ping_win.c`; no lookup or socket calls anywhere) and `imports_check` (no DNS, HTTP or
  socket import). The capture, elevated `pktmon`, counters only, 19 s each, every other tool run by
  `scripts/cost-run.mjs` (a fresh server without `--enable-ping`, through the service):
  - ICMP and port 53 together (the first attempt): with the tools, 72 packets out on Wi-Fi and 111
    on Ethernet; baseline, nothing running, 69 and 70. The counters add both filters and name no
    process, so this cannot separate DNS from ICMP or one program from another: recorded, not
    used.
  - **ICMP only, with the tools:** 7 out on Wi-Fi (about 186 bytes each) and 5 on Ethernet (about
    179), **0 in**. **ICMP only, baseline:** 7 out on Wi-Fi (about 203) and 19 on Ethernet (about
    327), 0 in. An echo request from this program is 74 bytes and is answered (the positive
    control, and every echo today); these are larger, outbound only, unanswered, and as frequent
    with nothing running: Windows' own ICMP messages (such as port-unreachable answers to stray
    UDP), not ours. **No echo request was sent by any other tool.** DNS has no measured answer
    here (other programs query constantly); `imports_check` is the guarantee that this one cannot.
