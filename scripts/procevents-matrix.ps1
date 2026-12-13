# procevents-matrix.ps1 - Phase 7 Step 0: run `--dump procevents` once per buffer setting, back to
# back, so event loss under the same load can be compared (build\p7-design.md 2.1; COLLECTOR_NOTES
# 20). Run it ELEVATED, from the repository root, while scripts\build-loop.ps1 runs in another
# window:
#   powershell -ExecutionPolicy Bypass -File scripts\build-loop.ps1 -Minutes 10        (window 1)
#   powershell -ExecutionPolicy Bypass -File scripts\procevents-matrix.ps1             (window 2, elevated)
#
# -Runs picks some of the settings by name (default: all seven); -Tag adds a word to the file
# names, so runs under different conditions do not overwrite each other:
#   powershell -ExecutionPolicy Bypass -File scripts\procevents-matrix.ps1 -Runs a-perproc-8k,c-perproc-64k -Seconds 60 -Tag idle
#
# Each run writes build\p7-matrix-<name>[-<tag>].json and prints one line: events delivered, lost, the
# share lost, and the kernel memory the session held (buffers x size). Every run uses its own
# session name (the dump adds its pid) and stops it; `logman query -ets` at the end shows no
# winperf-mcp session if all went well.
#
# tdh=0 in every run: the consumer only counts, so the buffer setting is the only difference
# (the busy dump showed real-time buffers lost 0: the consumer was not the bottleneck).
#
# This file is ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark
# as ANSI, so a non-ASCII character would be misread (Phase 2 lesson).

param(
    [int]$Seconds = 120,
    [string[]]$Runs = @(),
    [string]$Tag = ""
)

$ErrorActionPreference = "Continue"
# Under `powershell -File`, "-Runs a,b" arrives as one string: split it here.
$Runs = @($Runs | ForEach-Object { $_ -split ',' } | Where-Object { $_ -ne "" })
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$exe = Join-Path $root "build\release\winperf-mcp.exe"
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
    Write-Host "run this from an elevated PowerShell (Run as administrator)" -ForegroundColor Red
    exit 2
}
if (-not (Test-Path $exe)) {
    Write-Host "$exe not found: build the release preset first" -ForegroundColor Red
    exit 2
}

# name, then the dump's arguments. min/max are buffer counts; 2 per logical processor is what
# Windows used for the per-processor runs.
$lp = [Environment]::ProcessorCount
# Named $settings, not $runs: PowerShell variable names ignore case, so "$runs" would overwrite
# the -Runs parameter (it did, 2026-11-30: every run was skipped).
$settings = @(
    @("a-perproc-8k",  "buffer_kb=8 min_buffers=$(2*$lp) max_buffers=$(2*$lp+16) shared=0"),
    @("b-shared-8k",   "buffer_kb=8 min_buffers=4 max_buffers=64 shared=1"),
    @("c-perproc-64k", "buffer_kb=64 min_buffers=$(2*$lp) max_buffers=$(2*$lp+16) shared=0"),
    @("d-shared-64k",  "buffer_kb=64 min_buffers=4 max_buffers=32 shared=1"),
    # the consumer thread's priority (is it starved under a build?): setting a, raised
    @("e-perproc-8k-highest",  "buffer_kb=8 min_buffers=$(2*$lp) max_buffers=$(2*$lp+16) shared=0 priority=2"),
    @("f-perproc-8k-critical", "buffer_kb=8 min_buffers=$(2*$lp) max_buffers=$(2*$lp+16) shared=0 priority=3"),
    # independent of other sessions' failures (EVENT_TRACE_INDEPENDENT_SESSION_MODE): setting a, plus that
    @("g-perproc-8k-indep",    "buffer_kb=8 min_buffers=$(2*$lp) max_buffers=$(2*$lp+16) shared=0 independent=1")
)

Write-Host "winperf-mcp sessions running before the runs (expected: none):" -ForegroundColor Yellow
logman query -ets | Select-String winperf
$known = @($settings | ForEach-Object { $_[0] })
$unknown = @($Runs | Where-Object { -not ($known -contains $_) })
if ($unknown.Count -gt 0) {
    Write-Host "unknown run name(s): $($unknown -join ', '). Known: $($known -join ', ')" -ForegroundColor Red
    exit 2
}
foreach ($r in $settings) {
    $name = $r[0]
    if ($Runs.Count -gt 0 -and -not ($Runs -contains $name)) { continue }
    $suffix = if ($Tag -ne "") { "-$Tag" } else { "" }
    $out = Join-Path $root "build\p7-matrix-$name$suffix.json"
    Write-Host "$(Get-Date -Format HH:mm:ss) $name : $($r[1]), $Seconds s" -ForegroundColor Yellow
    cmd /c "`"$exe`" --dump procevents seconds=$Seconds tdh=0 query_s=2 $($r[1]) > `"$out`""
    try {
        $d = Get-Content -Raw $out | ConvertFrom-Json
        $lost = [int64]$d.session.at_stop.events_lost
        $got = [int64]$d.events_total
        $share = if ($got + $lost -gt 0) { 100.0 * $lost / ($got + $lost) } else { 0 }
        $mem = [int64]$d.session.at_stop.number_of_buffers * [int64]$d.session.at_stop.buffer_kb
        "{0}: delivered {1}, lost {2} ({3:N1} %), lost markers {4}, buffers {5} x {6} KiB = {7} KiB, delay p99 {8} ms" -f `
            $name, $got, $lost, $share, $d.lost_event_markers, $d.session.at_stop.number_of_buffers,
            $d.session.at_stop.buffer_kb, $mem, $d.delivery_delay_ms.p99 | Write-Host
    } catch {
        Write-Host "$name : could not read $out" -ForegroundColor Red
    }
}
Write-Host "sessions left (expected: none):" -ForegroundColor Yellow
logman query -ets | Select-String winperf
