# services_oracle.ps1 - the services_overview oracle (docs/ORACLE.md, "services_overview").
# Run once unelevated and once elevated, from the repository root; test-only PowerShell (D6).
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\services_oracle.ps1 -Label user
#   powershell -ExecutionPolicy Bypass -File tests\oracle\services_oracle.ps1 -Label admin
#
# The tool (every service: filter=all) and the two oracles run back to back:
#   build\oracle-svc-tool-<label>.json   services_overview filter=all top_n=200 window_seconds=1
#   build\oracle-svc-dump-<label>.json   --dump services: every service, with the same collector
#                                        (the tool keeps top_n at 200; owner's decision 2026-11-28)
#   build\oracle-svc-get-<label>.json    Get-Service: Name, Status, StartType
#   build\oracle-svc-cim-<label>.json    Win32_Service: Name, State, StartMode, DelayedAutoStart,
#                                        ProcessId, PathName (PathName may hold arguments: build\
#                                        is not committed)

param([string]$Label = 'user', [string]$Exe = 'build\release\winperf-mcp.exe')

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Continue'

# The label must match the window: an 'admin' run in an unelevated window would overwrite the
# elevated files with unelevated data (it happened once, 2026-11-28).
$id = [Security.Principal.WindowsIdentity]::GetCurrent()
$admin = (New-Object Security.Principal.WindowsPrincipal $id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (($Label -eq 'admin') -ne $admin) {
    Write-Host "Label '$Label' does not match this window (elevated: $admin). Use -Label admin only in an elevated window." -ForegroundColor Red
    exit 1
}

Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + ' services_overview')
node tests\oracle\call_tool.mjs $Exe services_overview filter=all top_n=200 window_seconds=1 | Set-Content -Encoding UTF8 "build\oracle-svc-tool-$Label.json"
Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + ' --dump services (every service: the tool stops at top_n 200)')
& $Exe --dump services | Set-Content -Encoding UTF8 "build\oracle-svc-dump-$Label.json"
Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + ' Get-Service')
Get-Service | Select-Object Name, @{ n = 'Status'; e = { [string]$_.Status } }, @{ n = 'StartType'; e = { [string]$_.StartType } } |
    ConvertTo-Json | Set-Content -Encoding UTF8 "build\oracle-svc-get-$Label.json"
Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + ' Win32_Service')
Get-CimInstance Win32_Service | Select-Object Name, State, StartMode, DelayedAutoStart, ProcessId, PathName |
    ConvertTo-Json | Set-Content -Encoding UTF8 "build\oracle-svc-cim-$Label.json"
Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + " done: build\oracle-svc-*-$Label.json")
