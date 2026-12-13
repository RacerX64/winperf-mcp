# wmi_oracle.ps1 - the wmi_activity oracle (docs/ORACLE.md, "services_overview and
# wmi_activity"): our collector's counts per pid against Get-WinEvent on the same channel.
# Test-only PowerShell (D6). Run from the repository root, unelevated:
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\wmi_oracle.ps1
#
#   build\oracle-wmi-dump.json     --dump wmi minutes_back=60 (every host and client, up to
#                                  the collector's caps), with its query_utc
#   build\oracle-wmi-events.json   Get-WinEvent from (query_utc - 60 min) to now: one row per
#                                  event, {id, pid, utc}, the pid taken from the field the
#                                  collector uses (5857 ProcessID, 5858 ClientProcessId,
#                                  5859-5861 ProcessID), read by name from the event XML
#
# The oracle window starts exactly where the dump's did, and ends after it, so an event the
# oracle has and the dump lacks can only be newer than the dump's query_utc.
# This file is ASCII only (PowerShell 5.1 reads a BOM-less script as ANSI).

param([string]$Exe = 'build\release\winperf-mcp.exe', [int]$Minutes = 60)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Continue'

Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + " --dump wmi minutes_back=$Minutes")
& $Exe --dump wmi "minutes_back=$Minutes" | Set-Content -Encoding UTF8 'build\oracle-wmi-dump.json'
$dump = Get-Content -Raw 'build\oracle-wmi-dump.json' | ConvertFrom-Json
$start = ([datetime]::Parse($dump.query_utc)).ToUniversalTime().AddMinutes(-$Minutes)

Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + ' Get-WinEvent from ' + $start.ToString('o'))
$field = @{ 5857 = 'ProcessID'; 5858 = 'ClientProcessId'; 5859 = 'ProcessID'; 5860 = 'ProcessID'; 5861 = 'ProcessID' }
$rows = Get-WinEvent -FilterHashtable @{ LogName = 'Microsoft-Windows-WMI-Activity/Operational'; StartTime = $start.ToLocalTime() } -ErrorAction SilentlyContinue |
    Where-Object { $field.ContainsKey($_.Id) } |
    ForEach-Object {
        $x = [xml]$_.ToXml()
        $name = $field[$_.Id]
        $procId = $null
        foreach ($n in $x.Event.UserData.FirstChild.ChildNodes) { if ($n.LocalName -eq $name) { $procId = [int64]$n.InnerText } }
        [pscustomobject]@{ id = $_.Id; pid = $procId; utc = $_.TimeCreated.ToUniversalTime().ToString('o') }
    }
@($rows) | ConvertTo-Json | Set-Content -Encoding UTF8 'build\oracle-wmi-events.json'
Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + " done: $(@($rows).Count) events; build\oracle-wmi-*.json")
