# check_cmdline_tool.ps1 - Phase 9, Issue #4: call process_detail with include_command_line
# for one pid and print what matters, without the text unless -ShowText is given (use it only
# for processes whose command line is not secret, such as audiodg.exe).
#
# Usage (Windows PowerShell 5.1, repository root, the service installed from the same build):
#   powershell -ExecutionPolicy Bypass -File tests\oracle\check_cmdline_tool.ps1 -Exe build\release\winperf-mcp.exe -ProcessId 1234
#   powershell -ExecutionPolicy Bypass -File tests\oracle\check_cmdline_tool.ps1 -Exe build\release\winperf-mcp.exe -ProcessId 1234 -ShowText
#   ... -Without   (the same call without the input: should run in the service, with no command_line)
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][int]$ProcessId,
    [switch]$ShowText,
    [switch]$Without
)

$callArgs = @("tests\oracle\call_tool.mjs", $Exe, "process_detail", "pid=$ProcessId", "window_seconds=1")
if (-not $Without) { $callArgs += "include_command_line=true" }
$raw = & node @callArgs
if ($LASTEXITCODE -ne 0) { Write-Host "the call failed (exit $LASTEXITCODE)"; exit 1 }
$r = ($raw -join "`n") | ConvertFrom-Json
$d = $r.data
$hasField = $null -ne ($d.PSObject.Properties | Where-Object { $_.Name -eq "command_line" })
Write-Host "pid $($d.pid) $($d.name): via_service $($r.via_service), elevated $($r.elevated), truncated $($r.truncated)"
Write-Host "command_line present: $hasField"
if ($hasField) {
    if ($null -eq $d.command_line) { Write-Host "command_line: null" }
    else {
        Write-Host "command_line: $($d.command_line.Length) characters (after cleaning and the cut)"
        if ($ShowText) { Write-Host "text: [$($d.command_line)]" }
    }
    Write-Host "command_line_chars: $(if ($null -eq $d.command_line_chars) { 'null' } else { $d.command_line_chars })"
}
Write-Host "image_path null: $($null -eq $d.image_path)"
foreach ($e in $r.degraded) { Write-Host ("degraded: [{0}] {1}" -f ($e.fields -join ", "), $e.reason) }
