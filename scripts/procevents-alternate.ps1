# procevents-alternate.ps1 - Phase 7 Step 0: like-for-like check of EVENT_TRACE_INDEPENDENT_SESSION_MODE
# (owner's condition, 2026-12-01). Runs `--dump procevents` with independent=0, then 1, then 0,
# then 1 (-Cycles pairs), the same buffer setting each time (8 KiB, 2 per logical processor,
# max +16), and then checks in build\build-loop.log that the build loop was running for the
# whole of every run.
#
# Run it ELEVATED, from the repository root, about 30 s after starting the loop in another window:
#   powershell -ExecutionPolicy Bypass -File scripts\build-loop.ps1 -Minutes 10           (window 1)
#   powershell -ExecutionPolicy Bypass -File scripts\procevents-alternate.ps1             (window 2, elevated)
# Two cycles of 120 s take about 8.5 minutes; for more cycles, lengthen the loop to match.
#
# For each run it prints: independent, delivered, lost, total, total events per second, share
# lost, and whether the loop covered it. Files: build\p7-alt-<n>-indep<0|1>.json.
#
# This file is ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark
# as ANSI, so a non-ASCII character would be misread (Phase 2 lesson). Variable names are
# chosen so that none equals a parameter's name in another case (PowerShell ignores case).

param(
    [int]$Cycles = 2,
    [int]$Seconds = 120
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$exe = Join-Path $root "build\release\winperf-mcp.exe"
$loopLog = Join-Path $root "build\build-loop.log"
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
$lp = [Environment]::ProcessorCount
$common = "seconds=$Seconds tdh=0 query_s=2 buffer_kb=8 min_buffers=$(2*$lp) max_buffers=$(2*$lp+16) shared=0"

Write-Host "winperf-mcp sessions running before the runs (expected: none):" -ForegroundColor Yellow
logman query -ets | Select-String winperf

$done = @()
$n = 0
for ($c = 0; $c -lt $Cycles; $c++) {
    foreach ($ind in @(0, 1)) {
        $n++
        $out = Join-Path $root "build\p7-alt-$n-indep$ind.json"
        $t0 = Get-Date
        Write-Host "$(Get-Date $t0 -Format HH:mm:ss) run $n : independent=$ind, $Seconds s" -ForegroundColor Yellow
        cmd /c "`"$exe`" --dump procevents $common independent=$ind > `"$out`""
        $t1 = Get-Date
        $done += [pscustomobject]@{ n = $n; ind = $ind; out = $out; start = $t0; end = $t1 }
    }
}

# The loop's log: "HH:mm:ss build N: S s, exit E", one line per FINISHED build, today's date.
# The build running when the last run ends is written only when it finishes, so wait (up to
# 60 s) until a logged build ends after the last run, or the loop has written "done:". Without
# this wait the last run was wrongly marked not covered (2026-12-01, run 4).
function Read-Builds {
    $list = @()
    if (Test-Path $loopLog) {
        foreach ($line in (Get-Content $loopLog)) {
            if ($line -match '^(\d\d:\d\d:\d\d) build (\d+): (\d+) s, exit (-?\d+)') {
                $b0 = [datetime]::ParseExact($Matches[1], 'HH:mm:ss', $null)
                $list += [pscustomobject]@{ start = $b0; end = $b0.AddSeconds([int]$Matches[3] + 1) }
            }
        }
    }
    return ,$list
}
$lastEnd = $done[-1].end
$waitUntil = (Get-Date).AddSeconds(60)
$builds = Read-Builds
while ((Get-Date) -lt $waitUntil) {
    $loopDone = (Test-Path $loopLog) -and ((Get-Content $loopLog) -match '^done:').Count -gt 0
    if ($loopDone -or ($builds.Count -gt 0 -and $builds[-1].end -ge $lastEnd)) { break }
    Start-Sleep -Seconds 2
    $builds = Read-Builds
}

Write-Host ""
Write-Host "run  independent  delivered      lost     total  events/s  lost %  loop covered" -ForegroundColor Yellow
foreach ($r in $done) {
    # covered: a build started at or before the run, one ended at or after it, and no gap of more
    # than 5 s between consecutive builds inside the run
    $inside = @($builds | Where-Object { $_.end -ge $r.start -and $_.start -le $r.end } | Sort-Object start)
    $covered = $inside.Count -gt 0 -and $inside[0].start -le $r.start -and $inside[-1].end -ge $r.end
    for ($i = 1; $i -lt $inside.Count -and $covered; $i++) {
        if (($inside[$i].start - $inside[$i - 1].end).TotalSeconds -gt 5) { $covered = $false }
    }
    try {
        $d = Get-Content -Raw $r.out | ConvertFrom-Json
        $got = [int64]$d.events_total
        $lost = [int64]$d.session.at_stop.events_lost
        $total = $got + $lost
        $rate = $total / [double]$Seconds
        $share = if ($total -gt 0) { 100.0 * $lost / $total } else { 0 }
        "{0,3}  {1,11}  {2,9}  {3,8}  {4,8}  {5,8:N1}  {6,6:N1}  {7}" -f $r.n, $r.ind, $got, $lost, $total, $rate, $share,
            $(if ($covered) { "yes" } else { "NO" }) | Write-Host
    } catch {
        Write-Host "$($r.n): could not read $($r.out)" -ForegroundColor Red
    }
}
if ($builds.Count -eq 0) {
    Write-Host "build\build-loop.log has no builds: was scripts\build-loop.ps1 running?" -ForegroundColor Red
}
Write-Host "sessions left (expected: none):" -ForegroundColor Yellow
logman query -ets | Select-String winperf
