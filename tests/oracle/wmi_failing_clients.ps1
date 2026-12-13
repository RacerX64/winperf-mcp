# wmi_failing_clients.ps1 - who failed a WMI query, and was it one of ours (FINDINGS.md).
# Test-only PowerShell (D6). Read-only: reads one event log and this project's own logs.
# Run from the repository root, unelevated:
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\wmi_failing_clients.ps1
#   powershell -ExecutionPolicy Bypass -File tests\oracle\wmi_failing_clients.ps1 -Hours 48
#
# 1. From Microsoft-Windows-WMI-Activity/Operational, every event 5858 (a failed call)
#    whose Operation contains -Match, grouped by ClientProcessId: count, first and last
#    time (UTC), result codes, user.
# 2. For each such pid: is a process with that pid running now (pids are reused, so a
#    running process is only a candidate), and does any winperf-mcp log hold a line written
#    by a process of ours with that pid (each log line is "<utc time> <pid> <level> ...").
# The logs searched: %LOCALAPPDATA%\winperf-mcp\*.log* and
# C:\ProgramData\winperf-mcp\logs\service.log*.
# This file is ASCII only (PowerShell 5.1 reads a BOM-less script as ANSI).

param([string]$Match = 'StorageReliabilityCounter', [int]$Hours = 24)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Continue'

$start = (Get-Date).AddHours(-$Hours)
$rows = Get-WinEvent -FilterHashtable @{ LogName = 'Microsoft-Windows-WMI-Activity/Operational'; Id = 5858; StartTime = $start } -ErrorAction SilentlyContinue |
    ForEach-Object {
        $x = [xml]$_.ToXml()
        $f = @{}
        foreach ($n in $x.Event.UserData.FirstChild.ChildNodes) { $f[$n.LocalName] = $n.InnerText }
        if ($f.ContainsKey('Operation') -and $f['Operation'] -like "*$Match*") {
            [pscustomobject]@{
                pid  = [int64]$f['ClientProcessId']
                utc  = $_.TimeCreated.ToUniversalTime()
                code = $f['ResultCode']
                user = $f['User']
            }
        }
    }
$rows = @($rows)
Write-Host ("failed calls matching '" + $Match + "' in the last " + $Hours + " h: " + $rows.Count)
if ($rows.Count -eq 0) { exit 0 }

$logs = @()
$logs += @(Get-ChildItem -Path (Join-Path $env:LOCALAPPDATA 'winperf-mcp') -Filter '*.log*' -File -ErrorAction SilentlyContinue)
$logs += @(Get-ChildItem -Path 'C:\ProgramData\winperf-mcp\logs' -Filter 'service.log*' -File -ErrorAction SilentlyContinue)
Write-Host ("project logs searched: " + $logs.Count)

foreach ($g in ($rows | Group-Object pid | Sort-Object Count -Descending)) {
    $p = [int64]$g.Name
    $first = ($g.Group | Sort-Object utc | Select-Object -First 1).utc.ToString('yyyy-MM-dd HH:mm:ss')
    $last = ($g.Group | Sort-Object utc | Select-Object -Last 1).utc.ToString('yyyy-MM-dd HH:mm:ss')
    $codes = (($g.Group | Select-Object -ExpandProperty code | Sort-Object -Unique) -join ',')
    $users = (($g.Group | Select-Object -ExpandProperty user | Sort-Object -Unique) -join ',')
    Write-Host ''
    Write-Host ("pid " + $p + ": " + $g.Count + " failures, " + $first + " to " + $last + " UTC, codes " + $codes + ", user " + $users)
    $now = Get-Process -Id $p -ErrorAction SilentlyContinue
    if ($now) { Write-Host ("  running now with that pid (may be a reuse): " + $now.ProcessName) }
    else { Write-Host '  no process with that pid now' }
    $hits = @()
    foreach ($l in $logs) {
        $hits += @(Select-String -Path $l.FullName -Pattern ('^\S+ ' + $p + ' ') -ErrorAction SilentlyContinue)
    }
    if ($hits.Count -eq 0) { Write-Host '  not in any winperf-mcp log' }
    else { foreach ($h in ($hits | Select-Object -First 3)) { Write-Host ("  OURS: " + $h.Filename + ": " + $h.Line.Trim()) } }
}
