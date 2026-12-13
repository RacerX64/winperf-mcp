# etw-sessions-with-provider.ps1 - list the running trace sessions that have one provider enabled
# (default: Microsoft-Windows-Kernel-Process). Read-only: it runs `logman query -ets` and
# `logman query <session> -ets`, and changes nothing.
#
# Why (Phase 7 Step 0, COLLECTOR_NOTES 20): Learn, Logging Mode Constants, says that without
# EVENT_TRACE_INDEPENDENT_SESSION_MODE, an event that cannot be published to one of the sessions a
# provider is enabled to is published to none of them. Every other session with Kernel-Process
# enabled can therefore make ours lose events. This lists them, with their buffer figures.
#
# Run it ELEVATED from the repository root (some sessions can only be queried by administrators):
#   powershell -ExecutionPolicy Bypass -File scripts\etw-sessions-with-provider.ps1
#
# This file is ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark
# as ANSI, so a non-ASCII character would be misread (Phase 2 lesson).

param(
    [string]$ProviderGuid = "22FB2CD6-0E7B-422B-A0C7-2FAD1FD0E716"
)

$ErrorActionPreference = "Continue"
$names = @()
foreach ($line in (logman query -ets)) {
    # "<name>   Trace   Running"; a long name may be followed by a single space only
    if ($line -match '^(.*?)\s+Trace\s+Running\s*$') { $names += $Matches[1].Trim() }
}
Write-Host ("{0} running trace sessions; with provider {{{1}}}:" -f $names.Count, $ProviderGuid) -ForegroundColor Yellow
$found = 0
foreach ($n in $names) {
    $detail = logman query "$n" -ets 2>&1 | Out-String
    if ($detail -match [regex]::Escape($ProviderGuid)) {
        $found++
        $size = if ($detail -match 'Buffer Size:\s+(\d+)') { $Matches[1] } else { "?" }
        $lost = if ($detail -match 'Buffers Lost:\s+(\d+)') { $Matches[1] } else { "?" }
        $mode = if ($detail -match 'File Mode:\s+(.+)') { $Matches[1].Trim() } else { "?" }
        $kw = if ($detail -match [regex]::Escape($ProviderGuid) + '[\s\S]*?KeywordsAny:\s+(\S+)') { $Matches[1] } else { "?" }
        "  {0}   (buffer {1} KiB, buffers lost {2}, mode {3}, keywords any {4})" -f $n, $size, $lost, $mode, $kw | Write-Host
    }
}
Write-Host "$found session(s) found." -ForegroundColor Yellow
