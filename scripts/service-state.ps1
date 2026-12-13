# service-state.ps1 - Phase 6, Part C: one snapshot of the service's state, appended to
# build\p6-reboot.txt (git-ignored), for the reboot and sleep checks. Read-only.
#
# Run from the repository root in a normal (not elevated) PowerShell 5.1 window:
#   powershell -ExecutionPolicy Bypass -File scripts\service-state.ps1 -Label "before restart"
#
# It records: the time, the last boot time and Fast Startup, the service's state, process
# id and start mode, what the debug build's --probe-pipe finds, whether a call goes through
# the service (via_service), and the last lines of the service log.
param([string]$Label = 'snapshot')

$out = 'build\p6-reboot.txt'
function Add([string]$text) { Add-Content -Path $out -Value $text; Write-Host $text }

$os = Get-CimInstance Win32_OperatingSystem
$fast = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' -ErrorAction SilentlyContinue).HiberbootEnabled
$svc = Get-CimInstance Win32_Service -Filter "Name='winperf-mcp'"

Add ''
Add "==== $Label ===="
Add ("now:        " + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
Add ("last boot:  " + $os.LastBootUpTime.ToString('yyyy-MM-dd HH:mm:ss') + "   (Fast Startup: " + $(if ($fast -eq 1) { 'on' } else { 'off' }) + ")")
if ($null -eq $svc) {
    Add 'service:    not installed'
} else {
    Add ("service:    $($svc.State), pid $($svc.ProcessId), start $($svc.StartMode)" + $(if ($svc.DelayedAutoStart) { ' (delayed)' } else { '' }) + ", exit code $($svc.ExitCode)")
}

Add 'probe:'
$probe = & build\debug\winperf-mcp.exe --probe-pipe 2>&1
foreach ($line in $probe) { Add ("  " + $line) }

$call = node tests\oracle\call_tool.mjs build\release\winperf-mcp.exe top_processes window_seconds=1 2>&1 | Select-String '"via_service"|"elevated"'
Add ("call:       " + (($call | ForEach-Object { $_.Line.Trim() }) -join ' '))

Add 'service log (last 6 lines):'
Get-Content C:\ProgramData\winperf-mcp\logs\service.log -Tail 6 -ErrorAction SilentlyContinue | ForEach-Object { Add ("  " + $_) }
