# Tool contracts

Version: `schema_version: 7`. Changing a field's meaning or removing a field bumps
the version; adding a field does not.

**Version 7 (Phase 12 item 1, owner and engineering team, 2026-12-05; build\p12-batch1.md and
-batch2.md)** is one bump for `recent_events`' `messages_of` (section 7): identical messages are
folded into one row with a `count`, so a row in `messages` can hold many events, its `time_utc` is
the row's newest event, and `messages_shown` counts rows, not events; a page that ends with
`next_cursor` no longer sets `truncated`. The new inputs (`fold`, `cursor`, `max_messages` up to
50) and outputs (`count`, `first_utc`, `messages_covered`, `next_cursor`) need no bump. Every
tool's envelope says 7.

**Version 6 (Phase 9, owner-approved 2026-12-04, item 2)** is one bump for the link facts in
`disk_net_activity` (section 6): `link_bits_per_s` is renamed `link_rx_bits_per_s`, beside the
new `link_tx_bits_per_s`; both are null when the interface is not connected (Windows keeps the
last speed after a link drops: a bug in our answers since Phase 4); and `utilization_pct` is
the larger of receive rate over receive speed and send rate over send speed, in
`disk_net_activity` and in `system_snapshot`'s `net.busiest_interface`. The new `medium` and
`wifi` fields need no bump. Every tool's envelope says 6.

**0.14.1 at a glance (`schema_version` still 7):** nothing changed shape. `recent_events`
accepts `logs` beside `messages_of` when it includes the group's log or is the schema's
default (section 7). `server_info` gains `service.registered` and `service.windows_state`,
and `process.uses_service` and `process.from_bundle` (section 0). `history`'s message for a
service that does not answer tells installed and not running from not installed, and has a
sentence of its own for a copy started from a bundle (section 12). A new option, `--bundle`,
for a copy that an AI app installed as a bundle: it never uses the service and keeps no log
file.

**Phase 13 at a glance (v0.13.0, `schema_version` still 7; done 2026-12-11):** one field added:
`server_info`'s `service.token_write_restricted` (section on `server_info`). No tool's input or
other output changed. Two things a client can now meet that it could not before: a new install
has process events **off** (the installer asks; `server_info`'s `service.process_events.state`
says so), and the installer's first choice has **no service** (`history` then answers that it
needs the service; `server_info`'s `service.state` says so before any call). The set-up commands
(`--register-client`, `--diagnostics`, `--verify-install` and the rest) are command line only and
are documented in BUILDING.md, not here: none is an MCP tool.

**Phase 12a at a glance (v0.12.1, `schema_version` still 7; done 2026-12-07):** item 5: the
logged inputs are masked as answers are (section 3). Item 4: `recent_events` reads 30
days at severity error or critical without event ids, the ordering unchanged, and rule 8 in its
description and the prompt says how to see past the `top_n` cut (section 7). Items 1 and 2: event text masks this PC's name in
its name positions (rule A5, section 7), and A1 no longer masks inside a path. Item 2: the same
masks run on paths and command lines (rule P1, section 3): `process_detail`'s `image_path` and
`command_line`, `startup_items`' text fields and its `entry` input, `services_overview`'s
`executable` and `arguments`, `wmi_activity`'s `sample_operation`; `startup_items` gains
`entry_note` (section 8); the developer mode `--dump pathmasks`. Masking more of a text field's
content changes no field's meaning, and adding a field needs no bump, so no bump, as in Phase 12
item 3.

**Phase 12 at a glance (v0.12.0, `schema_version` 7):** `recent_events`' `messages_of` lists
pages of folded rows with `fold`, `cursor`, `count`, `first_utc`, `messages_covered` and
`next_cursor`, up to 50 rows (section 7; the bump above); `system_snapshot`'s `host` gains
`running_s`, `last_power_on` and `last_start_from_off` (section 1); event text has account names
and addresses masked and the direction marks around dates removed (section 7); the developer
modes `--dump eventpage`, `--dump boot` and `--dump masks`.

**Phase 11 at a glance (v0.11.0, `schema_version` still 6):** a new tool, `network_latency`
(section 14), the only one that sends traffic (DESIGN D21): absent from `tools/list` unless the
front-end was started with `--enable-ping`; `server_info` gains `active_tests` (section 0);
`recent_events`' description points driver questions to `disk_net_activity`'s `driver` (section 7);
the developer mode `--dump ping`.

**Phase 10 at a glance (v0.10.0, `schema_version` still 6):** a new tool, `find_processes` (a pid
by name, section 13); `disk_net_activity`'s interface rows gain `default_route`,
`speed_duplex` and `driver`, and the answer `default_route_elsewhere` (section 6);
`history metric=processes` lists 10 rows and 5 runs by default (`max_rows`, `max_runs`), names
exit-only rows in full (`name_cut` when it cannot) and gives a null `parent_pid` when the parent is
unknown (section 12); `recent_events` gains `event_ids`, a 30-day lookback for narrow queries,
`messages_of` and `log_reach`, and masks device instance IDs in messages (section 7);
`process_detail`'s description says a process started by a service refuses the command-line read.

**Phase 9 at a glance (v0.9.0):** `process_detail` gains `include_command_line` (off by
default; `command_line`, `command_line_chars`, read in the front-end only) and always reports
the five version fields (`file_version`, `file_version_parts`, `product_version`,
`product_version_parts`, `product_name`); `services_overview` and `startup_items` gain
`include_versions` for the same five fields; `disk_net_activity`'s interfaces gain `medium`,
`link_rx_bits_per_s` / `link_tx_bits_per_s` and `wifi` (version 6). The exe carries an
application manifest (Windows 10/11 `supportedOS`, `asInvoker`) so Windows reports its own files'
true versions. Sections 3, 6, 8 and 9 have the details.

**Version 5 (Phase 8, owner-approved 2026-12-03)** is one bump for three changes to `history`
(section 12): runs of repeated short-lived processes replace their individual rows by default
(`coalesce`); for `metric=processes` the period ends at `complete_through_utc` while it is given
(`after_complete_through`); and every UTC time comes from the nearest system reading's own
clock. Every tool's envelope says 5.

**Version 4 (Phase 7, owner-approved 2026-12-02, P2-1)** is one bump for the process-event
work, in one pull request with no release between its parts: `server_info.data.service`
gains `process_events` (below), and `history` gains its process-event fields and the
bucket-width rename (section on `history`; landing in the same pull request). Every tool's
envelope says 4.

**Version 3 (Phase 5, owner-approved 2026-11-28)** changed one thing: `cpu_core_activity`
returns a compact view by default (`detail=summary`: `cores` is `null`, with `by_class`,
`unparked` and `notable` instead); `detail=full` gives the version 2 output, plus the new
`perf_limit_pct` and `perf_limit_flags` on every row. Every tool's envelope says 3.

**Version 2 (Phase 4, owner-approved 2026-11-27)** changed three things, in one bump:

1. `degraded[]` entries are `{"fields": [...], "reason": "..."}`, one entry per reason
   (`field` is gone). Fields that are null for the same reason share one entry.
2. `system_snapshot`'s `top.*` entries name their value with its unit, as `top_processes`
   does (`value` is gone): `cpu_pct_total`, `hottest_thread_pct`, `private_ws_bytes`,
   `io_bytes_per_s`.
3. `truncated` is true only when the server left out something the request asked for: a
   server cap (a row's 32 services or 16 pids, `exited_in_window` beyond `top_n`) or a read
   limit (20 000 events per log, the group table full). The `top_n` / `top_threads` cut is
   what was asked for and does not set it; the totals (`process_count`, `thread_count`,
   `group_count`, `exited_count`) say how many there were.

Also in Phase 4, without a bump: thread wait reasons 3 and 4 are named PoolAllocation and
DelayExecution (were SystemAllocation, ExecutionDelay), and event messages have account
SIDs masked (`recent_events`, below).

## Conventions

- Units live in field names: `_pct`, `_ms`, `_bytes`, `_bytes_per_s`, `_per_s`, `_c`, `_w`, `_utc`.
- `cpu_pct_total` is a share of all logical processors (0–100).
  `cpu_pct_of_one_core` is a share of a single logical processor (0–100 × thread count).
  A single-threaded spin loop on a 24-thread CPU is about 4.2 and 100 respectively.
- CPU percentages are time-based (`% Processor Time` semantics), not frequency-scaled
  utility. Task Manager and TMOG may show different values.
- Memory: `private_ws_bytes` is private working set; `commit_bytes` is private commit.
- Timestamps are ISO-8601 UTC with milliseconds.
- Numeric inputs outside their range are clamped, and listed in `clamped[]` as
  `{input, requested, used}` (changed in Phase 3 from bare names; no client had seen a
  non-empty `clamped[]`, so `schema_version` stays 1).

## Envelope (every tool)

```json
{
  "schema_version": 7,
  "tool": "top_processes",
  "captured_at_utc": "2026-11-26T12:40:03.512Z",
  "window_ms_actual": 3004,
  "elevated": false,
  "via_service": false,
  "cost_ms": 7,
  "clamped": [{"input": "window_seconds", "requested": 30, "used": 10}],
  "degraded": [{"fields": ["image_path", "package", "priority_class", "affinity_mask", "eco_qos"],
                "reason": "OpenProcess refused (error 5, access denied)"}],
  "truncated": false,
  "data": {}
}
```

`captured_at_utc` is when the call started, just before any sampling window: the window
runs from about that time for `window_ms_actual` (checked against nvidia-smi,
ORACLE.md, 2026-11-28).

`via_service` (Phase 6) is `true` when the winperf-mcp service ran the tool and produced
its data; `elevated` is then the service's token. The front-end supplies only the
foreground window's pid. `false` means the tool ran in the front-end: always for
`server_info`, `startup_items`, and `services_overview` with `include_arguments`; for
every tool with `--no-service` or when the service is absent, refused, a different build
(`server_info.data.service` says which), or busy. When the service fails during a call
(it stops, the PC sleeps, the reply is over 1 MiB or does not match), the front-end runs
the whole call again itself and adds one `degraded[]` entry with `fields: ["*"]` saying
why; every tool is read-only, so the second run is safe.

## 0. `server_info` — connection check (Phase 1)

No inputs (`{"type":"object","additionalProperties":false}`); any argument is a tool
error. Reads no telemetry. `window_ms_actual` is always 0.

```json
{
  "server": {"name": "winperf-mcp", "version": "0.7.0", "build_id": "3f0c9a1e5b2d7c44",
             "build": "debug", "compiler": "MSVC 194435207", "asan": false, "arch": "x64"},
  "process": {"pid": 1234, "elevated": false, "mode": "stdio",
              "uses_service": true, "from_bundle": false},
  "service": {"state": "running", "pid": 4321, "version": "0.7.0",
              "build_id": "3f0c9a1e5b2d7c44", "win_error": 0, "token_write_restricted": true,
              "registered": null, "windows_state": null},
  "protocol": {"era": "modern", "version": "2026-07-28",
               "supported_modern": ["2026-07-28"],
               "supported_legacy": ["2025-11-25", "2025-06-18", "2025-03-26"]},
  "limits": {"max_frame_bytes": 1048576},
  "tools": ["server_info"]
}
```

`protocol.era` is `modern` when the request carried 2026-07-28 `_meta`, `legacy` when the
client opened with `initialize`; `protocol.version` is the revision in use for that request.

`server.build_id` (Phase 6, D17) is a hash of the sources and the tool schemas (since
Phase 7; before, the schemas only): it changes whenever the code or an output shape
changes, and is the same for debug and release builds of the same sources. `service` is what this front-end finds on the pipe at
the time of the call, and is absent with `--no-service`. `state` is `running`, `absent`
(nothing answered at the pipe: not installed, or not started; `registered`, below, says
which), `refused` (the pipe refused this account),
`wrong_session` or `unverified_owner` (the pipe's server is not the real service: nothing
is sent to it), `version_mismatch` (another build: compare `service.version` and
`service.build_id` with `server.*`; reinstall so both match), or `broken` (its hello was
not usable). `pid` and the version fields are `null` when not read; `win_error` is the
Windows error of the step that failed, 0 if none.

`service.token_write_restricted` (Phase 13, 0.13.0, DESIGN D14; a field added, so
`schema_version` stays 7) is what the service found when it looked at its own token at its
start: `true` when the token is write-restricted, `false` when it is not, `null` when no
service answered or the one that did is another build or did not say. `false` is reported, not
refused: the service keeps running, and `--verify-install` fails its check and asks for one
restart of Windows.

`process.uses_service` and `process.from_bundle` (0.14.1; two fields added, so
`schema_version` stays 7; the design reviewer, 2026-12-15). `uses_service` is `false` when
this process never sends a call to the service: started with `--no-service`, or from a bundle.
The `service` object is then absent, as before, and this field says why an assistant finds
none. `from_bundle` is `true` when the program was started with `--bundle`, the one argument
an AI app's bundle passes: that copy never uses the service and keeps no log file, as
`--no-service` and `--no-log-file` together, and offers no `network_latency`. `--bundle` is
refused with `--service`, `--log-file`, `--enable-ping`, `--dump` and every set-up or install
command.

`service.registered` and `service.windows_state` (0.14.1; two fields added, so
`schema_version` stays 7; the design reviewer, 2026-12-15). When nothing answers at the pipe
(`state` `absent`), and only then, the front-end asks Windows' service manager one thing
about the service named `winperf-mcp`: whether it is registered, and its state. `registered`
is `true` or `false`, and `null` when Windows was not asked (any other `state`) or could not
be asked. `windows_state` is Windows' own word for it when `registered` is `true` and the
state was read: `stopped`, `start_pending`, `running`, `stop_pending` or `paused`; else
`null`. `state` keeps its seven values and its meaning, what answered at the pipe. So
`absent` with `registered` `true` and `windows_state` `stopped` is the first minutes after
Windows starts (the service is a delayed start) or a service that was stopped; `absent` with
`running` or `start_pending` is a service that is up and whose pipe is not there yet. The
read is of that one service's status: not its configuration, its path or its account, and
no other service; nothing is changed. The service itself never asks, and a front-end started
with `--no-service` has no `service` object at all.

`service.process_events` (Phase 7, DESIGN D20) is the service's process-event session as the
service reports it in its greeting at the time of the call, or `null` when it reported none
(an older service, or no greeting). `state` is `running` (starts and exits come from the
session), `disabled` (switched off: `history` uses process snapshots) or `failed` (switched
on but not running: `win_error` and `failed_step` say why; the service tries again every 10
minutes). `session` is the session's exact name (`logman query -ets` lists it while it
runs); `since_utc` is when this state began. `unread` lists the event versions this build
does not read, seen since the service started (for example `"start (id 1) version 5: not
read"`), at most 8, with `unread_more` when there were more; such events are never read at
guessed offsets, and `history` uses snapshots while they arrive.

`active_tests` (Phase 11, DESIGN D21) is always present: `{"network_latency": {"enabled":
false, "public_target": null}}` unless the server was started with `--enable-ping`, then
`"enabled": true` and `"public_target"` `"configured"` or `"not_configured"`. The address is
never reported. `tools` lists only the tools this server lists in `tools/list`.

All tools carry the annotations `readOnlyHint: true`, `destructiveHint: false`,
`idempotentHint: true`, `openWorldHint: false`.

## Rules shared by the Phase 3 tools

- Inputs are closed (`additionalProperties: false`). An unknown key, a wrong type (a string
  for a number, a non-integer number for an integer, an unknown enum value) is a **tool
  error** (`isError: true`) that names the input. An integer out of range is **clamped**
  and reported in `clamped[]` as `{"input": "window_seconds", "requested": 30, "used": 10}`.
  **Exception: identifiers** (`process_detail`'s `pid`) are never clamped; out of range is a
  tool error (`invalid input pid: must be 0 to 4294967295 (got -1)`), because a nearby
  value names a different process (decided 2026-11-27).
- **An input sent as `null` counts as not given** (Phase 14, the design reviewer, 2026-12-14),
  in every tool and in `--dump`: an optional input takes its default, exactly as if its key
  were absent, and a required one is refused as missing (`invalid input pid: is required`).
  `cursor` as `null` means no cursor, the first page. Where a list needs at least one item
  (`recent_events`' `logs` and `event_ids`), an empty list counts as not given too;
  `providers`, which may be empty, is unchanged. The key must still be a known one: an unknown
  key is refused whatever its value. Before 0.14.0 a `null` was a wrong type and the call was
  refused; a client may send `null`, or an empty list, for an input it leaves out. A client
  may do something else as well: on the test laptop on 2026-12-14 a client sent inputs at
  their defaults that the assistant had not given. See `recent_events`, "`logs` beside
  `messages_of`", for the one place where that mattered. This is not clamping, so the rule for identifiers stands. It changes what
  the server accepts, not what it returns: `schema_version` stays 7, and the input schemas
  are unchanged (they still give each input's one type).
- Rates are rounded the same way in every tool: `cpu_pct_total` to 3 decimals,
  `cpu_pct_of_one_core` and `hottest_thread_pct` to 2, `ctx_switches_per_s` to 1, bytes
  per second to whole numbers.
- Outputs are open: new fields may appear without a `schema_version` bump, so the output
  schemas do not set `additionalProperties: false`.
- Sampling tools take `window_seconds` (whole seconds, 1–10). Calls are served one at a
  time (DESIGN.md §7), so a client that sends several sampling calls at once waits for the
  sum of their windows.
- Fields that a later phase adds (GPU, disks, network, endpoints) are absent until then,
  not `null`.
- Text from other software (process, service, module and volume names, paths, power plan
  names, event providers and messages) is cleaned (COLLECTOR_NOTES §6) and only ever
  appears in the fields named for it.
- Schemas: `docs/schemas/<tool>.input.json` and `<tool>.output.json` (all five tools,
  `server_info` included); those files are what `tools/list` serves.
- Schemas stay portable to clients that map them onto a single-type dialect (the OpenAPI
  subset Gemini function declarations use; MCP Inspector `--strict` warns about these): a
  nullable field is `{"anyOf": [{"type": "number"}, {"type": "null"}]}`, never
  `"type": ["number", "null"]`, and no property schema is an empty `{}`. `test_schemas`
  enforces both.

## 1. `system_snapshot` — start here

| Input | Default | Range |
|---|---|---|
| `window_seconds` | 2 | 1–10 |

```json
{
  "host": {"logical_cores": 24, "physical_cores": 16, "uptime_s": 86400, "running_s": 82800,
           "power_plan": "Balanced",
           "last_power_on": {"utc": "2026-12-03T19:46:58.923Z", "kind": "sleep_resume"},
           "last_start_from_off": {"utc": "2026-12-03T12:12:53.148Z", "kind": "fast_startup"}},
  "cpu": {"total_pct": 6.1, "max_core_pct": 99.2, "max_core_group": 0, "max_core_number": 7,
          "dpc_pct": 0.3, "interrupt_pct": 0.2, "perf_pct": 231.0, "ctx_switches_per_s": 18400},
  "memory": {"total_bytes": 0, "available_bytes": 0, "commit_bytes": 0,
             "commit_limit_bytes": 0, "standby_bytes": 0, "load_pct": 41,
             "hard_faults_per_s": 12.0, "pages_input_per_s": 96.0},
  "volumes": [{"root": "C:\\", "label": "Windows", "file_system": "NTFS",
               "total_bytes": 0, "free_bytes": 0, "free_pct": 37.5}],
  "process_count": 312,
  "disks": [{"name": "1 C:", "latency_ms": 0.075, "busy_pct": 2.2, "read_bytes_per_s": 4077,
             "write_bytes_per_s": 599278, "queue": 0.003}],
  "net": {"rx_bytes_per_s": 165030, "tx_bytes_per_s": 11550,
          "busiest_interface": {"name": "Ethernet 3", "rx_bytes_per_s": 165030,
                                "tx_bytes_per_s": 11550, "utilization_pct": 0.1}},
  "gpu": [{"name": "NVIDIA GeForce RTX 4060 Ti", "busiest_engine_pct": 7.5,
           "dedicated_used_bytes": 4170059776, "dedicated_total_bytes": 16889413632,
           "vendor": {"source": "nvml", "temp_c": 44, "fan_pct": 0, "power_w": 13.8,
                      "clock_core_mhz": 330, "clock_mem_mhz": 810}}],
  "top": {"cpu": [], "core_peg": [], "memory": [], "io": [], "gpu": []}
}
```

- **Uptime and the kind of power-on** (Phase 12 item 2; owner and engineering team, 2026-12-05;
  `build\p12-batch3.md`, `-batch4.md`; measured in M3-M6; FINDINGS 2n has the case that prompted it).
  - `uptime_s` (`GetTickCount64`) counts from the last **full start**: a Restart, or a shutdown with
    Fast Startup off. With Fast Startup on (Windows' default) Shut down hibernates the kernel
    ("During Fast Startup, the kernel session is not closed, but it is hibernated", Microsoft Learn)
    and does not reset it, and it counts time asleep. It matches Task Manager's Up time.
  - `running_s` (`QueryUnbiasedInterruptTime`, documented to leave out sleep and hibernation): the time
    the PC has actually run since then. On the owner's PC, 4 d 6 h of 5 d 5 h.
  - `last_power_on` and `last_start_from_off`: `{"utc", "kind"}` from the System log, by a fixed rule
    (`core/powerlog.c`): Kernel-General 12 with its `StartTime` is `full_start`; a
    Power-Troubleshooter 1 right after a Kernel-Power 42 with the same `TargetState` and
    `EffectiveState` (`SYSTEM_POWER_STATE`, winnt.h) is `fast_startup` (6 then 5: asked for off,
    hibernated), `hibernate_resume` (5, 5) or `sleep_resume` (2-4), at its `WakeTime`. **Any other
    sequence, or a missing field, is `unknown`**, never the nearest match. `last_start_from_off` is the
    newest `full_start`, `fast_startup` or `unknown` one (an unknown one may have been from off).
    Kernel-Power 107 is never read (its time is when the PC went down, not the wake), nor Kernel-Boot
    27's `BootType` (its values are not documented by Microsoft, and it is reported missing after Fast
    Startup on some builds). No registry value is read: the Fast Startup setting is not reported; its
    effect is.
  - **Null, with one `degraded[]` reason for both fields,** when the System log cannot say: it is empty
    or starts after the last full start ("does not reach back to the last full start"), it holds no
    full start at the boot time, or it could not be read (with the Win32 error).
  - **Kept between calls** (C1-C3): reading costs about 36 ms, Windows' own search inside `EvtNext`
    (M4: render, query and close together under 0.7 ms). The result is kept in the tool's long-lived
    state, per process, and read again when the boot time (now minus `GetTickCount64`, 2 s margin) or
    the time not running (`GetTickCount64` minus `QueryUnbiasedInterruptTime`, **1 000 ms threshold**;
    M5: it moved at most 16.3 ms in 2 minutes awake) changes, and for 120 s after a change is first
    seen (Windows logs the wake about a second late). A read that failed is not kept. `cost_ms` does not
    show the read: it is this process's CPU time, and the search runs mostly in Windows' Event Log
    service. Measured as wall time minus the window (M6, 2026-12-05): a call that reads adds about 40 ms
    in the front-end and 60 ms through the service; a kept call adds nothing measurable (15-17 ms
    against 12-16 before). Size: the three fields add 165 characters on the owner's PC, 181 at most.
- `cpu.total_pct` is from `GetSystemTimes`; `max_core_*`, `dpc_pct`, `interrupt_pct`,
  `perf_pct` and `ctx_switches_per_s` from PDH (`\Processor Information`, `\System`).
- `max_core_group` / `max_core_number`: the busiest logical processor, as PDH numbers it
  (processor group, then number within the group); `null` when no core had a valid value.
- `perf_pct`: processor performance against nominal frequency. **100 is the processor's
  nominal (base) frequency; above 100 is turbo boost; well below 100 while the CPU is busy
  suggests thermal or power throttling.** It is not a 0–100 load figure.
- `hard_faults_per_s` (`\Memory\Page Reads/sec`) and `pages_input_per_s`
  (`\Memory\Pages Input/sec`): reads from disk to resolve hard page faults. High values with
  low `available_bytes` mean paging. Exact meaning: COLLECTOR_NOTES (checked in Phase 3).
- `volumes`: fixed drives only (network and removable drives can block for seconds).
  `free_bytes` is the space available to the server's user (`GetDiskFreeSpaceExW`, which
  honours quotas).
- Each `top.*` list holds up to three entries, `{pid, name, <value>}`, the value named
  with its unit as in `top_processes`: `cpu` by `cpu_pct_total`, `core_peg` by
  `hottest_thread_pct`, `memory` by `private_ws_bytes`, `io` by `io_bytes_per_s` (read +
  write). Only entries with a value above zero are listed (an idle machine has short
  lists), and never the System Idle Process. (`value` until schema_version 2.)
- Rounding: `total_pct`, `max_core_pct`, `dpc_pct`, `interrupt_pct` 2 decimals;
  `perf_pct`, `hard_faults_per_s`, `pages_input_per_s`, `free_pct` 1;
  `ctx_switches_per_s` whole.
- A volume whose size cannot be read is left out with a `degraded[]` entry; one whose
  label cannot be read keeps its row with `label` and `file_system` `null`.
- `host.physical_cores` is 0, with a `degraded[]` entry, when Windows does not report it.
- `memory.commit_bytes` is memory promised to programs, backed by RAM plus the page file:
  above `total_bytes` is normal and is not paging. `hard_faults_per_s` (Memory\Page
  Reads/sec) counts disk reads that resolved hard faults, *including ordinary file reads
  through the file cache*: it is high whenever a program reads files, and means paging
  only with low `available_bytes` and no file reading to explain it.
  `pages_input_per_s` × 4096 is the bytes per second read that way. The schema
  descriptions say so, after models misread both (CLIENTS.md, ORACLE.md).
- PDH figures are `null` with a `degraded[]` entry when PDH refuses a counter or the query
  fails; the rest of the snapshot is still returned. The first call after the server starts
  opens the PDH query (100+ ms, visible in `cost_ms`); later calls reuse it.
- If the CPU self-check fails (`accounted_pct` outside 90–110, or a counter went
  backwards), `degraded[]` says the CPU figures of this window are unreliable.
- **Phase 4 sections** come from the same window as the rest of the snapshot.
  - All three PDH sets (`system`, and the `disks` and `gpu` sets shared with
    `disk_net_activity` and `gpu_activity` under D9) are opened before its first sample.
    The network interfaces (`GetIfTable2`) are read at both ends.
  - `disks`: one row per physical disk, a subset of `disk_net_activity`'s figures
    (`_Total` left out; `busy_pct` = 100 − % Idle Time, clamped to 0–100).
  - `net`: receive and send rates summed over physical interfaces only, since filter
    drivers repeat an adapter's byte counts in rows of their own; plus
    `busiest_interface`, by receive + send, with `utilization_pct` as in
    `disk_net_activity` (each direction over its own link speed; null when the interface
    is not connected; schema_version 6). null when the interface list is unavailable.
  - `gpu`: one row per hardware adapter (software adapters left out), with the same
    figures `gpu_activity` gives: `busiest_engine_pct` (Task Manager's GPU %), dedicated
    memory used and total (a used figure above the total is a counter fault: null plus a
    `degraded[]` entry), and the `vendor` reading (NVML on NVIDIA; null otherwise).
  - `top.gpu`: up to three `{pid, name, gpu_pct}`, as `top_processes`' `gpu_pct`.
  - Each source fails on its own. When the disk or GPU set is unavailable its list is
    `[]` with a `degraded[]` entry (`disks`; `gpu` and `top.gpu`); the rest of the
    snapshot is unaffected.

## 2. `top_processes`

| Input | Default | Range / values |
|---|---|---|
| `window_seconds` | 3 | 1–10 |
| `top_n` | 10 | 1–25 |
| `sort_by` | `cpu` | `cpu`, `core_peg`, `memory`, `io`, `context_switches`, `gpu` |
| `group_by` | `process` | `process`, `name` (merges processes with the same image name) |

```json
{
  "sort_by": "cpu", "group_by": "process",
  "processes": [{
    "pid": 1234, "name": "example.exe", "services": [],
    "session": 1, "is_foreground": false, "suspended": false, "is_self": false,
    "window_status": "steady",
    "cpu_pct_total": 4.2, "cpu_pct_of_one_core": 100.1, "hottest_thread_pct": 99.8,
    "threads": 18, "ctx_switches_per_s": 120,
    "private_ws_bytes": 0, "commit_bytes": 0, "handles": 0,
    "io_read_bytes_per_s": 0, "io_write_bytes_per_s": 0,
    "gpu_pct": 0.0, "gpu_dedicated_bytes": 0
  }],
  "process_count": 312,
  "exited_in_window": [{"pid": 9000, "name": "conhost.exe"}]
}
```

`core_peg` sorts by `hottest_thread_pct`, which is the point of the tool: it finds
the low-total, one-core-saturated process.

- `services`: names of the services running in that process (`svchost.exe` rows say which).
- `is_foreground`: owns the foreground window. `suspended`: every thread is waiting with
  wait reason Suspended.
- `window_status`: `steady`, `started` (created during the window; whole lifetime counted)
  or `no_baseline` (rates `null`), as in `--dump processes`.
- `group_by: "name"`: one row per image name (compared without regard to case), figures
  summed, plus `process_count` and `pids` (first 16); the row's `pid`, `session` and
  `window_status` are its busiest member's; `hottest_thread_pct` is the hottest thread of
  any member; `suspended` only if every member is; `is_foreground` / `is_self` if any is.
- `services` lists at most 32 names per row, `pids` at most 16; a row cut at either cap
  sets `truncated`.
- `exited_in_window`: at most `top_n` entries; `exited_count` says how many exited, and
  `truncated` is set when the list was cut. More processes than `top_n` is not truncation
  (`process_count`).
- The System Idle Process (pid 0) has no row: its "CPU" is the machine's idle time and
  would top every CPU ranking. It is still counted in `process_count`.
- No process is opened: everything comes from the system process list, the service
  manager and the foreground window, so the output is the same elevated or not.
- Command lines are not collected (DESIGN.md §7; Issue #4).
- **GPU columns (Phase 4).**
  - `gpu_pct` is the process's busiest GPU engine over the window on any adapter: the
    figure Task Manager shows per process. A process that uses two adapters shows the
    busier one, not the sum.
  - `gpu_dedicated_bytes` is its dedicated GPU memory at the end of the window, summed over
    adapters.
  - A grouped row shows its busiest member's `gpu_pct` and every member's memory.
    `sort_by: "gpu"` ranks by `gpu_pct`.
  - The shared `gpu` PDH set (D9, the same slot as `gpu_activity`) is sampled just outside
    both ends of the process window.
  - Measured on the owner's PC: a later `gpu_activity` call costs 15 ms and `top_processes`
    31 ms, against a budget of today + 30 ms. So the columns are filled on every call, not
    only with `sort_by: "gpu"`.
  - When the counters are unavailable both columns are null, with a `degraded[]` entry
    each.
- Later: `group_by: "app"` (Issue #6).

## 3. `process_detail`

| Input | Default | Range |
|---|---|---|
| `pid` | required | 0–4294967295 |
| `window_seconds` | 3 | 1–10 |
| `top_threads` | 5 | 1–20 |
| `include_thread_modules` | false | opt-in, see below |
| `include_addresses` | false | one row per connection in `endpoints`, with IP addresses |
| `include_command_line` | false | adds `command_line` and `command_line_chars`; the call runs in the front-end (Phase 9, below) |

```json
{
  "pid": 1234, "name": "example.exe", "is_self": false,
  "image_path": "C:\\...", "started_utc": "...",
  "command_line": "\"C:\\...\\example.exe\" --type=renderer", "command_line_chars": 41,
  "file_version": "5.54.46.0", "file_version_parts": [5, 54, 46, 0], "product_version": "5.54.46",
  "product_version_parts": [5, 54, 46, 0], "product_name": "Corsair iCUE",
  "parent_chain": [{"pid": 900, "name": "explorer.exe"}], "parent_chain_end": "parent_exited",
  "services": [], "package": null, "priority_class": "Normal",
  "affinity_mask": "0xFFFFFF", "eco_qos": false, "suspended": false, "session": 1,
  "cpu_pct_total": 4.2, "cpu_pct_of_one_core": 100.1,
  "private_ws_bytes": 0, "commit_bytes": 0, "handles": 0,
  "io_read_bytes_per_s": 0, "io_write_bytes_per_s": 0,
  "gpu_engines": [{"adapter_luid": "0x00000000_0x20B788AF", "type": "VideoDecode", "pct": 26.3}],
  "gpu_dedicated_bytes": 268079104,
  "endpoint_count": {"tcp": 21, "udp": 51},
  "endpoints": [{"pid": 17548, "name": "chrome.exe", "proto": "tcp", "state": "ESTABLISHED",
                 "remote_scope": "public", "port_role": "remote", "port": 443, "count": 14}],
  "endpoint_list_connections": 18,
  "thread_count": 18,
  "threads": [{"tid": 5678, "cpu_pct_of_one_core": 99.8, "priority": 8,
               "ctx_switches_per_s": 3, "state": "Running", "wait_reason": null,
               "start_module": "example.dll"}]
}
```

- Access (DESIGN.md §7): one `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)`, never
  escalated. `image_path`, `package`, `priority_class`, `affinity_mask` and `eco_qos` need
  it; when it is refused each is `null` with its own `degraded[]` entry naming the call and
  the Win32 error. Processes with no image file (System, Idle, Registry, Memory
  Compression, Secure System) report "no image file", not "access denied".
- Other users' processes through the service (Phase 6, D16): the service opens no
  process in another user's session (fast user switching), so those five fields, and
  `start_module` with `include_thread_modules`, are `null` with the reason "belongs to
  another user's session; not revealed by the service". Services (session 0) and your own
  session are opened as usual. Everything from the process list (name, CPU, memory,
  threads, `session`) is shown as before.
- `parent_chain` (and everything else) comes from the system process list and is always
  filled. It stops at `parent_chain_end`: `root` (no parent), `parent_exited` (parent gone,
  or its pid now belongs to a process created after the child) or `max_depth` (8).
- `threads`: the `top_threads` busiest threads in the window (a thread that started in
  the window counts its whole life; one older than the window but missing from the first
  snapshot has `null` rates and sorts last). `state` and `wait_reason` come from the process
  list, named with the documented values only (COLLECTOR_NOTES §8): states 0-7
  (Initialized, Ready, Running, Standby, Terminated, Wait, Transition, DeferredReady) and
  wait reasons 0-36 (Executive, FreePage, PageIn, PoolAllocation, DelayExecution,
  Suspended, UserRequest, then the `Wr...` reasons: WrUserRequest 13, WrQueue 15, ...), as
  Microsoft lists them for the CSwitch ETW event. Any other value is written `"code N"`.
  `wait_reason` is `null` unless `state` is Wait. (Phase 4: 3 and 4 were SystemAllocation
  and ExecutionDelay, the .NET names; now the kernel names, like every other value.)
- `eco_qos`: `true` when the process asked for EcoQoS (`PROCESS_POWER_THROTTLING_EXECUTION_SPEED`
  set in both the control and the state mask), else `false`, which includes "the system
  decides" (COLLECTOR_NOTES §7). `affinity_mask` is hex; `priority_class` is the
  `GetPriorityClass` name, or `"code 0x..."` for a value the page does not list.
- `package` is `null` both for a process that is not a packaged app (no `degraded[]`
  entry) and when the call is refused (with one).
- `start_module` is present only with `include_thread_modules: true`. It opens the
  target with `PROCESS_QUERY_INFORMATION` and each listed thread, and asks Windows which
  mapped file contains the thread's start address (`GetMappedFileNameW`); no process memory
  is read. Anti-cheat or security software may flag a process being opened this way.
  The thread right is `THREAD_QUERY_INFORMATION` (the limited one is refused for the start
  address: measured, COLLECTOR_NOTES §7). `null` + one `degraded[]` entry for the field
  (how many threads, the first failing call and its error) when refused (always, for
  protected processes).
- Tool error (not a protocol error) when the pid does not exist at the start, or exits
  during the window.
- **Versions, always (Phase 9, item 4; owner's batch 4, `build\p9-batch4.md`).** From the file at `image_path`, read where the call runs (the service on an ordinary call; the front-end with `include_command_line`). Without an `image_path` the five join its `degraded[]` entry. Five fields from the
  program file's version information, all self-reported by its maker:
  `file_version` (FileVersion text, cut at 64 characters), `file_version_parts`
  (`[major, minor, build, revision]` from the binary VS_FIXEDFILEINFO, 16 bits each),
  `product_version` (text, 64), `product_version_parts`, `product_name` (text, 128). Quote the
  text when matching an advisory; compare with the numbers, part by part (5.54 is newer than
  5.9). A part over 65 535 wraps, so the numbers can differ from the text (EasyAntiCheat: text
  1.0.12317156.0, parts 1.0.61924.0).
  - Five nulls and **no** `degraded[]` entry: the file has no version information (a complete
    answer, like `package`).
  - Five nulls **with** an entry: no known program path; the program is not on a local fixed
    drive (a UNC path, a mapped network drive, removable media, a CD/DVD or RAM disk: the file
    is **never opened**); or the file could not be read (its Win32 error).
  - Size, measured on the owner's PC: about 212 characters (62 tokens) a row in
    `services_overview` (200 rows: 69 741 -> 112 157 characters); +5 188 characters for
    `startup_items`' 59 entries; at worst 410 characters a row (`test_versions_tools`).
  - Only files on local fixed drives are read (`GetDriveTypeW` on the path's root, before the
    file is touched), in the front-end and in the service; no code in the file runs
    (`test_file_version_win`). The exe's application manifest makes Windows report its own files'
    true numbers (COLLECTOR_NOTES 15).
- **Command lines (Phase 9, Issue #4; owner's decisions 2026-12-03, `build\p9-batch1.md`).**
  Present only with `include_command_line: true` (absent otherwise, not null).
  - **Read with the user's own rights only.** Such a call never reaches the service
    (`svc_policy.c`, as `services_overview` with `include_arguments`): `via_service` is false and
    `elevated` is the front-end's token, so on that call facts about service processes may be
    null where an ordinary call fills them. The service never reads a command line (it refuses
    to, even if asked). Programs the user runs elevated in their own session are included:
    Windows grants the limited right on them, where `Win32_Process`, which reads process memory,
    gets nothing (13 such processes on the owner's PC; COLLECTOR_NOTES 7). A process started
    by a service runs under the service's account and refuses the read unelevated: both fields
    null with a reason (measured on 56 `cuepkg.exe` starts, COLLECTOR_NOTES 33; the reason
    Issue #43 was closed, FINDINGS 2m).
  - **Route:** `NtQueryInformationProcess(ProcessCommandLineInformation)` through the same one
    `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` rule, never `PROCESS_VM_READ`, looked up at
    run time (the class is not on Learn's page; its number, 60, was confirmed by 206 identical
    command lines against `Win32_Process` unelevated, 373 elevated).
  - **Never more than Task Manager shows:** the text ends at the first NUL inside the string
    Windows returns, and nothing after it is shown, counted or hashed. Some programs split their
    own command line in place (`wmiprvse.exe<NUL>-secured<NUL>-Embedding`); one that blanks a
    password the same way keeps it hidden. For some programs the text ends earlier than Task
    Manager's (seen: a 32-bit `WmiPrvSE.exe`, where Task Manager reads a copy we cannot without
    `PROCESS_VM_READ`).
  - `command_line`: cleaned as untrusted text (`TEXT_KEEP_SPACES`: control and invisible
    characters, CR, LF and tab become `?`) and cut at **1 024 characters**, never inside a
    character; the envelope's `truncated` is then true. `command_line_chars`: the visible length
    in UTF-16 units, before cleaning and the cut (27 of 227 readable command lines on the
    owner's PC were over 1 024: Electron apps; the longest 14 463).
  - **null**, both fields, with one `degraded[]` entry, when: the limited open was refused (the
    same reason and entry as `image_path`); the visible text is empty ("empty command line: Task
    Manager shows none", whether the line is empty or begins with a terminator: the reason does
    not say which); `STATUS_NOT_FOUND` (a minimal process with no image file); `STATUS_PARTIAL_COPY`
    (an isolated process: LsaIso, NgcIso); any other refusal, by its NTSTATUS; the call missing
    from ntdll; an answer out of bounds; the pid reused.
  - **Never written anywhere:** no response is logged (since Phase 12a the logged inputs are masked
    as answers are, `args_describe`); the `tools/call` log line names the
    inputs only. The description tells the model to quote only the part it needs.
  - **Size:** at most about 2 090 characters more than the same call without it (about 610
    tokens; 1 024 backslashes, each escaped; `test_process_detail_cmdline`).
  - Without the input, `image_path` and `parent_chain` are the way to tell same-named
    processes apart.
- **Paths and command lines are masked (rule P1; Phase 12a item 2, the owner's and the
  engineering team's decisions 2026-12-06, `build\p12a-batch3.md`, `-batch4.md`).** Text that
  other programs supply as a path or a command goes through the event-text masks of section 7
  (SIDs, device instance IDs, A1-A5, B1-B3; not the direction-mark step), then the cleaning, then
  the cut (`core/privacy_text.c`): mask, clean, cut. The fields: here `image_path` and
  `command_line`; `startup_items`' `name`, `entry`, `executable`, `arguments` and `task_path`, and
  its `entry` input (section 8); `services_overview`'s `executable` and `arguments` (section 9);
  `wmi_activity`'s `sample_operation` (section 11); and `--dump wmi`.
  - **What a client still sees.** `C:\Users\alice\AppData\Local\Discord\Update.exe` reads
    `C:\Users\*\AppData\Local\Discord\Update.exe`: a masked profile folder is the signed-in
    user's own, and the program, its folder and its version stay. On the owner's PC no two
    different values became one in any field, and no two programs became one (`--dump pathmasks`).
  - **What is read from the whole text.** Versions (read from the file at the unmasked path),
    `running_count` and Task Manager's `name` (matched on the file name), `origin` (the Windows
    folder check) and `command_line_chars` (the length Windows holds) use the text before
    masking. The masked text is only what is shown.
  - **Both routes.** The front-end and the service mask the same way, each reading this PC's
    names locally (`GetComputerNameExW`); `test_privacy_tools` runs every field through both.
  - **Accepted loss:** an ssh-style remote in a command line, `git@example.com:octo/repo.git`,
    reads `*@*:octo/repo.git` (A4): the path stays, the host and user do not. None on the owner's
    PC. A folder named by a variable (`%USERPROFILE%`) is never expanded and shows as written.
  - **The oracle** (`--dump pathmasks`, owner's PC, 2026-12-06): 153 profile folders masked
    (`image_path` 31, `command_line` 116, `startup_items` `executable` 5, `arguments` 1, services
    0), and one scheduled task's SID (in its `name`, `entry` and `task_path`, since Phase 5: a
    standing-rule defect, now fixed); A4, B1 and every other rule hit nothing; no value longer; the
    tool route and `ev_mask_text` agree on every value. Size: no answer longer; 31
    `process_detail` calls on programs in the profile folder 124 characters shorter in total
    (256 with the command line), `startup_items` with tasks 117 shorter; cost within one
    tick of the 15.6 ms clock.
- **GPU (Phase 4).**
  - The shared `gpu` PDH set (D9) is opened and sampled before the first process
    snapshot, and sampled again after the second.
  - `gpu_engines` lists each engine type the process used, per adapter, with that
    process's busiest engine of the type (two 3D engines at 5% and 30% give 3D 30). Types
    under 0.05% are left out, and the list is sorted busiest first. A video player shows
    VideoDecode, a game 3D.
  - `gpu_dedicated_bytes` is its dedicated GPU memory at the end of the window, summed
    over adapters. A per-adapter figure more than 1 GiB above what the whole adapter has
    in use is the counter fault seen live (3.45 TB on a 16 GB card). It is left out with
    a `degraded[]` entry.
  - Both fields are null, with `degraded[]` entries, when the GPU counters are
    unavailable.
- **Endpoints (Phase 4).**
  - Read after the window, from the same tables as `disk_net_activity`. Nothing opens the
    process.
  - `endpoint_count` gives its TCP and UDP endpoints.
  - `endpoints` lists its connected TCP endpoints to other machines, merged exactly as
    `disk_net_activity` merges them (by state, port role and port, and `remote_scope`, with
    a `count`). At most 20 rows; more sets `truncated`. `endpoint_list_connections` gives
    the count before merging and the cut.
  - Addresses appear only with `include_addresses`, one row per connection, and are never
    resolved to names.

## 4. `cpu_core_activity` (Phase 4; compact default in Phase 5)

| Input | Default | Range |
|---|---|---|
| `window_seconds` | 5 | 1–10 |
| `detail` | `summary` | `summary`, `full` |

Default (`detail=summary`, `schema_version` 3):

```json
{
  "hybrid": true, "logical_count": 24, "physical_count": 16,
  "cores": null,
  "by_class": [{"efficiency_class": 1, "logical_count": 16, "mean_total_pct": 7.4, "max_total_pct": 30.1,
                "mean_perf_pct": 188.2, "parked_count": 11, "throttled_count": 0},
               {"efficiency_class": 0, "logical_count": 8, "mean_total_pct": 1.6, "max_total_pct": 6.0,
                "mean_perf_pct": 115.6, "parked_count": 8, "throttled_count": 0}],
  "unparked": [{"group": 0, "numbers": [0, 2, 4, 8, 10]}],
  "notable": [{"why": ["busiest"], "group": 0, "number": 10, "...": "the full row, as in cores[]"}],
  "notable_omitted": 0,
  "summary": {"...": "as below"},
  "driver_attribution": null
}
```

- **`notable`**: at most 6 rows (8 until 2026-11-28), in this order, a row listed once with all its reasons:
  `busiest`; the next three by `total_pct` if at least 20% (`busy`); `max_dpc` and
  `max_interrupt` if above 0.5%; every `throttled` row (`perf_limit_pct` below 99.5);
  rows with a value PDH marked invalid while other rows have it (`invalid`). More than 6
  are counted in `notable_omitted`. This is the tool's defined shape, so it does not set
  `truncated`.
- **`by_class`**: one entry per efficiency class, performance cores first (`null` class if
  the topology was refused). **`unparked`**: the processors not parked at the end of the
  window, as numbers per group; `null` if parking is not known.
- Measured on the owner's PC at idle before the change: 8 563 characters (about 2 500
  tokens) for 24 rows. Target for the default: under 1 000 tokens (ROADMAP Phase 5).
  Measured 2026-11-28 under light load, 5 notable rows: 2 704 characters (about 790
  tokens). The worst case, built by `test_worst_case_size` (24 processors, none parked,
  all throttled, 6 notable rows of wide numbers, 18 omitted): 3 202 characters, about 936
  tokens (at 3.42 characters per token, the ratio of the measurement above). With 8 rows it
  would have been about 1 170, so the owner lowered the cap to 6.

`detail=full`:

```json
{
  "cores": [{"group": 0, "number": 0, "physical_core": 0, "efficiency_class": 1,
             "total_pct": 12.0, "user_pct": 8.0, "kernel_pct": 4.0, "dpc_pct": 0.31, "interrupt_pct": 0.12,
             "interrupts_per_s": 2100, "dpcs_per_s": 900, "c1_pct": 60.0, "c2_pct": 0.0, "c3_pct": 25.0,
             "perf_pct": 230.1, "utility_pct": 27.6, "parked": false,
             "perf_limit_pct": 100.0, "perf_limit_flags": 0}],
  "hybrid": true, "logical_count": 24, "physical_count": 16,
  "summary": {"busiest": {"group": 0, "number": 7, "pct": 99.2},
              "max_dpc": {"group": 0, "number": 2, "pct": 1.4},
              "max_interrupt": {"group": 0, "number": 0, "pct": 0.6},
              "idle_residency_pct": 85.0, "nominal_mhz": 2100,
              "total_pct": 9.1, "get_system_times_total_pct": 9.3},
  "driver_attribution": null
}
```

- The `cores` collector of Phase 2 (`--dump cores`, now 16 `\Processor Information(*)`
  counters, `core/cpu_cores.c`), served from a long-lived `cores` PDH slot opened before the
  window.
- `perf_limit_pct` (Phase 5) is `% Performance Limit`, whose help text on the owner's PC
  reads: "the performance the processor guarantees it can provide, as a percentage of the
  nominal performance ... limited by Windows power policy, or by the platform as a result
  of a power budget, overheating, or other hardware issues". 100 on every processor at idle
  (probe, 2026-11-28). `perf_limit_flags` is `Performance Limit Flags`, reported raw: its
  bits are not documented.
- A value PDH marks invalid on some processors only is `null` there, with one `degraded[]`
  entry per counter naming the processors and PDH's status (Issue #14), e.g. `PDH marked %
  Processor Time invalid on 1 of 24 processors: 0,7 PDH_CSTATUS_INVALID_DATA (...)`.
- Rows are logical processors, sorted by `group` then `number` (PDH's `"0,5"` instance as two
  integers, like `system_snapshot`'s `max_core_group` / `max_core_number`).
- `physical_core` and `efficiency_class` come from `GetLogicalProcessorInformationEx`
  (COLLECTOR_NOTES section 11): rows with the same `physical_core` are hyper-threads of one
  core; a higher `efficiency_class` is a performance core. `hybrid` is true when the classes
  differ. Both `null`, with a `degraded[]` entry, if Windows refuses.
- `kernel_pct` includes DPC and interrupt time. `perf_pct`: 100 = nominal frequency, above =
  turbo (was `freq_pct` in the Phase 0 draft; renamed to match `system_snapshot`).
  `utility_pct`: busy time scaled by frequency, Task Manager's utilisation. The nominal
  frequency (`Processor Frequency`, the same on every core) is `summary.nominal_mhz`.
- A counter the CPU does not have (often a C-state) is `null` on every row with one
  `degraded[]` entry naming the PDH status; `idle_residency_pct` (mean of C1 + C2 + C3) is then
  `null` too.
- `summary.total_pct` is PDH's `_Total`; `get_system_times_total_pct` the same window through
  `GetSystemTimes`: a cross-check (within about 3 points over 2 s or more, ORACLE.md).
- Rounding: percentages 1 decimal, `dpc_pct` and `interrupt_pct` 2, rates and `nominal_mhz`
  whole numbers.
- One busy thread is not one busy row: Windows moves it between processors, so a thread at
  100% can show as 80% on one row and 67% on another (seen 2026-11-28 with the spinner). The
  description points to `top_processes sort_by=core_peg` for the thread's process.
- `parked` is the processor's state at the end of the window, while the load covers the whole
  window, so a row can be busy and parked (seen 2026-11-28: 0,18 at 22.9% and parked;
  observed behaviour, the counter's type not yet checked).
- Per-core figures are noisy over short windows (CPU time moves in about 15.6 ms ticks;
  COLLECTOR_NOTES section 4); the default is 5 s and the description says so.
- `driver_attribution` stays `null`: naming the drivers needs a kernel trace, deferred (ROADMAP, 2026-12-03).
- If the counters cannot be read, `cores` is empty with a `degraded[]` entry, and the
  `GetSystemTimes` total is still given.

## 5. `gpu_activity` (Phase 4)

| Input | Default | Range |
|---|---|---|
| `window_seconds` | 2 | 1–10 |
| `top_n` | 8 | 1–20 |

```json
{
  "adapters": [{
    "name": "NVIDIA GeForce RTX 4060 Ti", "luid": "0x00000000_0x20B788AF", "pci_vendor": "0x10DE",
    "busiest_engine_pct": 29.1,
    "engines": [{"type": "VideoDecode", "pct": 29.1}, {"type": "3D", "pct": 16.7}, {"type": "Copy", "pct": 0.4}],
    "dedicated_used_bytes": 3936550912, "dedicated_total_bytes": 16889413632, "shared_used_bytes": 135852032,
    "vendor": {"source": "nvml", "temp_c": 45, "fan_pct": 0, "power_w": 31.2,
               "clock_core_mhz": 2535, "clock_mem_mhz": 9001}
  }],
  "processes": [{"pid": 44008, "name": "chrome.exe", "adapter_luid": "0x00000000_0x20B788AF",
                 "gpu_pct": 29.1, "engine": "VideoDecode", "dedicated_bytes": 500000000, "shared_bytes": 20000000}],
  "gpu_process_count": 3,
  "instance_counts": {"engine": 712, "process_memory": 112, "unparsed": 0}
}
```

Sources and measurements: COLLECTOR_NOTES section 10. Summing (design approved 2026-11-27,
`tools/gpu_summary.c`):

- An **engine** (adapter, physical adapter, engine number) is the sum of every process's
  instance of it over the window, at most 100 (a raw sum above 105 is named in `degraded[]`).
- `engines`: every engine type on the adapter, idle ones included, busiest first; a type's
  `pct` is its busiest engine (six `Copy` engines give one row). Types are the driver's exact
  strings (`Copy` and `Copy_1` differ).
- `busiest_engine_pct`: the busiest engine of any type, Task Manager's GPU % (its
  Utilization is the larger of 3D and Video Decode, checked 2026-11-28).
- A **process**'s `gpu_pct` is its own busiest engine on that adapter (several instances of
  one engine summed first), `engine` its type. Listed: `top_n` processes from 0.05%, busiest
  first (below that a row would read 0.0; seen live 2026-11-28); `gpu_process_count` is how
  many there were.
- **Implausible memory is left out:** a process's or adapter's memory figure above the
  adapter's own size (DXGI) is a counter fault, `null` with a `degraded[]` entry giving the
  value. Seen live 2026-11-28: one `NVIDIA Overlay.exe` at 3.45 TB dedicated on a 16 GB card,
  in two runs, while the adapter total was a plausible 4.1 GB. Names come from a process snapshot
  after the window (`null` if the process has gone); the counters carry only a pid, so a pid
  reused inside the window cannot be told apart.
- Software adapters (`DXGI_ADAPTER_FLAG_SOFTWARE`, the Microsoft Basic Render Driver) are
  left out, with their processes. A hardware adapter that DXGI lists but the counters do not
  name (or with the counters unavailable) still has a row, its figures `null`.
- `vendor`: one reading per adapter from its vendor library (NVML for NVIDIA, loaded only
  from the system directory; `core/gpu_vendor.h`). `null` when the adapter's vendor has no
  library here or the server runs with `--gpu-vendor off` (no `degraded[]` entry: nothing
  failed), or when the library did not open or matched no device (`degraded[]` says which).
  Each field it refuses is `null` with an entry naming the library's code, e.g.
  `adapters[0].vendor.fan_pct`: "nvml refused it: NOT_SUPPORTED (3)". A library that failed
  to open is tried again after 60 s, like a PDH set. `fan_pct` is the speed the card asks
  for, a percent of its maximum that may exceed 100, and 0 at idle on cards whose fans stop.
- Percentages are rounded to 1 decimal, `power_w` to 1, bytes and clocks are whole numbers.
- `truncated`: more than 16 adapters or 24 engine types on one adapter (server caps).
- The PDH set is opened before the window's first sample (first call about 190 ms of PDH
  open, measured; later calls reuse it), so a first call never measures its own setup.
- Later: clock-event (throttle) reasons from the vendor library (an Issue).

## 6. `disk_net_activity`

| Input | Default | Range |
|---|---|---|
| `window_seconds` | 3 | 1–10 |
| `top_n` | 8 | 1–20 (`processes`, `endpoints_by_process`) |
| `include_endpoints` | true | |
| `include_addresses` | false | adds IP addresses to `endpoints` |

```json
{
  "disks": [{"name": "1 C:", "latency_ms": 0.386, "read_latency_ms": 0.766, "write_latency_ms": 0.212,
             "queue": 0.577, "transfers_per_s": 1493.2, "read_bytes_per_s": 91224861,
             "write_bytes_per_s": 183610124, "busy_pct": 29.4}],
  "disk_total": {"read_bytes_per_s": 91224861, "write_bytes_per_s": 183640052, "transfers_per_s": 1498.2},
  "interfaces": [{"name": "Ethernet 3", "description": "Realtek Gaming 2.5GbE Family Controller #3",
                  "medium": "wired", "connected": true, "link_rx_bits_per_s": 100000000,
                  "link_tx_bits_per_s": 100000000, "rx_bytes_per_s": 9510580,
                  "tx_bytes_per_s": 313108, "utilization_pct": 76.1, "wifi": null},
                 {"name": "Wi-Fi 2", "description": "Intel(R) Wi-Fi 6E AX211 160MHz",
                  "medium": "wireless", "connected": true, "link_rx_bits_per_s": 576000000,
                  "link_tx_bits_per_s": 480000000, "rx_bytes_per_s": 1200, "tx_bytes_per_s": 900,
                  "utilization_pct": 0.0,
                  "wifi": {"state": "connected", "software_radio": "on", "hardware_radio": "on",
                           "signal_quality_pct": 88, "rssi_dbm": -49, "standard": "802.11ax",
                           "band": "6 GHz", "channel": 37, "frequency_mhz": 6135,
                           "channel_width_mhz": null}}],
  "other_interface_count": 47,
  "endpoint_totals": {"tcp": 225, "udp": 157, "listening": 73, "established": 125, "time_wait": 21,
                      "unowned": 21, "processes": 61,
                      "connected_by_remote_scope": {"loopback": 53, "private": 7, "link_local": 0,
                                                    "multicast": 0, "public": 92}},
  "endpoints_by_process": [{"pid": 17548, "name": "chrome.exe", "tcp": 57, "udp": 59,
                            "listening": 0, "established": 50, "remote_public": 45}],
  "endpoints": [{"pid": 17548, "name": "chrome.exe", "proto": "tcp", "state": "ESTABLISHED",
                 "remote_scope": "public", "port_role": "remote", "port": 443, "count": 13}],
  "endpoint_list_connections": 62,
  "processes": [{"pid": 17548, "name": "chrome.exe", "read_bytes_per_s": 120000,
                 "write_bytes_per_s": 76000000, "endpoint_count": 116}]
}
```

- **One window** (decision D9): the long-lived `disks` PDH set (`\PhysicalDisk(*)`, 8
  counters) is opened before the window starts. PDH, the process list and `GetIfTable2` are
  read at each end. The endpoint tables are read once, after the window. Nothing opens a
  process and nothing needs elevation (COLLECTOR_NOTES section 12). `window_ms_actual` is
  the process-snapshot window.
- **Disks**: one row per physical disk; `_Total` is not a row. `latency_ms` is
  `Avg. Disk sec/Transfer`: the mean time per I/O over the window, timed by the partition
  manager below the file system (`read_latency_ms` and `write_latency_ms` for reads and
  writes only). Checked in Phase 5 against an application timing its own I/Os
  (`tests/diskload`): ours sits 0.03-0.08 ms below it, 20 of 20 windows. **Task Manager's
  "Average response time" is not the same figure**: its definition is not documented, and
  at light load it read 2 to 4 times ours (0.2-0.4 ms against 0.05-0.13 ms; Phase 4: 3.0
  against 0.68 ms). Under a heavy copy the two agreed (ORACLE.md). `busy_pct` is `100 - % Idle
  Time`, clamped to 0–100: idle disks read slightly over 100% idle. `disk_total` holds only
  the summed rates, because Windows *averages* the percentages in `_Total`. A refused counter
  makes that field null on every disk, with a `degraded[]` entry such as `disks.queue`.
  When the set can't be opened, `disks` is `[]` and `disk_total` is null.
- **Processes**: the `top_n` by read + write bytes per second. These count file, network
  and device I/O together, as Windows reports them. `endpoint_count` is null without
  `include_endpoints`.
- **Interfaces**: physical ones only (`HardwareInterface && ConnectorPresent &&
  !FilterInterface`). Each filter driver on an adapter is its own row with the same byte
  counts, so adding up every row would count traffic several times. `other_interface_count`
  says how many rows were left out.
  - `medium`: `wired` (Ethernet, ifType 6), `wireless` (Wi-Fi, ifType 71) or `other`.
  - `link_rx_bits_per_s` and `link_tx_bits_per_s`: the receive and send link speeds. **null
    when `connected` is false**: Windows keeps the last speed after a Wi-Fi link drops (480
    Mbit/s with the radio off, COLLECTOR_NOTES 30). On Wi-Fi the two often differ and change
    from second to second; they equal what Windows' Wi-Fi rates show.
  - `utilization_pct`: the larger of receive rate over receive link speed and send rate over
    send link speed, in percent; null when the interface is not connected or a speed is 0.
    (Until schema_version 6 both directions were measured against the receive speed.)
  - `wifi`: null on a non-wireless row. On a wireless row, read after the window from four
    WLAN queries (radio state, link quality, signal strength, channel; COLLECTOR_NOTES 30),
    in 1-3 ms:
    - `state`: `connected`, `disconnected`, `radio_off` (either radio switch off and not
      connected), or Windows' other states (`associating`, `authenticating`, `discovering`,
      `disconnecting`, `ad_hoc_network_formed`, `not_ready`), else `unknown`. **Not connected
      is a normal state**: every value below is null and there is no `degraded[]` entry.
    - `software_radio` and `hardware_radio`: `on`, `off` or `unknown` (Windows answered
      unknown). null when Windows did not answer: then one `degraded[]` entry for both,
      "radio switches not read (Win32 error N); the adapter may be off".
    - `signal_quality_pct` (0-100, the figure Windows calls Signal) and `rssi_dbm`.
    - `standard`: `802.11a`, `b`, `g`, `n`, `ac`, `ax` or `be`; **null means the radio type
      is not recognised** (the number is in `--dump link`).
    - `band` (`2.4 GHz`, `5 GHz`, `6 GHz`), `channel`, `frequency_mhz` (the channel's centre)
      and `channel_width_mhz` (null when the driver does not give it, as the Intel AX211's
      does not).
    - When the link-quality query is refused or missing on a connected interface, `rssi_dbm`
      and `channel` come from the older queries, the rest is null, and a `degraded[]` entry
      for `interfaces.wifi` says why. When no Wi-Fi detail can be read (no `wlanapi.dll`, the
      WLAN service stopped, the adapter not listed by it), `wifi` is null with an
      `interfaces.wifi` entry.
    - **The network name (SSID) and the access point's address (BSSID) are never read**, so
      no answer, log or dump can carry them; the one query that gives them, and that Windows
      gates behind location consent, is never called (owner, 2026-12-04).
  - **`default_route`** (Phase 10, item 1, Issue #42; owner's A1 revised (a), A2, A3): on every
    row, null when the interface has no usable default route (or the routing table could not be
    read: one `degraded[]` entry for `interfaces.default_route`). Otherwise
    `{"ipv4": {"preferred", "tied", "metric"} | null, "ipv6": ...}`, a family null when the
    interface has no default route in it (no `degraded[]` entry: the owner's PC has no IPv6 one).
    - `metric`: route metric + interface metric, what Windows ranks default routes by (Learn,
      MIB_IPFORWARD_ROW2); `Get-NetRoute`'s RouteMetric + InterfaceMetric. Automatic interface
      metrics follow the link speed, so a degraded link can tie with or lose to a faster one
      (FINDINGS 2l).
    - `preferred`: the one interface Windows uses for new connections to the internet in that
      family. A single lowest metric decides it. **On a tie** (`tied` true on every route at the
      lowest metric), Windows itself is asked (`GetBestInterfaceEx` for a documentation address
      only a default route reaches: 192.0.2.1, 2001:db8::1), because Learn documents no tie rule
      for current Windows; the pick can change when a link reconnects. A failed lookup, or a pick
      outside the tied routes, leaves every tied route `preferred: false` with a `degraded[]`
      entry for `interfaces.default_route.ipv4.preferred` (or `ipv6`).
    - The lookup sends no packet: **measured** on the owner's PC with a packet capture, not stated
      by Learn (COLLECTOR_NOTES 32). It runs only on a tie. The probe address, a gateway and a
      source address never appear in any answer, log or dump.
    - Connections already open keep their route, and traffic to the local network can use either
      link.
    - **The answer is true at the time of the reading** (owner, 2026-12-04): the description and
      the schema's `metric` text say "Automatic metrics follow each link's speed, and Wi-Fi's speed
      changes from moment to moment, so which link is preferred can change between calls: say it
      is true at the time of the reading." On the owner's PC Wi-Fi's metric read 30, 35 and 40
      within 20 minutes and the preferred link changed with it (FINDINGS 2l).
  - **`default_route_elsewhere`** (data, beside `interfaces`): `{"ipv4": alias | null, "ipv6":
    ...}`: the alias (cleaned, as in Windows settings) of an interface that is not a listed row
    (a VPN, a virtual switch) when it holds the preferred default route; null for the whole field
    when the routing table could not be read.
  - **`speed_duplex`** (Phase 10, item 1; owner's B1): on wired rows (ifType 6), from the driver's
    registry settings only, never its device: `{"setting", "setting_mbps", "setting_duplex",
    "max_offered_mbps", "offered_unrecognised"}`.
    - `setting`: `auto` (auto-negotiation), `forced` (with `setting_mbps` and `setting_duplex`
      `half` / `full`), or `unrecognised` (outside Microsoft's table); null when no value is set.
    - `max_offered_mbps`: the fastest speed the installed driver offers to configure, decoded
      only by Learn's table (0-10, and values of 1 000 and above given directly in Mbit/s, such as
      2500); `offered_unrecognised` counts the rest, never guessed. What the driver claims, not a
      promise; another driver can offer a different list.
    - **A setting other than auto limits the link to that speed; with auto, a link below
      `max_offered_mbps` points to the cable, the port or the device at the other end** (the
      description says so). The owner's PC: `{"setting": "auto", "max_offered_mbps": 2500}` beside
      a 100 Mbit/s link (FINDINGS 2l).
    - null with no `degraded[]` entry on other rows and when the driver has no `*SpeedDuplex`;
      null **with** an entry for `interfaces.speed_duplex` when no device was found for the
      interface or the key could not be read (the call and its Win32 error).
    - Read unelevated on the owner's PC with nothing refused (COLLECTOR_NOTES 32).
  - **`driver`** (Phase 10 item 6a; owner's A1 and A3, 2026-12-04), on every listed row:
    `{"provider": "Realtek", "version": "10.80.20.407", "version_parts": [10, 80, 20, 407],
    "date": "2026-04-07", "installed_utc": "2026-08-22T14:36:34.233Z"}`, from the device's
    properties (`CM_Get_DevNode_PropertyW`: `DEVPKEY_Device_DriverProvider`, `DriverVersion`,
    `DriverDate`, `InstallDate`); the device is the Net-class device whose driver key's
    `NetCfgInstanceId` is the interface GUID. No device is opened, no WMI, no new right.
    - `provider` and `version` are the driver package's INF text, cleaned as untrusted text (64
      and 32 characters); a property that is absent is null.
    - `version_parts`: the four numbers of the INF DriverVer rule (each 0-65535), compared part by
      part; null when `version` is not exactly that.
    - `date`: the INF's DriverVer date. **Drivers built into Windows carry 2006-06-21 whatever
      their version** (12 of 15 network devices on the owner's PC): a convention, not their age.
    - `installed_utc`: when the driver was last installed or updated. Learn: it "changes for each
      successive update of the device driver", Windows Update included; so an unchanged
      `installed_utc` means the driver did not change. It answered FINDINGS 2n, which the event
      log could not (the install was older than the log's reach).
    - null with no `degraded[]` entry when no device names the interface; null **with** an entry
      for `interfaces.driver` when the device list, a driver key or one of the four properties
      was refused (the call or property, and the Win32 error). The first install date is not
      reported (owner: A2 not taken).
    - About 150 characters a row; 15 devices read in 5.7 ms, nothing refused unelevated
      (COLLECTOR_NOTES 34). The same properties exist on every device instance, so GPUs or disks
      could use the reader later.
- **Endpoints**: by default no address leaves the server, only each connection's
  `remote_scope` and port (DESIGN.md section 7, decided 2026-11-27). Addresses are never
  resolved to host names.
  - The scopes are: `loopback` (127/8, ::1); `private` (RFC 1918, 100.64/10, fc00::/7);
    `link_local` (169.254/16, fe80::/10); `multicast` (224/4, broadcast, ff00::/8); and
    `public` for everything else. IPv4-mapped IPv6 addresses are judged as IPv4.
  - `connected_by_remote_scope` counts TCP endpoints that are neither listening nor in
    TIME_WAIT.
  - Windows lists closed connections still in TIME_WAIT under pid 0. They are counted in the
    totals and in `unowned`, never as a process.
  - `endpoints` lists connected TCP endpoints (every state except LISTEN and TIME_WAIT)
    to other machines; loopback is left out.
  - **By default the list is merged** (owner's decision, 2026-11-28). Connections with the
    same pid, proto, state, port role and port, and `remote_scope` become one row with a
    `count`. State is part of the key, so a process's established and half-open
    connections stay on separate rows.
  - `port_role` is `local` when the local port is one the same process listens on (an
    inbound connection; `port` is that local port). Otherwise it is `remote` (outbound;
    `port` is the remote service port, such as 443).
  - **With `include_addresses`** there is one row per connection, each with `count` 1, plus
    `local` and `remote` (`a.b.c.d:port`, `[ipv6]:port`).
  - Rows are sorted by `count`, largest first, then by pid, port role, port and state, and
    cut at 50. More than 50 sets `truncated`. `endpoint_list_connections` is the number of
    connections the list covers, before merging and the cut. `name` is null for a process
    that exited after the window.
  - A table Windows refuses is a `degraded[]` entry on `endpoint_totals` ("counts are
    low"). If all four reads fail, the three endpoint fields are null.
- Measured cost on the owner's PC (COLLECTOR_NOTES 12): opening the PDH set once,
  179–204 ms; each later call, PDH 25 µs, `GetIfTable2` about 1.2 ms per read, and the
  endpoint tables 0.66 ms, plus the two process snapshots.

## 7. `recent_events`

| Input | Default | Range / values |
|---|---|---|
| `minutes_back` | 30 | 1–1440; 1–43200 (30 days) at `severity` `error` or `critical` (Phase 12a), or with `event_ids` or `messages_of` (below) |
| `severity` | `warning` | `critical`, `error`, `warning`, `info` (this level and worse) |
| `logs` | `["System","Application"]` | allow-list: `System`, `Application`, `Setup` (1–3, no repeats) |
| `providers` | none | up to 8 exact provider names (letters, digits, space `. _ / -`; case-insensitive) |
| `top_n` | 20 | 1–50 |

```json
{
  "groups": [{"log": "System", "provider": "Microsoft-Windows-WHEA-Logger", "event_id": 19,
              "level": "warning", "count": 14,
              "first_utc": "...", "last_utc": "...",
              "sample_message": "A corrected hardware error has occurred. ...",
              "sample_message_truncated": true}],
  "events_scanned": 212, "events_matched": 212, "group_count": 9
}
```

Events are grouped by log + provider + event id. `sample_message` is the most recent
message, at most 300 characters, cleaned; `null` when the provider's message text cannot be
loaded. The Security log is not readable through this tool. `window_ms_actual` is 0.

- **SIDs are masked, default-deny** (Phase 4, owner's decision; rules and the allow-list
  with its Microsoft source in COLLECTOR_NOTES section 5): well-known SIDs on a fixed list
  (`S-1-5-18`, `S-1-5-32-<alias>`, `S-1-1-0`, ...) are kept; `S-1-5-21-<a>-<b>-<c>-<RID>`
  becomes `S-1-5-21-*-<RID>`; any other SID with more than two sub-authorities becomes
  `S-1-<authority>-<first>-*` (Entra ID: `S-1-12-1-*`). Masking happens before the
  300-character cut, so a SID at the cut never shows its sub-authorities. `--dump events`
  masks the same way.
- **Device instance IDs are masked** (Phase 10, owner's decision 2026-12-04), after the SIDs and
  before the cut, in `sample_message`, `messages` and `--dump events`:
  `PCI\VEN_10DE&DEV_2803&SUBSYS_51731462&REV_A1\4&22A14BB8&0&0008` becomes
  `PCI\VEN_10DE&DEV_2803&SUBSYS_51731462&REV_A1\*`; `BTHLE\Dev_aabbccddeeff\8&...` becomes
  `BTHLE\Dev_*\*`.
  - The enumerator is one of a fixed list (PCI, USB, USBSTOR, HID, BTHENUM, BTHLE, BTHLEDEVICE,
    BTH, BTHHFENUM, SWD, DISPLAY, MONITOR, SCSI, ACPI, ACPI_HAL, HDAUDIO, INTELAUDIO, STORAGE,
    NVME, UMB, SD, SDBUS, USBPRINT, WSDPRINT, WPDBUSENUMROOT, SWMUXBUS, UEFI, VMBUS, COMPOSITEBUS,
    USB4, IDE, HTREE, TS_USB_HUB_ENUMERATOR) in any letter case, and ROOT in upper case only
    (`root\cimv2\...` is a WMI namespace).
  - It starts the text or follows whitespace (tab and line breaks included), `(`, `"`, `'`, `=`,
    `[`, `<`, `:` (with or without a space after it), or `\Enum\` (an ID inside a registry
    path). Anything else before it (a letter, `\`, `/`) means no match: file, NT, registry and
    UNC paths are left alone.
  - The instance part (to whitespace, `" ' , ; ) ] > <` or a further `\`; a closing full stop
    stays) is always `*`. In the device part a **standalone** run of exactly 12 hex digits, one
    not next to another hex digit and not inside braces, becomes `*` (the Bluetooth address);
    GUIDs in braces and `VEN_`/`DEV_` fields stay.
  - The survey that set the rule (the owner's 30 days of System, Application and Setup, 31 491
    messages): SWD 15, HID 11, ROOT 8 (and WMI's lower-case `root\cimv2`), PCI 4, HDAUDIO 2; no
    USB, USBSTOR or Bluetooth IDs, and no address in a middle part (every 12-hex run there was a
    GUID's last group in a file path). About 1 200 other `word\word\word` matches were file and
    registry paths, which the rule leaves alone. Fuzzed by `fuzz_instance_ids` (never longer,
    idempotent).
- **Direction marks around dates are removed** (Phase 12 item 4; the engineering team's
  decision 2026-12-05), before the masks, in `sample_message`, `messages` and `--dump events`.
  Windows puts U+200E LEFT-TO-RIGHT MARK around the parts of a date it formats into a message,
  which used to show as `?2026?-?11?-?29`. U+200E, U+200F and U+061C are removed where at least
  one neighbour is not a letter or digit; a mark between two letters or digits stays and shows
  as `?` (removing it would join a word: `sv?chost.exe`). Every other invisible character still
  shows as `?` (COLLECTOR_NOTES section 6). In the owner's 30 days: 4 717 marks in 853 messages,
  all at a word edge, all removed.
- **Account names and addresses are masked** (Phase 12 item 3; the engineering team's
  decisions 2026-12-05, build\p12-batch5.md), after the SIDs and instance IDs and before the cut,
  in `sample_message`, `messages` and `--dump events`. A mask never lengthens text, and masking
  twice changes nothing (`fuzz_privacy`). Rules in `core/eventlog_accounts.c` and
  `core/eventlog_addresses.c`:
  - A1 `<this PC's name>\<account>` becomes `<PC>\*` (the NetBIOS, DNS host or fully qualified
    name, any letter case, not inside a longer name or after `\`, `/`, `:`), and then A5 masks the
    name: `*\*`. Not inside a path (Phase 12a): the word glued to the name or the word before it
    holds no `\` or `/`, and no `\` or `/` follows the account, so `C:\Program Files\Microsoft
    Office\root\...` stays whole on a PC named OFFICE.
  - A2 `<domain>\<account>` after a label (`user`, `username`, `account`, `user name`,
    `account name`, then up to four of space, tab, `:`, `=`) becomes `<domain>\*`, except the
    well-known domains `NT AUTHORITY`, `NT SERVICE`, `NT VIRTUAL MACHINE`, `IIS APPPOOL`,
    `BUILTIN`, `Window Manager`, `Font Driver Host`, `APPLICATION PACKAGE AUTHORITY`. A label that
    is a folder name is not a label (Phase 12a item 2): right after `\`, or after a `/` that
    follows other text, so Chrome's `...\User Data\Crashpad` stays whole; `/user:` still is one.
  - A3 `\Users\<name>\` (or `/Users/<name>/`) becomes `\Users\*\`, also at the end of the text or
    a token and in the 8.3 short form (`ALICE~1`); `Public`, `Default`, `Default User` and
    `All Users` stay.
  - A4 a strict e-mail shape becomes `*@*`: a domain with a dot and a last part of 2-24 letters
    that is not a file extension (`icon@2x.png`, `npm@10.2.4`, `@types/node` and
    `Service@1a2b3c` stay).
  - B1 an IPv4 address becomes `*.*.*.*` only in an address context: a URL host, followed by
    `:<port>` or `/<prefix>`, after `->`, or after one of the words address, addr, ip, ipv4, peer,
    server, client, gateway, dns, host, remote, source, destination, src, dst. Loopback
    (127.0.0.0/8) and `0.0.0.0` stay. Every valid dotted quad without such a context in the
    survey was a version.
  - B2 an IPv6 address (with `::` or eight groups, a zone included) becomes `*`; brackets and a
    port stay; `::1`, `::`, clock times and hex dumps stay. B3 a hardware address (six two-digit
    hex groups, `:` or `-`) becomes `*`.
  - A5 (Phase 12a item 1, `core/eventlog_pcname.c`; `build\p12a-batch1.md`, `-batch2.md`): this
    PC's name, any form, any case, becomes `*` in a name position only, after A1-A4:
    `<PC>\<account>` (not in a path, as A1), `computer <PC>`, `(<PC>)`, `<PC>$` and `\\<PC>\`. So
    `to the user *\*`, `restart of computer * on behalf of user *\*`, `TrustedInstaller.exe (*)`,
    `WORKGROUP\*$`, `\\*\share`. `*\*` is always an account on this PC: A2 keeps every other
    domain. The fully qualified name is masked whole (`computer *`). Also after an option label,
    two or more letters then `:` or `=` (Phase 12a item 2): `runas /user:<PC>\alice` and
    `--account=<PC>\alice` read `/user:*\*` and `--account=*\*`; the label is not a path.
  - Not masked (accepted limits): this PC's name standing anywhere else (A5: 0 of 179 places on the
    owner's PC); a workgroup or domain name (`WORKGROUP\*$`); a one-level path after a space with
    no separator before it (`Microsoft Office\setup.exe` on a PC named OFFICE); host names (B4); an
    IPv4 address after `from` or `to` with no port (B1: the words precede versions too, as in
    "upgraded from 1.2.3.4 to 1.2.3.5").
  - The oracle (`--dump masks`, the owner's 30 days, 30 985 events, 30 655 messages formatted):
    1 066 messages change. A1 140 (DCOM 10016 126, User32 1074/1073 8, Search-ProfileNotify 6),
    A3 425 (Kernel-General 16 221, ESENT 160, Windows Error Reporting 22), B1 45 (Time-Service
    37 and 35); A2, A4, B2 and B3 none. No message grows. Of 461 valid four-part values, the 45
    masked are all Time-Service peers; 93 loopback and `0.0.0.0` stay, and 323 versions stay. The
    685 dotted values that cannot be addresses are all unchanged; their 108 distinct values are
    the tests' must-not-match fixture.
  - The A5 oracle (Phase 12a, `--dump masks days=30`, 30 233 events, 29 928 messages formatted):
    179 replacements in 160 messages, all of them, by place account 145 (DCOM 10016 131, User32
    1074 7, Search-ProfileNotify 6, User32 1073 1), computer 12, parentheses 11, `$` 11 (CertEnroll
    87), UNC 0; 0 left after masking; the 4 lookalikes (a 4-letter part of the name inside other
    words) unchanged; no message longer; A1 145, unchanged by the path guard. Pretending the PC was
    named OFFICE, DESKTOP, GAMING, HOME, SERVER, WINDOWS or LAPTOP, A5 masks nothing (M2b), where a
    whole-word rule would have hidden up to 8 504 product and path words (M2).
- Groups are ordered by severity (critical first), then count, then newest; cut to `top_n`.
  `group_count` is the number before the cut; the cut does not set `truncated`.
- A log that cannot be read is a `degraded[]` entry with its Win32 error; the other logs are
  still reported. A log that hit the 20 000-event read limit is a `degraded[]` entry
  ("counts are lower bounds") and sets `truncated`. Unreadable events are counted in a
  `degraded[]` entry. Since Phase 12a the read-limit reason also says how to read fewer: "To
  read fewer, narrow with logs or event_ids, or a shorter minutes_back (providers are compared
  after reading)". `providers` narrows the groups but not the reading: the reader counts every
  event at the level, then the grouper keeps the named providers.
- **Phase 12a item 4: 30 days at error or critical** (`build\p12a-batch5.md`, C6 and C7, the
  owner and the engineering team, 2026-12-06). `minutes_back` reaches 43 200 at `severity` `error`
  or `critical` without `event_ids`, with or without `logs` and `providers`; the level is in
  Windows' query, so Windows filters it, as it filters ids. `warning` and `info` keep 24 hours
  unless `event_ids` or `messages_of` is given, and past it are clamped and listed in `clamped[]`
  as before (`test_recent_events_rare`, both sides of the line). The ordering is unchanged
  (severity, count, newest). Rule 8 (`WP_RULE_EVENT_RARE`, in the description and the prompt) says
  how to see past the `top_n` cut:
  > "Groups are ordered by severity, then count: a device that failed twice in a month sorts below
  > errors that repeat daily. For a device or driver question, read 30 days (minutes_back 43200) at
  > severity error; when group_count is above the groups shown, raise top_n (up to 50) or narrow
  > with logs or providers."
  - On the owner's PC (survey M13, 2026-12-06): 412 events in 29 groups over 30 days at error, 159
    ms against 93 ms for 24 hours; the NVIDIA driver's `nvlddmkm` 153 (4 events) ranks 16th and the
    Ethernet adapter's `rt640x64` 2 (2 events) 20th, below DCOM 10010 ×143 and Application Error
    ×82. In 24 hours neither shows.
  - The read limit with far more errors (`test_recent_events_rare`, the fake reader stopping at the
    limit as `eventlog_win.c` does): the read stops at 20 000, `truncated` is set, the reason gives
    the advice, a group older than the 20 000th is not shown, and `event_ids` or one log at a time
    then finds it; `providers` alone does not (it is compared after reading).
- **Phase 10 item 6** (owner's B1 and C1-C3, 2026-12-04):

  | Input | Default | Range / values |
  |---|---|---|
  | `minutes_back` | 30 | 1–1440; **1–43200 (30 days) with `event_ids` or `messages_of`**; past it, clamped and in `clamped[]` |
  | `event_ids` | none | 1–8 numbers 0–65535, no repeats (identifiers: never clamped) |
  | `messages_of` | none | `{"log", "provider", "event_id"}`, all three; not with `providers` or `event_ids` (tool error); `logs` is not needed with it (since 0.14.1, below) |
  | `max_messages` | 5 | 1–30, with `messages_of`; **1–50 since Phase 12** (rows of a page) |

  - **`event_ids`** go into Windows' query, built from numbers only like the level and age
    (DESIGN.md section 7): Windows filters, so a 30-day query reads only the matching events.
    Ids are not unique to a provider (System's 19 is Windows Update's and Wininit's); add
    `providers` to narrow, which are compared after reading as before. `providers` alone stays
    at 24 hours: it would read every event (21 466 in 30 days of System on the owner's PC, over
    the 20 000 limit).
  - **`messages_of`** lists that group's own events in `messages`, newest first: `time_utc`,
    `level`, `message` (SIDs masked and cleaned as `sample_message`, cut at **1 000**
    characters; null when the provider's text cannot be loaded), `message_truncated`.
    `messages_total` counts every match in the period, `messages_shown` the listed; `groups` is
    `[]`. The list stops at `max_messages` or when its written size would pass **11 000
    characters**, so the answer stays within about 12 000, and always holds at least one. A cut
    by that budget sets `truncated`; a cut at `max_messages` does not. Worst case (1 000-character
    messages of quote marks, each written twice): 5 messages, 10 867 characters
    (`test_recent_events`). Without `messages_of` the three keys are null. `severity` still
    applies: informational events need `severity: info`.
    **`logs` beside `messages_of` (since 0.14.1; the design reviewer, 2026-12-15).**
    `logs` is not needed with `messages_of`. If it is given, the call is answered when `logs`
    includes the group's log, or when it is the schema's default (System and Application, in
    either order). Only the group's own log is read either way. Any other `logs` is refused
    ("invalid input logs: with messages_of, logs must include messages_of's log or be left
    out"). `providers` and `event_ids` beside `messages_of` are refused as before ("invalid
    input messages_of: it names its own provider and event_id; do not give providers or
    event_ids with it"). A `logs` that is wrong by itself (a name that is not a log, a repeat,
    not a list) is refused as it is without `messages_of`.
    Why: a client may send every input's default with every call. Seen on the test laptop on
    2026-12-14 (Claude desktop from Claude's own installer, 19.9903.1 as read on 2026-12-15): the app's window showed
    a call with three inputs, and the program's log line for it had seven, the four added ones
    in the order of the input schema and, where their values show, at the schema's defaults.
    0.14.0 refused `messages_of` beside any `logs`, so those calls failed, three of three. That
    `logs` held its default is inferred: the log line writes a list as `[..]`. The same
    version of Claude desktop from the Microsoft Store, on the owner's PC, sent no defaults
    (2026-12-15).
    One case cannot be told from a filled-in default and is answered: the default beside a
    `messages_of` for a Setup group. The answer is still exactly the group named.
    `schema_version` stays 7: this changes what the server accepts, not what it returns. The
    input schema keeps `logs`' default; only `messages_of`'s description changed. The test
    `all_defaults` sends every input's default to every tool, and the laptop's shape to this one.
  - **Since Phase 12 item 1, pages of folded rows** (below): the list above is one page, and its
    rows can hold several events each.
  - **`log_reach`** on every answer: per log read, `oldest_utc`, the oldest event it holds; null
    for an empty log (no entry) or one whose oldest event could not be read (an entry for
    `log_reach.<log>`, unless the log itself already failed). **An empty result means none in the
    period the log covers**: the description says to read `log_reach` first. On the owner's PC:
    System about 51 days (20 MB, full), Application 122, Setup 82.
- **Phase 12 item 1: pages of folded messages** (owner and engineering team, 2026-12-05;
  `build\p12-batch1.md`, `-batch2.md`; measured in M1 and M2; `schema_version` 7).

  | Input | Default | Range / values |
  |---|---|---|
  | `fold` | `true` | with `messages_of`: identical messages folded into one row; `false` lists each event |
  | `cursor` | none | with `messages_of`: the `next_cursor` of the previous page, unchanged (1–79 characters) |
  | `max_messages` | 5 | 1–50 rows a page |

  - **A page** is one unbroken stretch of the group, newest first. It ends at the first event that
    would need a row that does not fit (`max_messages`, or the 11 000-character budget for rows, so
    the answer stays within about 12 000), or after 5 000 events formatted (a page of slow-filling
    rows: 1 722 identical events on the owner's PC fill one row). Every page covers at least one
    event, and `next_cursor` always moves down, so following it ends.
  - **Rows:** `time_utc` (the row's newest event), `first_utc` (its oldest; present only when `count`
    is above 1), `count`, `level`, `message`, `message_truncated`. Identical means the same level and
    the same masked and cleaned text **before** the 1 000-character cut: two messages that differ
    only after the cut stay in separate rows (both `message_truncated`). Messages that could not be
    loaded (null) fold together.
  - **Counts:** `messages_total` every match in the period, counted on the first page and carried in
    the cursor; `messages_shown` the rows on this page; `messages_covered` the events those rows
    hold; `next_cursor` null at the end of the group. Without `messages_of` all five are null.
  - **`truncated`** is set only by the log's 20 000-event read limit; a page that ends with
    `next_cursor` is a page, as the `top_n` cut is the request.
  - **The cursor is opaque:** text the server made, to be passed back unchanged with the same
    `messages_of`. The server parses it strictly into numbers (the log, the event id, a hash of the
    provider name, the record number where the next page starts, the events seen so far, and that
    record's time) and only the record number reaches Windows' query, as `EventRecordID < n`. A tool
    error, never clamped (D12): a cursor that is not the server's shape, longer than 79 characters,
    without `messages_of`, or naming another log, event id or provider.
  - **The period bounds every page:** `minutes_back` (and its 30-day limit) applies to each call. A
    cursor below the period's start gives an empty last page with `next_cursor` null.
  - **A log cleared between pages:** record numbers start again, so the first event below the cursor's
    record is newer than that record was. The server notices it (more than 60 s newer), lists nothing,
    gives `next_cursor` null and a `degraded[]` entry on `cursor`: "the log was cleared after this
    cursor was given; read again without cursor".
  - **A log that wrapped between pages** (its oldest events overwritten): later pages end sooner, and
    `messages_total`, carried from the first page, may count events the pages no longer reach.
  - **Description:** "For a group of thousands of distinct messages, the counts and the newest page are
    the answer: follow next_cursor only as far as the question needs" (engineering team). On the
    owner's PC eight Hyper-V-VmSwitch groups hold 1 090-3 333 nearly distinct messages each (107 pages
    for the largest).
  - **Measured (M2, 2026-12-05, `--dump eventpage`):** every page of 10 runs (about 6 900 events)
    matched `Get-WinEvent`'s own record list, with no gap or overlap; records always fell and times
    never rose while they fell. Servicing 2 reads in 1 page folded (8 unfolded), WindowsUpdateClient 19
    in 1, Service Control Manager 7045 in 2, MsiInstaller 1033 in 3 either way. Formatting costs 54-107
    us an event; the slowest page took 151 ms. Worst case by the cap, estimated from these: about 0.87 s (a 20 000-event read
    and 5 000 formats).
  - **Size** (`test_recent_events`, 1 000 quote marks a row, every row folded twice so every row carries
    `count` and `first_utc`): 5 rows, 11 189 characters (was 10 867 with the unfolded list).
  - **Memory:** a page formats each event into a scratch arena emptied before the next one; only the
    kept rows' text stays in the call's memory.
  - **Driver questions** (Phase 11 item 0, 2026-12-04): the description says driver installs
    appear here only as far back as the log reaches, and points to `disk_net_activity`'s
    `driver.installed_utc` for a network adapter's current driver, which does not depend on the
    log. Phase 10's re-check answered a driver question from this tool alone (CLIENTS.md).
  - Cost on the owner's PC (System, 30 days, every level, `--dump events`, wall time with process
    start): the 8-id query of the oracle (19, 20, 43, 400, 410, 411, 20001, 20003) read 607
    events in **60-63 ms** (PowerShell's `Get-WinEvent`: 595 in 190 ms); every event, 21 466 in
    318-342 ms (47 ms CPU). Elevated and not: the same.

## 8. `startup_items` (Phase 5)

| Input | Default | Range |
|---|---|---|
| `include_disabled` | true | |
| `include_tasks` | false | adds scheduled tasks with a logon or boot trigger (about 0.3 s) |
| `include_arguments` | false | adds each command's arguments (they can hold passwords or tokens) |
| `top_n` | 50 | 1–100 |
| `entry` | none | only the entry whose `entry` is exactly this (1–128 characters) |
| `include_versions` | false | adds the five version fields to each shown entry (Phase 9) |

```json
{
  "items": [{"name": "steam", "entry": "Steam", "source": "run_user", "enabled": true, "changed_utc": null,
             "description": "Steam", "company": "Valve Corporation",
             "executable": "C:\\Program Files (x86)\\Steam\\steam.exe", "args_chars": 7,
             "running_count": 1, "running_private_ws_bytes": 52428800,
             "how_to_change": "Task Manager > Startup apps (or Settings > Apps > Startup): Disable."}],
  "item_count": 33, "enabled_count": 20,
  "count_by_source": {"run_user": 11, "runonce_user": 0, "run_machine": 5, "...": 0},
  "tasks_included": false
}
```

- Sources (COLLECTOR_NOTES 15): the Run and RunOnce keys (HKCU, HKLM 64- and 32-bit), the
  user and common Startup folders (`.lnk` targets read, never resolved), packaged apps'
  startup tasks, and with `include_tasks` scheduled tasks (Task Scheduler COM).
- `name` is Task Manager's name: the program's file name without its extension (packaged
  and task entries: their own name). `entry` is the registry value, file or task name.
- `enabled`: Run keys and folders from `StartupApproved` (undocumented; odd first byte =
  off; no entry = on); packaged tasks from `State` and `ShowNotification` (an observed rule,
  COLLECTOR_NOTES 15); tasks from their state. RunOnce entries are always listed as on.
  Checked against Task Manager, 2026-11-28: 19 / 19 Run and folder entries, 13 / 13
  packaged (ORACLE.md).
- `description` and `company` come from the program's version resource: self-reported.
  A leading `%ProgramFiles%` and the like is replaced by its known folder, never read from
  the server's environment.
- `running_count` matches processes by file name only; null for packaged and task entries
  without a program path. `executable` and `arguments` follow DESIGN.md section 7 (cut at
  260 and 200 characters; arguments only on request). `name`, `entry`, `executable`,
  `arguments` and `task_path` are masked (P1, section 3; Phase 12a): a profile folder reads
  `\Users\*\`, a SID in a task's name as in event text.
- `executable` is `null` when there is no program (Phase 6, Step 0; was `""`). Packaged entries
  and tasks without a program action have none by nature, with no note. A command that names
  no program is `null` with one `degraded[]` entry per reason, listing that item's
  `executable`, `running_count` and `running_private_ws_bytes`: the command is empty, names no
  program (only quotes or spaces, as in a Run value holding only `""`), or opens a quote it
  never closes. The reason never quotes the command. Such an entry starts nothing; its `name`
  is its `entry`. Seen on the owner's PC: `EPSDNMON`, an Epson leftover (checked with
  `reg query`, 2026-11-28). Unit tests: `test_startup` (`startup_check_command`),
  `slowpc_tools`.
- `entry` (owner's condition for rule 5, 2026-11-28) lets a model see one entry's command
  without the others': `entry=<entry> include_arguments=true`. The input is cleaned with the
  collector's rule for entry names (control and invisible characters become `?`, space runs
  collapse, at most 128 characters) and masked as `entry` is shown (P1, section 3; Phase 12a),
  then must equal an entry's shown `entry` byte for byte: another case or a prefix matches
  nothing, and an `entry` copied from an answer matches its item. Nothing matching is an empty
  `items`, not an error. When masking makes more than one entry read the same (two tasks that
  differ only in a SID, one name under two sources), every match is listed and `entry_note`
  says so: "N entries match this entry as shown (masked parts can hide a difference); all are
  listed". Absent otherwise (Phase 12a, C5; `test_privacy_tools`). `item_count` counts the matches; `enabled_count` and `count_by_source` still
  describe every entry. Not a string, empty, spaces only, or over 128 characters: a tool
  error.
- **Versions, with `include_versions` (Phase 9, item 4; owner's batch 4, `build\p9-batch4.md`).** Read in the front-end, for the entries shown only. Packaged entries and tasks without a program count as "no known program path". In this list each reason is one `degraded[]` entry naming `items.file_version` and the others, with how many of the entries shown it covers. Five fields from the
  program file's version information, all self-reported by its maker:
  `file_version` (FileVersion text, cut at 64 characters), `file_version_parts`
  (`[major, minor, build, revision]` from the binary VS_FIXEDFILEINFO, 16 bits each),
  `product_version` (text, 64), `product_version_parts`, `product_name` (text, 128). Quote the
  text when matching an advisory; compare with the numbers, part by part (5.54 is newer than
  5.9). A part over 65 535 wraps, so the numbers can differ from the text (EasyAntiCheat: text
  1.0.12317156.0, parts 1.0.61924.0).
  - Five nulls and **no** `degraded[]` entry: the file has no version information (a complete
    answer, like `package`).
  - Five nulls **with** an entry: no known program path; the program is not on a local fixed
    drive (a UNC path, a mapped network drive, removable media, a CD/DVD or RAM disk: the file
    is **never opened**); or the file could not be read (its Win32 error).
  - Size, measured on the owner's PC: about 212 characters (62 tokens) a row in
    `services_overview` (200 rows: 69 741 -> 112 157 characters); +5 188 characters for
    `startup_items`' 59 entries; at worst 410 characters a row (`test_versions_tools`).
  - Only files on local fixed drives are read (`GetDriveTypeW` on the path's root, before the
    file is touched), in the front-end and in the service; no code in the file runs
    (`test_file_version_win`). The exe's application manifest makes Windows report its own files'
    true numbers (COLLECTOR_NOTES 15).
- Not available: Task Manager's "Startup impact".
- Cost (owner's PC): Run keys, folders, packaged apps and version resources 20–80 ms; tasks
  281–336 ms more.

## 9. `services_overview` (Phase 5)

| Input | Default | Range / values |
|---|---|---|
| `filter` | `auto_other` | `auto_other`, `auto`, `running`, `all` |
| `window_seconds` | 2 | 1–10 |
| `top_n` | 40 | 1–200 |
| `include_arguments` | false | |
| `include_versions` | false | adds the five version fields to each shown service, Windows' own included (Phase 9) |

```json
{
  "filter": "auto_other",
  "services": [{"name": "Norton Antivirus", "display_name": "Norton Antivirus", "state": "running",
                "start_type": "auto", "trigger_start": false, "pid": 4524, "services_in_process": 1,
                "cpu_pct_total": 0.21, "private_ws_bytes": 182452224, "origin": "other",
                "company": "Gen Digital Inc.", "executable": "C:\\Program Files\\Norton\\Suite\\NortonSvc.exe",
                "args_chars": 0, "account": "LocalSystem"}],
  "matched_count": 29, "service_count": 314, "running_count": 153
}
```

- `auto_other`: start type auto (or delayed auto) or a trigger start, and a program outside
  the Windows folder. `auto` adds Windows' own; `running`; `all`.
- `origin`: `windows` when the program is under the Windows folder; `other` otherwise,
  which includes Microsoft products installed elsewhere (Office, Defender, WSL).
  `company` is self-reported. Authenticode is not checked (Phase 5 decision).
- `executable` and `arguments` are masked (P1, section 3; Phase 12a); `origin` and the versions
  use the path before masking. No service on the owner's PC runs from a profile folder.
- **Versions, with `include_versions` (Phase 9, item 4; owner's batch 4, `build\p9-batch4.md`).** Every shown service, Windows' own included (B4-2; `company` is unchanged: others only); read where the call runs (the service; the front-end with `include_arguments`), for the rows shown only. Each reason is one `degraded[]` entry naming `services.file_version` and the others, with how many of the services shown it covers. Five fields from the
  program file's version information, all self-reported by its maker:
  `file_version` (FileVersion text, cut at 64 characters), `file_version_parts`
  (`[major, minor, build, revision]` from the binary VS_FIXEDFILEINFO, 16 bits each),
  `product_version` (text, 64), `product_version_parts`, `product_name` (text, 128). Quote the
  text when matching an advisory; compare with the numbers, part by part (5.54 is newer than
  5.9). A part over 65 535 wraps, so the numbers can differ from the text (EasyAntiCheat: text
  1.0.12317156.0, parts 1.0.61924.0).
  - Five nulls and **no** `degraded[]` entry: the file has no version information (a complete
    answer, like `package`).
  - Five nulls **with** an entry: no known program path; the program is not on a local fixed
    drive (a UNC path, a mapped network drive, removable media, a CD/DVD or RAM disk: the file
    is **never opened**); or the file could not be read (its Win32 error).
  - Size, measured on the owner's PC: about 212 characters (62 tokens) a row in
    `services_overview` (200 rows: 69 741 -> 112 157 characters); +5 188 characters for
    `startup_items`' 59 entries; at worst 410 characters a row (`test_versions_tools`).
  - Only files on local fixed drives are read (`GetDriveTypeW` on the path's root, before the
    file is touched), in the front-end and in the service; no code in the file runs
    (`test_file_version_win`). The exe's application manifest makes Windows report its own files'
    true numbers (COLLECTOR_NOTES 15).
- `services_in_process` above 1: a shared process (svchost); its CPU and memory belong to
  all its services together.
- `account`: LocalSystem, LocalService, NetworkService, `service account` (`NT SERVICE\...`),
  `user account` (any other: a person's name is not shown), or "".
- Busiest first (CPU, then private working set, then name). A refused configuration is
  one `degraded[]` entry with the count and the elevation hint (1 service unelevated on the
  owner's PC).

## 10. `drive_health` (Phase 5)

No inputs.

```json
{
  "drives": [{"disk_number": 1, "vendor": "", "model": "MSI M450 1TB", "firmware": "EJFMC0.0",
              "identity_from": "device", "bus": "nvme", "media": "ssd", "removable": false, "volumes": ["C:"],
              "temperature_c": 63, "temperature_warning_c": 83, "temperature_critical_c": 85,
              "health": {"critical_warning": {"spare_low": false, "temperature": false, "reliability": false,
                                              "read_only": false, "backup_failed": false},
                         "available_spare_pct": 100, "spare_threshold_pct": 5, "percentage_used": 2,
                         "data_read_bytes": 35749757440000, "data_written_bytes": 21404695552000,
                         "power_on_hours": 9833, "unsafe_shutdowns": 17, "media_errors": 0,
                         "error_log_entries": 0},
              "predict_failure": null, "verdict": "ok"}],
  "drive_count": 4
}
```

- D13: disks are opened with no access; `FILE_ANY_ACCESS` IOCTLs only. So SATA SMART
  attributes are not read; SATA and SCSI disks give `predict_failure` only.
- `health` is the NVMe SMART / Health log (null otherwise). Data units are converted to
  bytes (× 512 000). `percentage_used` can pass 100.
- `verdict`: `failing` (a critical-warning flag or a predicted failure), `warning` (spare
  below its threshold, or percentage used ≥ 90), `ok`, `unknown` (no health reading).
- USB enclosures: `null` values with a `degraded[]` entry "the USB bridge does not pass ...
  requests through". Access denied: an entry with the elevation hint. A SATA disk that
  does not support failure prediction: `predict_failure` null, no entry.
- No serial number is read. Same answers unelevated and elevated on the owner's PC.
- `identity_from`: `device`, or `usb_bridge` for a USB disk, whose vendor, model and
  firmware are the enclosure's SCSI identity (the T7 Shield reads "PSSD T7 Shield",
  firmware "0", where smartctl reads the drive's "Samsung Portable SSD T7 Shield",
  FXI72P2Q). Added 2026-11-28 after the oracle run.

## 11. `wmi_activity` (Phase 5)

| Input | Default | Range |
|---|---|---|
| `minutes_back` | 60 | 1–1440 |
| `window_seconds` | 2 | 1–10 |
| `top_n` | 10 | 1–50 (`clients`) |

```json
{
  "hosts": [{"pid": 7384, "cpu_pct_of_one_core": 0.8, "private_ws_bytes": 9437184, "provider_loads": 60,
             "providers": ["StorageWMI (storagewmi.dll)", "ScheduledTaskProv (schedprov.dll)"]}],
  "hosts_cpu_pct_of_one_core": 0.8, "host_count": 3,
  "clients": [{"pid": 8264, "name": "Example.exe", "running": true, "failures": 347, "subscriptions": 0,
               "first_utc": "...", "newest_utc": "...", "newest_result": "0x80041003",
               "sample_operation": "Start IWbemServices::ExecQuery - ROOT\\Microsoft\\Windows\\Storage : select * from ...",
               "user": "user account"}],
  "client_count": 16, "minutes_back": 60, "events_scanned": 890,
  "events_by_id": {"5857": 107, "5858": 783, "5859": 0, "5860": 0, "5861": 0}
}
```

- `hosts`: every running `WmiPrvSE.exe`, its CPU over the window, and the providers it
  loaded since it started (event 5857). Hosts that have exited are not listed.
- `clients`: callers whose WMI calls failed (5858) or that hold event subscriptions
  (5859–5861), most active first. `name` only if the running process with that pid already
  existed at the client's first event; otherwise `null` and `running: false`.
- Partial attribution: successful calls are only in the Trace channel, off by default,
  which the server never enables (D7). Query literals become `'...'`; account names other
  than SYSTEM, LOCAL SERVICE and NETWORK SERVICE become `user account`. `sample_operation` is
  masked (P1, section 3; Phase 12a), cut at 200 characters on a whole character.
- Readable unelevated (the channel grants interactive users read access). 1 MB circular
  log: about 6–24 hours of history on the owner's PC.

## 12. `history` (Phase 6)

The last hour, from the service's sampler (design 8-9, decisions B1 and B2). **Service only**:
without the service, or with one of another build (D17), the call is a tool error that says
the service is needed. It stays listed in `tools/list`.

**The tool error's text** (Phase 14, 0.14.0; text only, `schema_version` stays 7) says what the
person can do and names no document and no path. One sentence per `server_info` `service.state`,
each ending with `(service state: <state>)`; for `absent`, three since 0.14.1, by what Windows'
service manager says of the service (`service.registered`, section 0):

| State | The message |
|---|---|
| `absent`, the service not registered, or Windows could not be asked | history needs the background service, which is not installed or not started on this PC. Run the winperf-mcp installer and choose "With the background service". The other tools work without it. |
| `absent`, registered and not running (0.14.1) | history needs the background service. It is installed and not running now. Windows starts it a few minutes after the PC starts: ask again in a few minutes. If it is still not running then, restart Windows; or run the winperf-mcp installer again and choose "With the background service", which starts it (Windows asks for an administrator's approval once). |
| `absent`, registered, and Windows reports it starting or running (0.14.1) | history needs the background service. It is installed, and Windows reports it starting or running, but it does not answer yet: ask again in a few minutes. |
| `refused` | history needs the background service. It is running on this PC but allows a different Windows account than this one. Run the winperf-mcp installer from the account that uses the AI app and choose "With the background service". |
| `version_mismatch` | history needs the background service. The one on this PC is a different build than this program, so it is not used. Run the newest winperf-mcp installer. If this message stays, this copy of the program did not come from the installer (for example, it is inside an AI app's bundle) and cannot use the service. |
| `wrong_session`, `unverified_owner` | history is not available: something on this PC answered in the background service's place and was not trusted, so nothing was sent to it. Run the --verify-install command shown on the installer's last screen and report what it says. |
| `broken` | history is not available: the background service answered in a way this program could not use. Run the winperf-mcp installer; if this stays, make a --diagnostics file and report it. |

Three more, without a state, when there is no ring to read:

| When | The message |
|---|---|
| the program was started with `--no-service` | history needs the background service, and this program was started with --no-service, so it is not used. Remove that option from the AI app's entry for winperf. |
| the program was started with `--bundle`, from an AI app's bundle (0.14.1) | history needs the background service, and this copy of winperf-mcp was installed in an AI app as a bundle, and a bundle never uses the service. The other tools work. For history, install winperf-mcp with its installer and choose "With the background service". |
| in the service, when its sampler did not start (its log says which of three causes; the `--diagnostics` file carries that line) | history is not available: the background service is running but could not start keeping measurements. The other tools work without it. Make a --diagnostics file and report it. |

The quoted choice is the installer's own label: one constant (`src/tools/service_words.h`), and
the test `installer_words` fails unless the installer's second choice begins with it.

| Input | Default | Range |
|---|---|---|
| `minutes_back` | 5 | 1-60 |
| `metric` | `cpu` | `cpu`, `io`, `memory`, `processes` |
| `buckets` | 10 | 1-20 |
| `top_n` | 3 | 1-5 (`cpu` and `io`) |
| `name` | none | `processes` only: one file name, e.g. `spinner.exe` (below) |
| `coalesce` | true | `processes` only (ignored otherwise): runs in place of their rows (below) |
| `max_rows` | 10 | 1-30, `processes` only: the newest rows listed in `events` (Phase 10, below) |
| `max_runs` | 5 | 1-8, `processes` only: the largest runs listed (Phase 10, below) |

```json
{
  "metric": "cpu", "minutes_back": 5, "bucket_width_seconds": 30.0, "sample_seconds": 1,
  "process_sample_seconds": 10, "oldest_utc": "...", "newest_utc": "...", "coverage_pct": 100.0,
  "buckets": [{"start_utc": "...", "end_utc": "...", "samples": 30, "process_samples": 3,
               "cpu_pct_total_avg": 9.25, "cpu_pct_total_max": 9.25, "cpu_kernel_pct_avg": 0.4,
               "top": [{"name": "spinner.exe", "pid": 35076, "cpu_pct_of_one_core_avg": 100.0,
                        "cpu_pct_of_one_core_max": 100.0, "samples_in_top": 3}]}],
  "gaps": [{"from_utc": "...", "to_utc": "...", "reason": "service_started"}],
  "brief_processes_note": "Process figures come from snapshots every 10 s: ...",
  "sampler_budget": {"predicted_pct_of_one_core": 0.0814, "over_budget": false}
}
```

- **Readings.** System CPU and memory every second; a process snapshot every
  `process_sample_seconds` (10 s, lengthened to 15, 20 or 30 s when the sampler's own cost
  would exceed 0.1 % of one core; `brief_processes_note` gives the longest interval in the
  period). The top lists come from the snapshots: a process's average in a bucket is over the
  snapshots in which it was among the top five (`samples_in_top`); below fifth place no figure
  is kept. The list is ordered by each process's total over the bucket (average x
  `samples_in_top`), so a process in two snapshots at 15 % comes after one in three at 11 %.
  `bucket_width_seconds` (`bucket_seconds` before schema 4) is each bucket's width, and a
  bucket's width is not a duration: in the spinner test, Claude desktop read a 60 s process
  spread over three 30 s buckets as "about a minute and a half". For when a process started or
  stopped, `metric=processes` gives the exact start and the two snapshots around the exit.
- **Gaps, never bogus rates.** A bucket with no readings has `samples: 0` and `null`
  figures, never zeros. `gaps` gives each period without rates and why: `sleep` (also a Fast
  Startup power-on, which arrives as suspend, clock change and resume: one gap),
  `late_ticks` (an interval over twice the nominal one, as a missed sleep would look),
  `clock_changed`, `service_started` (before this service process's first reading: a restart,
  or the delayed start about 2 minutes after boot), `wrapped` (older than the ring holds).
  Rates come from counters over QPC intervals and are never computed across a gap.
  - A clock change just before a sleep (measured 2026-12-03: a time-zone refresh 4 ms after the
    suspend notice; COLLECTOR_NOTES 27) has its own short `clock_changed` gap, and the sleep its
    `sleep` gap: a suspend notice's mark is taken only by the resume notice or a gap longer than
    2 s (v0.7.1, Issue #29; v0.7.0 labelled the short gap `sleep` and the sleep `clock_changed`).
  `coverage_pct` is the share of the period with readings that have rates.
- **Times.** Rows are kept on QPC, which counts through sleep and never jumps; order, rates,
  gaps and bucket contents are on QPC alone. Each UTC time is the wall clock of the nearest
  system reading at or before it, plus the QPC difference (at most about 1 s): what the clock
  read when the row was written (schema 5, owner 2026-12-03, C1; `core/hist_time.c`). A later
  clock correction no longer moves older times (v0.7.0 gave "query time minus age", and every
  earlier row moved by 4.5-4.86 s after a Fast Startup power-on), and they agree with ETW's exact
  times and the event log. Two consequences:
  - inside a `clock_changed` gap UTC can repeat: when the clock was set back, the gap's
    `to_utc` can be earlier than its `from_utc`;
  - a bucket across a correction can be a few seconds wider or narrower in UTC than
    `bucket_width_seconds`.
  `captured_at_utc` is the query time; `window_ms_actual` is 0 (no sampling window).
  - A period that reaches back before the boot keeps its asked length and bucket width; all of
    it before the service's first reading, boot included, is one `service_started` gap
    (measured after a restart: the first reading 2 min 30 s after boot).
- **`metric=memory`:** `available_bytes_min` and `_avg`, `commit_bytes_max`,
  `commit_limit_bytes` (from `GetPerformanceInfo`, COLLECTOR_NOTES 18), no top list.
- **`metric=processes`:** `events`, processes that started or exited between two snapshots:
  `name`, `pid`, `parent_pid`, `parent_name` (null if the parent was not in the same snapshot),
  `started_utc` (exact), `exited_after_utc` and `exited_before_utc` (the exit lies between the
  two; null while running), `seen_samples` (0 if it lived between two snapshots, so only the
  process-event session saw it; null if it started before the history). **The
  newest `max_rows`** (default 10 since Phase 10; 30 before) by latest start or exit, most recent
  first, within the 30 entries runs and rows share (below); `events_total` counts them all (those
  not in a run) and `events_shown` the listed ones; only a cut by the 30-entry cap sets
  `truncated` (Phase 10, H2: before, any cut did). Each bucket's `starts` and
  `exits` count every event, listed or not (owner's condition, 2026-11-29). A process that
  lived less than the snapshot interval is usually not seen at all from snapshots: absence is
  not evidence, unless the starts and exits came from the process-event session (below).
- **Runs** (schema 5, owner 2026-12-03, A1; `core/hist_query_events.c`). On this PC two loops
  start a process about every 2 s each (FINDINGS 2g): `name=cuepkg.exe` returned 30
  near-identical rows, about 2 570 tokens, and the unnamed newest 30 covered 11 seconds. With
  `coalesce` (the default), three or more processes in the period with the same name and the
  same parent name, each with an exact start and exit from the process-event session and a life
  of at most 10 s, are one entry in `runs`, and **their individual rows are not in `events`**.
  Snapshot times are never merged (a process with either half from snapshots stays a row).
  ```json
  {"name": "cuepkg.exe", "parent_name": "iCUEUpdateService.exe", "parent_pid": 13084,
   "parent_pids": 1, "count": 139, "first_started_utc": "...", "last_started_utc": "...",
   "every_s_median": 2.15, "lifetime_ms_min": 219, "lifetime_ms_median": 226,
   "lifetime_ms_max": 330, "exit_codes": [{"code": 0, "count": 139}], "exit_codes_more": 0,
   "exits_nonzero": 0}
  ```
  - `parent_pid` is null when the members had different parents (`parent_pids` counts them:
    `conhost.exe` under a new `docker.exe` each time). `parent_name` is null when unnamed.
  - `exit_codes`: the three most common, most common first (equal counts: the smaller code
    first); `exit_codes_more` counts the members with any other code, so the listed counts plus
    it equal `count`; `exits_nonzero` counts the members whose code is not 0 (engineering,
    2026-12-03: five `cmd /c exit 41..45` in one burst are a run with codes 41-43 listed,
    `exit_codes_more` 2 and `exits_nonzero` 5).
  - A burst is a run like a loop (engineering, 2026-12-03): no condition on how the starts are
    spread in time, so a build's compiler processes stay one entry each.
  - `every_s_median`: the median time from one start to the next; lifetimes in milliseconds.
  - Ordered by `count`, largest first; at most `max_runs` shown (default 5 since Phase 10; 8
    before, and the input's maximum). `runs_total`, `runs_shown`, `runs_omitted` and
    `runs_omitted_processes` (the processes in the runs not shown), so nothing disappears
    silently; since Phase 10 runs left out at the caller's limit do not set `truncated` (H2).
  - `events` and `runs` together hold at most 30 entries: `events` keeps the newest
    `max_rows`, and at most 30 - `runs_shown`. `events_total` counts the processes not in a run.
  - **To see the rows inside a run:** `coalesce: false` (every process listed, as in schema 4),
    usually with `name`. `coalesce` is echoed in the answer.
  - Not changed: the buckets' `starts` and `exits` count every process, in a run or not.
- **List sizes** (Phase 10, item 3, Issue #38; owner's H1 (a), H2 and H3, 2026-12-04). By default
  the newest **10 rows** and the largest **5 runs** (before Phase 10: 30 entries, at most 8 of them
  runs), the same whether or not `name` or `coalesce: false` is given; `max_rows` (up to 30) and
  `max_runs` (up to 8) ask for more. Rows and runs together stay at most 30 entries, so the worst
  case is unchanged (6 029 tokens, below).
  - **`truncated` only for a server cut** (H2): the 30 entries runs and rows share (rows left out
    below `max_rows` because runs took the room) and the gap list. A cut at `max_rows` or
    `max_runs`, default or given, is what was asked for: `events_total` / `events_shown` and
    `runs_total` / `runs_omitted` / `runs_omitted_processes` say what was left out. (Before, almost
    every default answer on the owner's PC was `truncated`.)
  - The description says "By default the newest 10 rows and the largest 5 runs; events_total and
    runs_total count them all; pass max_rows (up to 30) and max_runs (up to 8) for more, or name
    for one program." (`WP_HISTORY_DEFAULT_LISTS`, checked by `test_prompts`).
  - **Measured on the owner's PC**, the default `metric=processes` call through the service
    (`call_tool.mjs`; a row about 280 characters, a run about 360):

    | When | Before (v0.10.0 work, 30 entries) | After (10 rows, 5 runs) |
    |---|---|---|
    | idle, three answers a minute apart | 12 122, 12 378, 12 343 characters (about 3 540-3 620 tokens): 8 of 11 runs, 21-22 rows, `truncated` | 7 873, 7 964, 8 023 characters (about 2 300-2 350 tokens): 5 of 8-9 runs, 10 of 25-35 rows, not `truncated` |
    | during a debug build | 11 977, 12 185 characters (about 3 500-3 560 tokens): 8 of 21 runs, 22 rows, `truncated` | 7 879, 7 877 characters (about 2 300 tokens): 5 of 22 runs (`cl.exe` 226 first), 10 of 29-32 rows, not `truncated` |

    About 35 % smaller (measured 2026-12-04, 16:45-16:55 and 17:03-17:08 UTC; `build\p10\hist-*.json`).
- **`name`** (Phase 7, owner 2026-12-03): lists only the processes with that file name, so the
  newest 30 are that name's; `events_total`, `events_shown` and `truncated` then count the
  matches, and the buckets still count every process. Added after a client re-check: on the
  owner's PC `docker.exe`, `cuepkg.exe`, `conhost.exe` and `crashpad_handler.exe` started and
  exited about every 2 s, and filled the newest 30 within a minute (FINDINGS 2g).
  - The rules (D12: checked, never clamped; `core/hist_name.c`): 1-255 characters of valid
    UTF-8; no control characters; none of `\ / : * ? " < > |`, so no wildcards and no paths;
    not ending in a space or a dot. Anything else, or `name` with another metric, is a tool
    error that names the rule broken (the input is not echoed in it).
  - The match is exact apart from case, and case is folded for A-Z only: other letters must
    match exactly (the ring keeps UTF-8 names and the program has no Unicode case table).
  - The ring keeps names cut at 47 bytes, so a longer name matches its stored, cut form.
  - `name_filter` echoes it: `name` (the form matched on), `cut` (true if the input was
    longer), `note` (set when nothing matched; zero matches is an answer, not an error).
    Null without `name`. The tool log shows the input cleaned, like every argument.
- **`metric=processes`, process events (Phase 7, schema 4; DESIGN D20; owner 2026-12-02, P1-P3).**
  When the service's process-event session runs, starts and exits come from it, exact, and
  only `metric=processes` carries the block that says how far they can be trusted:

  ```json
  "process_events": {"source": "etw", "complete_through_utc": "...", "complete_through_reason": null,
                     "last_cross_check_utc": "...", "oldest_event_utc": "...",
                     "late_events_since_start": 0, "events_lost_at_least": 0,
                     "periods": [], "periods_more": false}
  ```

  - `source`: `etw` (the session throughout the period), `snapshots` (snapshots only), or
    `mixed`; `periods` lists the times the session was not the complete source, oldest first,
    the newest 8 (`periods_more` if there were more): `from_utc`, `to_utc` (null while open),
    `kind` (`disabled` switched off, `failed` could not run, `loss` events were lost),
    `causes`, `win_error`, `lost_at_least`, `unread`.
  - `causes` (loss only; otherwise `[]`): `notice` ETW's own lost-event or lost-buffer notice;
    `queue` this program's event queue was full; `unread` an event version this build does not
    read (`unread` names it, e.g. "start (id 1) version 5: not read"); `malformed` an event whose
    bytes did not fit its layout; `counter` the session's own lost-event counters rose;
    `cross_check` a snapshot found a start the session had not delivered.
  - After a Fast Startup power-on (or a hibernate), a `loss` period of about a minute with
    `cross_check` and `counts_exact` false in its buckets is expected and conservative: the
    first snapshot after the wake can run before ETW delivers the events it held through the
    shutdown. Measured 2026-12-03: 75 s, 6 starts, delivered 0.12 s after that snapshot; the
    session lost nothing (COLLECTOR_NOTES 27).
  - **The period ends at `complete_through_utc` while it is given** (schema 5, owner 2026-12-03,
    B1): `minutes_back` then ends about 5 s before now, every bucket can have `counts_exact`
    true (in schema 4 the newest bucket ended at now, past `complete_through_utc`, so it never
    could), and `after_complete_through: {starts, exits}` counts the starts and exits since; those
    processes are still listed. While it is null, the period ends at now and
    `after_complete_through` is null. `metric=cpu`, `io` and `memory` always end at now.
  - `complete_through_utc`: every start and exit up to it is in the answer, now minus 5 s,
    given only while the session is live (the session query answered within 15 s, its consumer
    thread was seen inside `ProcessTrace` within 15 s, and the last snapshot cross-check passed
    within one process interval plus 5 s); otherwise null, and `complete_through_reason` says
    why. Between cross-checks, completeness rests on the session's own checks: at a 30 s
    process interval a silent stall can go unnoticed for up to 35 s. `last_cross_check_utc` is
    the last passing one.
  - `oldest_event_utc`: how far back the events reach. One row per process, 16 384 rows: about
    2 hours at idle, about 3 minutes during a heavy build (COLLECTOR_NOTES 23), so under heavy
    churn earlier starts and exits are not in the answer. Not the top-level `oldest_utc`, which
    is about the system readings.
  - `late_events_since_start` (since the service started, not for the period): events ETW
    delivered more than 5 s after they happened. An event whose delay spans a sleep or
    hibernate is not counted here (it says nothing about the 5 s margin); the service log
    counts those apart ("delivered across a sleep"). `events_lost_at_least`: the period's losses.
  - Each bucket has `counts_exact`: true when no period overlaps it, it ends no later than
    `complete_through_utc` (with that null, `last_cross_check_utc`), and it lies after the
    service started and within the events' reach.
  - Each listed process has `start_source` and `exit_source` (`etw` or `snapshots`; null for a
    half the history does not hold) and exactly one exit form when it exited: from the session,
    `exited_utc` (exact) and `exit_code`; from snapshots, `exited_after_utc` and
    `exited_before_utc`. The other form is null, so every listed process has the same keys; a
    process still running has neither.
  - **Exit-only rows** (Phase 10 item 5, Issue #39; owner's E1-E4, 2026-12-04). A process whose
    start the history does not hold (it was running before the service started) is written from
    the session's stop event, which names it by the kernel's short image name, at most 14
    characters (`smartscreen.exe` arrives as `smartscreen.ex`). The service looks it up in the last
    process snapshot by pid and create time and, when found, takes the full name, `parent_pid`
    and `parent_name` from there. When not found (no snapshot yet after the service started, or a
    start lost), the short name stays: a 14-character one carries **`name_cut: true`**. That key
    is present only when true, the one exception to "the same keys in every row" (owner's E2: the
    worst case was 6 029 tokens against 6 100); absent means the name is complete. `name` matches
    a `name_cut` row when its 14 characters equal the first 14 of the asked name (A-Z folded): a
    possible match, not a certain one; a process whose start row gives its full name is matched on
    that. **`parent_pid` is null** when the parent is not known (was 0, the System Idle Process's
    pid; a defect fix, no `schema_version` change, E4).
- **Size** (`tests/test_history_tool.c`, tokens at 3.42 characters each, the limit a little
  above the measurement):

  | Call | Measured | Limit |
  |---|---|---|
  | default, every list full, usual names | about 1 900 tokens | 2 000 |
  | 20 buckets, `top_n` 5, names at the 47-byte cap | about 5 865 | 6 100 |
  | `metric=processes`, 30 events, names at the cap, 8 full periods (schema 4) | 5 659 (19 353 characters; 19 334 before `name_filter`) | 5 900 |
  | the same with `name` set, all 60 with one name at the cap (2026-12-03) | 5 681 (19 430 characters) | 5 900 |
  | schema 5: `metric=processes`, 30 of 60 rows, no runs, as above | 5 697 (19 483 characters) | 6 100 |
  | schema 5: 8 of 10 runs and 22 of 60 rows, every name and parent at the cap, the largest pids and exit codes, 1 600 members a run, 8 full periods | 5 980 (20 450 characters) | 6 100 |
  | the same with `exits_nonzero` (2026-12-03) | **6 029** (20 618 characters) | 6 100 |
  | the same with every listed row an exit-only row with `name_cut` (Phase 10 item 5) | 5 449 (18 637 characters) | 6 100 |

  A `name_cut` row's name is 14 characters and its parent unknown (null), so it cannot also carry
  the longest names: the key (16 characters) never lands on a row at the 47-byte cap. Were it
  forced onto all 22 rows of the 6 029-token case, that would be about 6 132, over the limit;
  that combination cannot occur.

  The `metric=processes` figure was measured 2026-12-02 (schema 3: about 3 805, limit 4 000),
  with every listed process carrying a snapshot start and exit, the unused exit form as nulls
  (omitting it would save 1 050 characters), 8 loss periods seen every way with both unread
  versions, and the session not live; the limit is that figure rounded up by about 4 % (owner,
  P3-6).

  The limit for `metric=processes` is 6 100 since schema 5 (owner, 2026-12-03, A1), the same as
  `metric=cpu`'s. The rows before schema 5 are kept for comparison.

  The last rows use the longest names the ring keeps and the largest arguments, so no input
  gives more. The description tells callers that the default suits most questions.
- `sampler_budget`: the sampler's predicted cost (null in its first 30 minutes) and
  `over_budget` (at 30 s and still over 0.1 %).

## 13. `find_processes` (Phase 10, item 2)

Every process running now with one file name, newest first, from one process snapshot (Issue
#37; owner's C1 (b), C2 and (a), 2026-12-04). Made because clients could not find the pid of an
idle process by name: `top_processes` ranks the busiest only (CLIENTS.md, Phase 9).

| Input | Default | Range |
|---|---|---|
| `name` | required | one file name with its extension, e.g. `cmd.exe` |

```json
{
  "name_filter": {"name": "cmd.exe", "cut": false, "note": null},
  "matches": 3, "rows_shown": 3,
  "processes": [{"pid": 32568, "name": "cmd.exe", "parent_pid": 40340, "parent_name": "explorer.exe",
                 "started_utc": "...", "session": 2, "services": [], "services_more": 0,
                 "private_ws_bytes": 4501504, "is_foreground": true, "is_self": false}]
}
```

- **The name** is checked exactly like `history`'s (`core/hist_name.h`, D12: 1-255 characters of
  valid UTF-8, no control characters, none of `\ / : * ? " < > |`, not ending in a space or a
  dot; a tool error names the rule, never the input). Matched exactly apart from A-Z case;
  **never loosely**: `cmd` does not find `cmd.exe` (owner). A name longer than Windows keeps a
  process name (127 bytes) matches its cut form, and `name_filter.cut` says so.
- **No match is an answer**: `matches` 0 and `name_filter.note` "no running process has this
  name", with "; process names include the extension, for example cmd.exe" when the name has
  no `.` (owner).
- **Rows**, newest first: `parent_pid` as Windows recorded it; `parent_name` null when the parent
  has exited or its pid now belongs to a newer process (the `parent_chain` rule); `services` at
  most 8, each cut at 64 characters, `services_more` the rest; `is_foreground` null with a
  `degraded[]` entry when the foreground window could not be read. The System Idle Process is
  never a match. No CPU figures: there is no window (`top_processes` for "which one is busy",
  `process_detail include_command_line` for "what is it running").
- **Cut two ways, both counted** (owner, 2026-12-04): at most **40 rows**, and rows stop being
  added once the answer would pass **20 000 characters** (about 5 850 tokens), but the first
  row is always given. `matches` counts every process with the name, `rows_shown` the rows
  given; fewer rows than matches sets `truncated`.
- **Size**, held by `test_find_processes`: the description at most 410 characters (403, about 118
  tokens); every text at its limit 19 555 characters (about 5 700 tokens, 28 of 41 rows, the
  budget applying; 62 176 without it). On the owner's PC 40 `svchost.exe` rows are about 8 000.
- One snapshot (`window_ms_actual` 0), no process opened, so the same elevated or not; through the
  service like the other snapshot tools. Processes that already exited are a `history
  metric=processes` question; `top_processes`, `process_detail` and `history` each say "To find a
  running process's pid by its file name, use find_processes."

## 14. `network_latency` (Phase 11, item 1; DESIGN D21)

The one tool that sends traffic: a few ICMP echo requests (ping) from each interface with an IPv4
default route, over that interface's own link, to its default gateway and to at most one public
address the owner configured. It tells a weak local link (Wi-Fi signal, cable, the router) from
a problem beyond the router (the provider). Owner's decisions: build\p11-batch2.md.

**Off unless enabled.** Absent from `tools/list`, and answered `-32602` "Unknown tool:
network_latency" like any unknown name, unless the front-end was started with `--enable-ping`
(the client's server configuration; BUILDING.md). `server_info.active_tests` says which.

| Option (front-end only) | Meaning |
|---|---|
| `--enable-ping` | List the tool. Without `--ping-public` it tests gateways only |
| `--ping-public IPV4` | The public target: one IPv4 host, as a literal. No default. Names are refused and never looked up; so are 0.0.0.0/8, 127.0.0.0/8, and 224.0.0.0/4 and above (multicast, reserved, 255.255.255.255). Private addresses are allowed |

Either option with `--service`, `--install-service`, `--process-events`, `--dump` or
`--etw-access`, a bad address, or `--ping-public` without `--enable-ping`: exit 2 before
anything runs, one line on stderr.

**The public address is the owner's choice.** No operator of a public resolver offers ICMP echo
as a service, and none of the pages below mentions ICMP or ping, so this project names no
default. These are examples the owner can weigh, not a recommended list (read 2026-12-04):

| Operator, address | Terms | Relevant passage |
|---|---|---|
| Cloudflare, 1.1.1.1 | https://www.cloudflare.com/website-terms/ (effective 2025-08-01; it names the 1.1.1.1 Public DNS Resolver among the services it covers) | Section 7: no use that could "overburden, disrupt or impair any Cloudflare servers or APIs" |
| Google, 8.8.8.8 | https://developers.google.com/speed/public-dns/terms (last modified 2020-06-24), which binds users to https://developers.google.com/terms (last modified 2021-11-09) | 4(a)(4): "Interfere with or disrupt the APIs or the servers or networks providing the APIs" |
| Quad9, 9.9.9.9 | https://quad9.net/service/ (undated) | "There is no sign-up, account, or contract to use the service." |

| Input | Default | Range |
|---|---|---|
| `count` | 4 | 1-5 requests per interface and target, clamped |
| `interface` | every interface with an IPv4 default route, at most 4 | an alias, A-Z case-insensitive; one without an IPv4 default route is a tool error that lists those with one |

```json
{
  "family": "ipv4", "public_target": "configured", "same_gateway": true,
  "interfaces": [
    {"alias": "Ethernet 3", "medium": "wired", "link_mbps": 100, "preferred": true, "tied": true,
     "targets": [
       {"target": "gateway", "status": "ok", "sent": 4, "received": 4, "loss_pct": 0,
        "min_ms": 0, "median_ms": 0, "max_ms": 0, "no_reply": {}},
       {"target": "public", "status": "partial_loss", "sent": 4, "received": 3, "loss_pct": 25,
        "min_ms": 11, "median_ms": 11, "max_ms": 12, "no_reply": {"timed_out": 1}}]}],
  "interfaces_not_tested": 0, "request_timeout_ms": 1000, "interval_ms": 200,
  "deadline_reached": false, "not_sent": 0
}
```

- **Sending.** Each request is sent from the interface's own address (`GetBestRoute2` with the
  interface's LUID; a lookup that sends nothing), so it leaves through that interface; requests
  that let Windows choose are never sent: on tied routes they cannot be credited to an
  interface (COLLECTOR_NOTES 35). Round-robin, one request to each interface and target per
  round, 200 ms between rounds, a 1 000 ms timeout per request (Windows waits at least about
  500 ms however short it is set). 32 bytes of data, as `ping.exe`.
- **The 10 s deadline.** No request starts that could end after it (its timeout plus 50 ms);
  `deadline_reached` and `not_sent` say when it cut. Round 0 always fits (4 interfaces x 2
  targets x 1.05 s), so every series that could be sent has at least one request.
  `window_ms_actual` is the time from the first request to the last.
- **`status`**: `ok` only when every request was answered (owner); `partial_loss` when some were
  lost; `no_reply` when none came back; `no_gateway` (the interface's default route has no
  gateway; its public target still runs); `no_route` (no source for this interface: the reason in
  `degraded[]`, never the address). A reply that is an ICMP error (for example
  `dest_host_unreachable`) or that comes from another address counts as lost: `no_reply` counts
  the lost by reason (`timed_out`, the other ICMP status names, `other_address`, `call_failed`).
- **Times** are Windows' RoundTripTime, whole milliseconds, as `ping.exe` shows: 0 means under 1 ms.
  `loss_pct` and the times are null when nothing was sent; the times are null when nothing came back.
- **A small count** (owner): with 4 requests loss shows in steps of 25 %, so a loss rate of a few
  percent usually reads as clean; the description says to repeat the call before ruling loss out.
- **No interface with an IPv4 default route** is an answer, not an error: `interfaces` empty and a
  `degraded[]` reason (owner). The ICMP handle not opening is a tool error ("nothing was sent").
- **Never an address**: interfaces by alias, targets by role. `same_gateway` compares the gateways
  inside the server. The server never logs its own arguments; the configured address is visible
  only in the server's own command line, through `process_detail` with `include_command_line`
  (opt-in; a known and accepted case, owner 2026-12-04).
- **Front-end only**: `via_service` is always false; the proxy answers it itself whether or not the
  service runs, and the service refuses it if asked (`svc_policy.c`; DESIGN D21).
- **Measured** (COLLECTOR_NOTES 35): on the owner's PC 16 requests took 728 ms and the answer was
  **1 099 characters** (about 320 tokens); worst case **3 280** (about 960). Minimums and medians
  within 1 ms of `ping -S`.

## Prompt: `diagnose_slow_pc` and the server instructions (Phase 5)

Wording approved by the owner on 2026-11-28 (Phase 5 design, decision 7, with four
changes), then six rules added from the scenario (FINDINGS.md section 4; placement approved
the same day), and a seventh in Phase 9 (2026-12-04). The texts live in `src/tools/playbook.c`, the rules in
`src/tools/playbook.h`; `tests/test_prompts.c` checks that the instructions and the prompt
both carry every reading and answering rule, that the prompt routes every symptom below,
that it names every registered tool, that each rule is where the table says and nowhere
else in the instructions, and that the instructions stay within 2 048 bytes (1 832 now).

| Rule (FINDINGS.md 4) | Prompt | Instructions | Tool descriptions |
|---|---|---|---|
| 1 Check the parent chain and company before calling programs duplicates | yes | no | `top_processes`, `process_detail` |
| 2 Commit or Memory Compression alone is not memory pressure | yes | yes (folded into the memory line) | |
| 3 Give the number of events in the window; a count in an event's text is its own | yes | no | `recent_events` |
| 4 A security warning needs evidence of its own | yes | yes | |
| 5 A busy process matching a startup entry: call `startup_items` again for that entry with `include_arguments` | yes | no | `startup_items` and its `include_arguments` input |
| 6 An event explains a slowdown only if its time matches; give the time and ask | yes | no | `recent_events` |
| 7 (Phase 9, 2026-12-04, FINDINGS 2k) `top_processes` and `process_detail` compare two snapshots, so a process shorter than the window is never seen; for starts and exits use `history metric=processes` with `name` | yes | no | `top_processes`, `process_detail` |
| 8 (Phase 12a item 4, 2026-12-06) Groups are ordered by severity, then count, so a rare device error sorts low: for a device or driver question read 30 days at severity error, and raise `top_n` or narrow when `group_count` is above the groups shown | yes | no | `recent_events` |

- **Server instructions** (sent at connection in `initialize` and `server/discover`): the
  first line, "Read-only Windows performance diagnostics. Start with system_snapshot.",
  then the common mistakes and the answering rules below.
- **`prompts/list`**: one prompt, `diagnose_slow_pc` ("Diagnose a slow PC"), with one
  optional argument, `symptom`. `capabilities.prompts` is `{}` in both eras (a fixed
  list). Modern results add `resultType`; the list also `ttlMs` and `cacheScope: "public"`.
- **`prompts/get`**: one `user` message, `text`: the playbook, then, if `symptom` was
  given, the symptom quoted as the user's words. The symptom is cleaned (`text_clean`:
  control and invisible characters become `?`, line breaks collapse to one space), cut at
  500 characters, and its double quotes become single quotes, so it is one quoted line
  that cannot close its own quote.
- **Errors** (`-32602`): an unknown prompt name, a name with a zero byte, `arguments` not
  an object, a key other than `symptom`, a non-string `symptom`, a `cursor`. Like tools,
  prompts need `initialize` or modern `_meta` first.

The playbook, in order:

1. Start with `system_snapshot` (`server_info` only checks the connection).
2. Follow what it shows:
   - one core pegged, or loud fans or heat while total CPU is low: `top_processes
     sort_by=core_peg`, then `process_detail` for that pid; then `gpu_activity`
     (temperature, power, busiest engine);
   - low available memory or high hard faults: `top_processes sort_by=memory`;
   - a volume under 10% free: say so, with its figures;
   - slow since boot or slow to start up: `startup_items`, then `services_overview`;
   - stutter, audio crackle or input lag: `cpu_core_activity` (DPC and interrupt time);
   - slow file operations or slow app launches: `disk_net_activity` (latency, queue), then
     `drive_health`;
   - slow internet, or "what is using my connection": `disk_net_activity` (interfaces,
     endpoints);
   - a network adapter's driver, which version or whether it changed: `disk_net_activity`'s
     `driver`, then `recent_events` for errors around that time (Phase 11 item 0);
   - WmiPrvSE busy: `wmi_activity`;
   - freezes, crashes or errors: `recent_events`, then `drive_health`.
3. Common mistakes (also in the instructions):
   - a low total CPU can hide one saturated core (one thread at 100% is only 100 / logical
     processors percent of the total): check `core_peg`;
   - commit above RAM, or a large Memory Compression process, is not memory pressure:
     pressure is low available memory together with hard faults (rule 2);
   - hard faults and pages input come mostly from file reads, not memory pressure;
   - Memory Compression and vmmem / vmmemWSL are not ordinary memory hogs;
   - WmiPrvSE's CPU belongs to whichever program is querying WMI; `wmi_activity` gives
     partial attribution (hosted providers, failing callers, subscriptions), not every
     caller;
   - `perf_pct` above 100 is turbo, not a fault;
   - high kernel time with low user time points more often at a driver or polling utility
     than at an application;
   - process I/O includes pipes and network, not only disk;
   - prompt only: rules 1, 5, 3 and 6 (table above).
4. Answering (also in the instructions): cite the numbers; a security warning needs
   evidence of its own (rule 4); name the process and its pid;
   say what could not be determined, and when a `degraded[]` entry says elevation would
   reveal more, tell the user so; present any fix as a step for the user to carry out,
   since the server changes nothing.

## Developer mode: `--dump processes` (Phase 2)

Not an MCP tool: the raw collector output that `top_processes` and `process_detail` will
be built from in Phase 3. Run as `winperf-mcp --dump processes [key=value ...]` or with
one JSON object. `key=value` pairs are first turned into that same JSON object (a value
is read as JSON if it is a JSON number, `true`/`false`/`null` or a quoted string, else as
text), so defaults, ranges and clamping go through one code path either way; a negative
number counts as below the range and is clamped.

| Argument | Default | Range / values |
|---|---|---|
| `window_ms` | 2000 | 100–10000 |
| `top_n` | 0 (all) | 0–100000 |
| `sort_by` | `cpu` | `cpu`, `core_peg`, `memory`, `handles`, `io`, `pid` |
| `pid` | 0 (all) | one process only |

```json
{
  "collector": "processes", "server_version": "0.2.0",
  "captured_at_utc": "2026-11-26T12:40:03.512Z", "elevated": false, "self_pid": 4321,
  "window_ms_requested": 2000, "window_ms_actual": 2004, "window_us_actual": 2003871,
  "rates_valid": true, "snapshot_call_ms_first": 3.1, "snapshot_call_ms_second": 2.9,
  "logical_processors": 24, "sort_by": "cpu",
  "process_count": 312, "thread_count": 4120,
  "started_in_window": 1, "no_baseline": 0, "pid_reused": 0,
  "exited_in_window": [{"pid": 9000, "name": "conhost.exe"}],
  "truncated": false,
  "processes": [{
    "pid": 1234, "name": "spinner.exe", "parent_pid": 900, "session": 1,
    "window_status": "steady", "is_self": false,
    "cpu_pct_total": 4.163, "cpu_pct_of_one_core": 99.92,
    "hottest_thread_pct": 99.9, "hottest_tid": 5678, "threads": 4,
    "threads_without_baseline": 0,
    "ctx_switches_per_s": 64.0,
    "private_ws_bytes": 1146880, "commit_bytes": 1220608, "handles": 52,
    "io_read_bytes_per_s": 0.0, "io_write_bytes_per_s": 0.0,
    "counters_went_backwards": false,
    "suspended": false, "is_foreground": false, "services": []
  }],
  "cost_ms": 4, "cost_us": 3906, "clamped": [], "degraded": []
}
```

- A process is identified by **pid + create time**, a thread by **tid + create time**.
  A pid that exits and is reused inside the window counts once in `exited_in_window`,
  once as `started`, and in `pid_reused`; its counters are never subtracted from the old
  process's.
- `window_status`: `steady` (in both snapshots), `started` (created during the window; its
  whole lifetime is counted), `no_baseline` (missing from the first snapshot although
  older than it; its rates are `null`).
- All rates are `null` when `rates_valid` is false (a zero-length window).
- `window_ms_actual` is measured with `QueryPerformanceCounter` between the midpoints of
  the two snapshot calls.
- `window_start_utc` / `window_end_utc` (ISO-8601) and `window_start_filetime` /
  `window_end_filetime` (the same instants as raw FILETIME integers) are the wall-clock
  times read just before each snapshot call; the oracle scripts line up PDH samples with
  them. `--dump system` reports the same four fields.
- `threads_without_baseline`: threads left out of `hottest_thread_pct` and
  `ctx_switches_per_s` because they cannot be matched across the two snapshots: older
  than the first snapshot but missing from it, or sharing their tid + create time with
  another thread. The second case is the System Idle Process (pid 0): one thread per
  logical processor has tid 0, so those are left out, and its `hottest_thread_pct` and
  `ctx_switches_per_s` cover only its remaining threads. Its process-level CPU (the idle
  share) is unaffected.
- Added in Phase 3: `suspended` (every thread waiting with wait reason Suspended),
  `is_foreground` (owns the foreground window), `services` (services running in the process,
  from the service control manager; a `degraded[]` entry if that list is unavailable). With
  `pid=N`, each row also has `thread_states`: `{tid, state, wait_reason}` per thread, the raw
  Windows values (COLLECTOR_NOTES section 8).
- `ctx_switches_per_s` sums the threads alive at the end of the window; switches of
  threads that exited during it are not counted (Windows keeps no per-process total).
- `cost_ms` / `cost_us`: CPU time of the dump itself, not the sleep.
- `degraded` is empty for this collector: `NtQuerySystemInformation` returns the same data
  elevated and unelevated. Collectors that need to open processes will report here.

## Developer mode: `--dump system` (Phase 2)

Machine-wide CPU over a window, plus memory and host facts read at the end of it. The
raw material for `system_snapshot` (Phase 3). One argument: `window_ms` (default 2000,
100–10000).

```json
{
  "collector": "system", "server_version": "0.2.0",
  "captured_at_utc": "...", "elevated": false, "self_pid": 4321,
  "window_ms_requested": 2000, "window_ms_actual": 2001, "window_us_actual": 2000734,
  "rates_valid": true,
  "host": {"logical_processors": 24, "physical_cores": 16, "uptime_s": 86400,
           "process_count": 472, "thread_count": 10978, "handle_count": 231000},
  "cpu": {"total_pct": 6.1, "user_pct": 4.0, "kernel_pct": 2.1, "idle_pct": 93.9,
          "accounted_pct": 100.0, "counters_went_backwards": false},
  "memory": {"total_bytes": 0, "available_bytes": 0, "commit_bytes": 0,
             "commit_limit_bytes": 0, "commit_peak_bytes": 0, "system_cache_bytes": 0,
             "kernel_paged_bytes": 0, "kernel_nonpaged_bytes": 0,
             "page_size_bytes": 4096, "load_pct": 41},
  "cost_ms": 0, "cost_us": 0, "clamped": [], "degraded": []
}
```

- CPU percentages are shares of the CPU time Windows accounted for in the window, so
  `user_pct + kernel_pct + idle_pct` = 100 and `total_pct` = `user_pct + kernel_pct`.
  `kernel_pct` excludes idle time (which Windows counts as kernel time).
- `accounted_pct`: accounted CPU time ÷ (window × logical processors). About 100 on a
  correct reading; it is a self-check, not a load figure.
- `available_bytes` is the standby + free + zero lists. `standby_bytes` (all three
  standby priorities), `free_zero_bytes` and `modified_bytes` come from the PDH `Memory`
  counters, read just after the window; `null`, with a `degraded[]` entry, if PDH refuses.

## Developer mode: `--dump cores` (Phase 2)

Per-logical-processor activity over a window from the PDH `\Processor Information(*)`
counters (English names). Raw material for `cpu_core_activity` (Phase 4). One argument:
`window_ms` (default 2000, 100–10000).

```json
{
  "collector": "cores", "window_ms_actual": 2002, "logical_processors": 24, "core_count": 24,
  "total": {"id": "_Total", "total_pct": 9.1, "user_pct": 4.0, "kernel_pct": 5.1, "dpc_pct": 0.4,
            "interrupt_pct": 0.2, "interrupts_per_s": 41000, "dpcs_per_s": 9000,
            "c1_pct": 60.0, "c2_pct": 0.0, "c3_pct": 25.0, "perf_pct": 118.0,
            "freq_mhz": 2100, "utility_pct": 11.0, "parked": false},
  "summary": {"busiest": {"group": 0, "number": 7, "pct": 99.2},
              "max_dpc": {"group": 0, "number": 0, "pct": 3.1},
              "max_interrupt": {"group": 0, "number": 0, "pct": 1.2}},
  "cross_check": {"pdh_total_pct": 9.1, "get_system_times_total_pct": 9.3},
  "cores": [{"id": "0,0", "group": 0, "number": 0, "total_pct": 12.0, "...": "same fields as total"}],
  "degraded": []
}
```

- `kernel_pct` is "% Privileged Time" and includes DPC and interrupt time.
- `perf_pct` is "% Processor Performance" (frequency against nominal) and may exceed 100;
  `utility_pct` is busy time scaled by it (what Task Manager shows as utilisation).
- `freq_mhz` is the nominal frequency PDH reports, not the momentary clock.
- A counter the processor or Windows does not provide (often a C-state) is `null` on every
  core and named in `degraded[]` with its PDH status code.
- `cross_check` measures the machine total twice in the same window, through PDH and through
  `GetSystemTimes`; they should agree within 3 points.

## Developer mode: `--dump events` (Phase 2)

Recent event log entries, grouped. The raw material for `recent_events` (Phase 3); the
inputs are the ones in section 7 above.

```json
{
  "collector": "events", "minutes_back": 30, "severity": "warning",
  "logs": ["System", "Application"], "providers": [],
  "query_utc": "2026-11-27T03:10:00.120Z", "query_filetime": 134402226001200000,
  "events_scanned": 212, "events_matched": 212, "events_unreadable": 0,
  "group_count": 9, "truncated": false,
  "per_log": [{"log": "System", "ok": true, "events_scanned": 180, "events_unreadable": 0, "hit_limit": false}],
  "groups": [{"log": "System", "provider": "Microsoft-Windows-WHEA-Logger", "event_id": 19,
              "level": "warning", "count": 14, "first_utc": "...", "last_utc": "...",
              "sample_message": "A corrected hardware error has occurred. ...",
              "sample_message_truncated": true}],
  "degraded": []
}
```

- `logs` and `providers` take `System,Setup` in `key=value` form or a JSON array.
- Groups are ordered by severity (critical first), then count, then newest.
- `level` and `sample_message` are those of the group's newest event. `sample_message` is
  `null` when the provider's message text cannot be loaded.
- A log that cannot be read is named in `degraded[]` with its Win32 error; the others are
  still reported. Each log is read up to 20 000 events (`hit_limit`).

## Developer mode: `--dump access` (Phase 3)

What `PROCESS_QUERY_LIMITED_INFORMATION` gives for each process, the measurement behind
`process_detail`'s `degraded[]`. No sampling window. (The numbers below show the shape only;
measured results are in COLLECTOR_NOTES section 7 and docs/ORACLE.md.) Arguments: `pid` (0 = every process),
`probe_pid` (0 = this server; whose threads the start-module probe uses).

Phase 9 (Issue #4): each process also has `command_line_stage`, `command_line_error` (hex: an
NTSTATUS or a Win32 error), `command_line_chars` and `command_line_fnv32` (FNV-1a 32 of the
visible UTF-16LE units, up to the first NUL), never the text; `summary.command_line` and
`summary.command_line_nul_cut` (a count). `tests\oracle\compare_cmdline.ps1` compares them with
`Win32_Process`. `units_pid` (with `units_from`, `units_count` 1-128) lists one named process's
raw units, NULs and what follows them included, with Windows' Length and MaximumLength and the
first NUL, in `command_line_units` (`tests\oracle\cmdline_units.ps1`): only for a process whose
command line is known not to be secret.

```json
{
  "collector": "access", "elevated": false, "self_pid": 4321,
  "summary": {"processes": 486, "pid_reused_before_open": 0,
              "open_limited": {"ok": 470, "errors": {"5": 16}, "other_errors": 0},
              "image_path": {"ok": 466, "errors": {"31": 4}, "other_errors": 0},
              "package": {...}, "priority_class": {...}, "affinity_mask": {...}, "power_throttling": {...}},
  "thread_probe": {"pid": 4321, "by_right": [
      {"right": "THREAD_QUERY_LIMITED_INFORMATION",
       "threads": [{"tid": 1, "stage": "done", "error": 0, "module": "winperf-mcp.exe"}]},
      {"right": "THREAD_QUERY_INFORMATION", "threads": [...]}]},
  "processes": [{"pid": 4, "name": "System", "session": 0, "open_error": null, "same_process": true,
                 "image_path": null, "image_path_error": 31,
                 "package": "(none)", "package_error": null,
                 "priority_class": "Normal", "priority_error": null,
                 "affinity_mask": "0xFFFFFF", "affinity_error": null,
                 "power_throttling": {"version": 1, "control_mask": "0x0", "state_mask": "0x0"},
                 "power_error": null}]
}
```

- Each field is its value and `<field>_error` (the Win32 error, or `null`). `open_error`
  set means none of the fields could be read. The summary counts each error code.
- `power_throttling` holds the raw `PROCESS_POWER_THROTTLING_STATE` masks (COLLECTOR_NOTES
  section 7: Microsoft documents them only for setting).
- `stage` in the probe says where resolving a start module stopped (`done`, `OpenProcess
  (PROCESS_QUERY_INFORMATION)`, `OpenThread`, `NtQueryInformationThread(...)`,
  `GetMappedFileNameW`); `error` is the Win32 error, or the NTSTATUS for the
  `NtQueryInformationThread` stage.

## Developer mode: `--dump gpu` (Phase 4)

What the GPU counters, DXGI and NVML give on this machine, measured before `gpu_activity`
depends on it (COLLECTOR_NOTES section 10). One argument: `window_ms` (default 2000,
100–10000), the window of the engine utilisation rate.

```json
{
  "collector": "gpu", "window_ms_requested": 2000, "window_us_actual": 2001234,
  "timing": {"pdh_open_us": 0, "pdh_collect_first_us": 0, "pdh_collect_second_us": 0,
             "pdh_read_us": 0, "pdh_read_cpu_us": 0, "dxgi_us": 0},
  "counters": [{"path": "\\GPU Engine(*)\\Utilization Percentage", "ok": true,
                "pdh_status": "0x00000000", "instances": 312, "valid": 312, "parsed": 312,
                "names_cut": 0, "longest_name_bytes": 73, "samples": ["pid_..."],
                "not_parsed_samples": []}],
  "adapters": [{"index": 0, "name": "NVIDIA GeForce RTX 4060 Ti",
                "pci_vendor_device_subsys": "0x10DE 0x2803 0x... rev 161",
                "luid": "0x00000000_0x0000F0A1", "luid_in_engine_counters": true,
                "dedicated_video_bytes": 0, "dedicated_system_bytes": 0,
                "shared_system_bytes": 0, "flags": 0, "software": false}],
  "adapter_memory": [{"luid": "0x...", "phys": 0, "dedicated_used_bytes": 0, "shared_used_bytes": 0}],
  "engine_util": {"distinct_pids": 41, "engine_count": 20,
                  "engines": [{"luid": "0x...", "phys": 0, "eng": 0, "engtype": "3D", "pct": 12.0, "instances": 30}],
                  "top_instances": [{"pid": 1234, "luid": "0x...", "phys": 0, "eng": 0, "engtype": "3D", "pct": 9.5}]},
  "nvml": {"path": "C:\\WINDOWS\\system32\\nvml.dll", "exists": true, "loaded": true,
           "load_error": 0, "missing_function": null, "init_ret": 0, "init_error": "",
           "count_ret": 0, "device_count": 1, "shutdown_ret": 0,
           "load_us": 0, "init_us": 0, "query_us": 0,
           "devices": [{"handle_ret": 0, "name_ret": 0, "name": "NVIDIA GeForce RTX 4060 Ti",
                        "pci_ret": 0, "domain": 0, "bus": 1, "device": 0,
                        "pci_device_id_subsys": "0x280310DE 0x...", "bus_id": "00000000:01:00.0"}]}
}
```

- `parsed` counts instances whose name parses as the counter's kind and whose value is valid.
- `engines`: every engine (luid, phys, eng) summed over processes, busiest first; the first
  row is the figure to compare with Task Manager's GPU % for that adapter.
- NVML `*_ret` values are `nvmlReturn_t` (0 = success). The dump loads, initialises, lists,
  shuts down and unloads NVML on every run.
- Timings are steady-clock microseconds (`platform_steady_us`); `pdh_read_cpu_us` is CPU
  time and moves in clock ticks of about 15.6 ms.
- Each adapter also has `pci_bus`, `pci_device`, `pci_function` (D3DKMT), `pci_bus: null`
  for a software adapter, or `pci_bus: null` with `location_failed_call` and
  `location_ntstatus` when Windows refused.
- `vendor_readings`: one entry per adapter, `{adapter_index, open_us, matched_device,
  vendor}`. `vendor` is `null` for software adapters, adapters with no vendor block, a
  library that did not open (`open_failed` says why) or no matching device; otherwise
  `{source, temp_c, fan_pct, power_w, clock_core_mhz, clock_mem_mhz, read_us, errors}`,
  each field `null` when the library refused it and named in `errors` with the library's
  code. The reading is taken twice; `read_us` times the second.

## Developer mode: `--dump sampler` (Phase 6)

Not an MCP tool: it measures what one tick of the history sampler costs, before the ring
buffer is built on it (design section 8.3). Each tick does the sampler's work: the light
system read (`GetSystemTimes`, `GetPerformanceInfo`), one process snapshot, the delta
against the previous tick and the top 5 by CPU and top 3 by I/O. The full
`sys_snapshot_take` is timed after each tick, outside it, for comparison (`sys_full`).

| Argument | Default | Range |
|---|---|---|
| `ticks` | 600 | 10-3600 |
| `interval_ms` | 1000 | 100-5000 |

Costs are counted in thread cycles (`QueryThreadCycleTime`) and converted to microseconds
at the rate measured by a 200 ms busy loop before and after the run (`calibration`).
Statistics leave out tick 0, which has no delta (`first_tick_us` shows it).
`loop_process_cpu_us` is `GetProcessTimes` over the whole loop, including `sys_full`: an
independent, coarser check. `budget` gives the mean tick cost as a share of one core at
1, 2, 5 and 10 s periods, against the 0.1 % target (DESIGN.md section 4).

```json
{
  "collector": "sampler", "ticks_requested": 600, "interval_ms": 1000,
  "calibration": {"cycles_per_us_start": 0, "cycles_per_us_end": 0, "cycles_per_us_used": 0},
  "stages_us": {"sys_light": {"min": 0, "p50": 0, "p95": 0, "p99": 0, "max": 0, "mean": 0},
                "free": {}, "proc_take": {}, "delta": {}, "tick": {}, "sys_full": {}},
  "proc_call_wall_us": {}, "interval_us": {},
  "ticks_measured": 599, "first_tick_us": 0, "late_ticks": 0,
  "process_count": 0, "thread_count": 0,
  "snapshot_arena_bytes_max": 0, "scratch_arena_bytes_max": 0,
  "process_starts_seen": 0, "process_exits_seen": 0,
  "last_top_cpu_name": "...", "last_top_cpu_pct_of_one_core": 0,
  "loop_process_cpu_us": 0, "loop_process_cpu_us_per_tick": 0,
  "budget": {"target_pct_of_one_core": 0.1, "tick_mean_us": 0,
             "pct_of_one_core_every_1s": 0, "pct_of_one_core_every_2s": 0,
             "pct_of_one_core_every_5s": 0, "pct_of_one_core_every_10s": 0}
}
```

## Developer mode: `--dump versions` (Phase 9)

Every program's version resource as `file_version_read` gives it: each running process's image
path (through the limited open, as `process_detail`), each service's program and each startup
entry's program, with per-source counts (`rows`, `tried`, `read`, `fixed`, `no_resource`,
`other_error`, `not_tried`) and the time taken (`us`). `path=` reads one file. Rows carry
`file_parts`, `product_parts`, `file_version`, `product_version`, `product_name`, `company`,
`description`, `error`. Oracle: `tests\oracle\compare_versions.ps1` (.NET's FileVersionInfo).
Paths and version texts are printed; command arguments are not.

## Developer mode: `--dump link` (Phase 9)

Per physical interface: `alias`, `description`, `if_type`, `medium`, `oper_status`,
`media_state`, `rx_link_bps`, `tx_link_bps` (raw, stale speeds included). Then `wlan`: the
`wlanapi.dll` path, load, open and enumeration results, and per Wi-Fi interface its state, each
of the four allowed queries raw (`ok`, `error`, `us`, and the values, PHY type as a number,
every link of a multi-link connection) and the `row` a tool would show. Each call into
`wlanapi.dll` is printed on stderr (`link: calling ...`) before it is made. No arguments.
Oracle: `tests\oracle\compare_link.ps1`. Never prints a network name or an access point
address: neither is read.

## Developer mode: `--dump gpuunload` (Phase 9)

Loads, reads and unloads the GPU vendor library `cycles` times (default 50) in the dump process
only, as the server's slot does, and reports load, first-reading, loaded-reading and unload
times, our private bytes, working set, handles, threads and modules around each step, the
modules the load added and those left after the unload (COLLECTOR_NOTES 31; BUILDING.md says
when to re-run it). Arguments: `cycles` 1-200, `settle_ms` 0-10000 (2000), `reads` 1-100 (10).

## Developer mode: `--dump route` (Phase 10)

The default routes as `disk_net_activity` reads them (alias, family, combined metric, `preferred`,
`tied`), then `calls` lookups per family (default 300, 1-10000) of the interface Windows picks for
a destination only a default route reaches, with each distinct pick counted (`if_index`, `alias`,
`count`), failures and their first Win32 error, and the time per call. Never prints an address, a
gateway, a source address or the probe address. The run the packet capture watched
(COLLECTOR_NOTES 32); oracle: `Find-NetRoute -RemoteIPAddress 192.0.2.1`.

## Developer mode: `--dump driver` (Phase 10)

Every present Net-class device's driver (core/devdriver.h): description, the interface alias when
its `NetCfgInstanceId` matches one, `driver_provider`, `driver_version` and its four numbers,
`driver_date_utc`, `install_date_utc`, `first_install_date_utc`, `driver_inf`, each property absent
or refused (`not_read`), and the time per device. Never prints the device instance ID (some USB
adapters' end in their hardware address), an address or a network name. Oracles:
`Get-NetAdapter`'s driver fields and `Get-PnpDeviceProperty` (FINDINGS 2n).

`--dump events` (Phase 10 item 6) also takes `minutes_back` up to 43200, `max_events` (the per-log
read limit, default 20 000, up to 1 000 000), `messages=0` (no `sample_message` printed, for a
measurement) and `event_ids` (up to 8 numbers, in the query as the tool's).

## Developer mode: `--dump eventpage` (Phase 12)

One event group read page by page, as `recent_events`' `messages_of` reads it: each page a fresh
read of the log, the cursor sent through its text form and back between pages. Measurement M2 of
Phase 12 item 1 (`build\p12-m2-pages.ps1` compares every page with `Get-WinEvent`). Read-only.

| Argument | Default | Range |
|---|---|---|
| `log` | required | System, Application, Setup |
| `provider` | required | an exact provider name |
| `event_id` | required | 0-65535 |
| `minutes_back` | 43200 | 1-43200 |
| `severity` | info | critical, error, warning, info |
| `fold` | 1 | 0, 1 |
| `max_messages` | 50 | 1-50 rows a page |
| `max_format` | 0 | 0-1 000 000 events formatted a page (0: no cap; the tool uses 5 000) |
| `max_events` | 20000 | 1-1 000 000 events read a page |
| `pages` | 1 | 1-500 pages to walk |
| `cursor` | none | start from this cursor |
| `messages` | 0 | 1: also print the first page's rows (text written by other software) |

Per page: read and format times, `messages_total`, rows, events covered and formatted, the rows'
size, the first and oldest record, records out of order, times rising while records fall,
`stale`, `hit_limit` and `next_cursor`; and in all: pages read, whether the end was reached, the
events covered against the first page's total, and joins between pages that went wrong.

## Developer mode: `--dump boot` (Phase 12)

Every power-on in the System log with the kind the rule gives and the raw events behind it, and the
read `system_snapshot` makes (since the last full start), timed. Measurements M4 and M5 of Phase 12
item 2. Read-only: Kernel-General 12, Kernel-Power 42 and Power-Troubleshooter 1, times and power
states only.

| Argument | Default | Range |
|---|---|---|
| `days` | 30 | 1-30: how far back the list reads |
| `repeat` | 5 | 1-50: how many times the session read is timed |
| `jitter_s` | 0 | 0-600: also sample `GetTickCount64` minus `QueryUnbiasedInterruptTime` every 50 ms for this long, and report its spread and largest step (the cache's threshold) |

## Developer mode: `--dump masks` (Phase 12)

The oracle for the account and address masks of section 7 (item 3). Every event of the period is
formatted and masked exactly as `recent_events` masks it; the dump counts and prints no message
text. It reports the messages changed and masked, by rule (messages, replacements, and the event
groups where each rule fired most; `pc_name` is A5, Phase 12a), the direction marks dropped and kept (item 4), messages that grew (must be 0: the masks never lengthen text), and an
independent check of B1: dotted values that cannot be IPv4 addresses (a part over 255, a leading
zero, three parts, five or more) counted and hashed before and after masking, with the groups of
any message where they differ (expected none). Valid four-part values left unmasked are counted
by the word before them and never printed.

Phase 12a item 1 adds `pc_name`: A5's replacements by place (`account`, `computer`, `parens`,
`dollar`, `unc`) and by form (`netbios`, `dns_host`, `fully_qualified`; forms equal but for case count
once, under the DNS host name, which is tried before the NetBIOS name), `found_before_masking` (an independent count of the name in a
name position, before any mask), `left_after_masking` (must be 0), and `lookalikes_before` /
`lookalikes_after`: the parts of the name of 4 characters or more (cut at case changes and digit runs)
found outside the whole name, which must be equal. No name and no part is printed, only
`name_parts_searched`.

| Argument | Default | Range |
|---|---|---|
| `days` | 30 | 1-30 |
| `severity` | `info` | `critical`, `error`, `warning`, `info` (this level and worse) |
| `max_events` | 1000000 | 1-1000000 events read per log |
| `list` | 0 | 1: also list the distinct values that cannot be addresses, with counts (versions: the must-not-match fixture's source) |

## Developer mode: `--dump pathmasks` (Phase 12a)

The oracle for rule P1 (section 3; item 2). Reads the processes' image paths and command lines
(the user's own rights), the startup entries with tasks and arguments, the services with
arguments, and WMI's operations, then masks each value stage by stage and checks the result
against `ev_mask_text` (the tools' route). Prints no value: per field, the values read, changed,
SIDs and instance-ID stars, replacements by rule, values that grew (must be 0), values where the
two routes differ (must be 0), and the distinct values and distinct programs (the last path
component) before and after (must be equal). Anything another rule hit is listed under
`other_hits` by shape, masked word by word, so no name can show. No arguments.

## Developer mode: `--dump ping` (Phase 11)

**Sends ICMP echo** (DESIGN D21): the measurement behind `network_latency` (COLLECTOR_NOTES 35).
`target` is required, with no default: an IPv4 or IPv6 literal, never looked up, never printed
("public" in the output). `count` 4 (1-10), `timeout_ms` 1000 (100-2000), `interval_ms` 200
(0-1000), `mode` `echo` or `lookups` (the source lookups only, `calls` 300 per interface and
target, nothing opened or sent), the whole run stopped before a request that could end past
60 s. Per interface with a default route in the target's family: four series (gateway and
public, bound to the interface's address and unbound), each echo's status, round-trip and call
time, and their statistics. Never prints an address. Front-end only, run by hand.

## Planned (later phases)

- `trace_capture` (deferred 2026-12-03, ROADMAP): `seconds` 1–30; only registered when the server was
  started with `--enable-trace` and is elevated.
