# disk_latency_run.ps1 - one run of the disk-latency oracle (docs/ORACLE.md, "Disk latency
# at light load"). Test-only PowerShell (D6). Run from the repository root, with Task
# Manager open on Performance > Disk (C:) where you can see "Average response time":
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\disk_latency_run.ps1 -Mode read
#   powershell -ExecutionPolicy Bypass -File tests\oracle\disk_latency_run.ps1 -Mode mix
#
# What it does, all at once:
#   - starts build\release\diskload.exe (50 I/Os per second, -Seconds long), its output in
#     build\diskload-<mode>.txt (the application-side latency: the third source);
#   - logs C:'s PhysicalDisk latency counters every second (disk_latency_log.ps1) into
#     build\disklat-<mode>.csv;
#   - takes ten 5 s readings with winperf-mcp --dump disknet into build\disknet-<mode>-<n>.json
#     (our figures);
#   - after each reading asks you for Task Manager's "Average response time" for C:, as you
#     see it at that moment, and records it with the second you pressed Enter, in
#     build\taskmgr-<mode>.csv.

param([ValidateSet('read', 'mix')][string]$Mode = 'read', [int]$Seconds = 150, [int]$Readings = 10)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$root = (Get-Location).Path
$exe = Join-Path $root 'build\release\winperf-mcp.exe'
$load = Join-Path $root 'build\release\diskload.exe'
foreach ($f in $exe, $load) { if (-not (Test-Path $f)) { throw "missing ${f} - build the release preset first" } }

$loadOut = Join-Path $root "build\diskload-$Mode.txt"
$csv = "build\disklat-$Mode.csv"
$tm = New-Object System.Collections.Generic.List[string]
$tm.Add('utc,taskmgr_ms')

$log = Start-Job -ScriptBlock {
    param($r, $s, $o)
    Set-Location $r
    & powershell -ExecutionPolicy Bypass -File (Join-Path $r 'tests\oracle\disk_latency_log.ps1') -Seconds $s -Out $o
} -ArgumentList $root, ($Seconds + 5), $csv
Start-Sleep -Seconds 2
$p = Start-Process -FilePath $load -ArgumentList "$Seconds 50 $Mode" -RedirectStandardOutput $loadOut -NoNewWindow -PassThru
Start-Sleep -Seconds 5

for ($n = 1; $n -le $Readings; $n++) {
    $out = Join-Path $root "build\disknet-$Mode-$n.json"
    & $exe --dump disknet window_ms=5000 | Set-Content -Path $out -Encoding UTF8
    $v = Read-Host "reading $n of $Readings - Task Manager C: Average response time in ms (Enter after typing)"
    $t = (Get-Date).ToUniversalTime().ToString('HH:mm:ss')
    $tm.Add("$t,$v")
    if ($p.HasExited) { Write-Host "diskload has finished; stopping the readings"; break }
}

$p.WaitForExit()
Wait-Job $log | Out-Null
Receive-Job $log | Out-Null
Remove-Job $log
Set-Content -Path "build\taskmgr-$Mode.csv" -Value $tm -Encoding ASCII
Write-Host "written: $loadOut, $csv, build\disknet-$Mode-*.json, build\taskmgr-$Mode.csv"
Get-Content $loadOut | Select-Object -Last 1
