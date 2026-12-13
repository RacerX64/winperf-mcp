# compare_events.ps1 - Phase 2: event log groups from `winperf-mcp --dump events` against
# Get-WinEvent (docs/ORACLE.md).
#
# Runs unattended. Exit code 0 = pass, 1 = a limit was exceeded.
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_events.ps1
#
# The dump reports the moment it queried (query_filetime). The oracle asks Get-WinEvent for
# exactly [query time - minutes_back, query time], groups by log + provider + event id, and
# compares, for every group the dump reported: the count, the newest event's time and
# level, and the newest event's message after the same cleaning rules the server applies.
param(
    [string]$Exe = 'build\release\winperf-mcp.exe',
    [int]$MinutesBack = 120,
    [string]$Report = 'build\oracle-events.txt'
)

. "$PSScriptRoot\OracleCommon.ps1"
Set-Location (Join-Path $PSScriptRoot '..\..')
if (-not (Test-Path $Exe)) { throw "not found: $Exe (build first)" }
$Exe = (Resolve-Path $Exe).Path

# Limits from docs/ORACLE.md, "Tolerances".
$CountFloor = 2; $CountRel = 0.01
$TimeMs = 1
$MessageShare = 0.90

# The server's message rules (src/core/text.c, text_clean; COLLECTOR_NOTES section 6), in
# PowerShell. Keep this file ASCII: Windows PowerShell 5.1 reads a script without a
# byte-order mark in the ANSI code page, so characters are written as regex escapes
# (\u200B), never literally.
function Get-CleanMessage([string]$Text) {
    if ($null -eq $Text) { return $null }
    $t = ($Text -replace '[\r\n\t ]+', ' ').Trim(' ')
    # No text and empty text both mean "no message" (our dump says null): compare them equal.
    if ($t.Length -eq 0) { return $null }
    $t = $t -replace '[\x00-\x1F\x7F-\x9F]', '?'
    # Invisible characters: Unicode 18.0.0 category Cf plus the Hangul fillers. Listed, not
    # \p{Cf}, because PowerShell 5.1's .NET has older Unicode data. Characters above U+FFFF
    # are surrogate pairs in a .NET string, so those are matched as pairs, first.
    $t = $t -replace '\uD804\uDCBD|\uD804\uDCCD|\uD80D[\uDC30-\uDC3F]|\uD82F[\uDCA0-\uDCA3]|\uD834[\uDD73-\uDD7A]|\uDB40\uDC01|\uDB40[\uDC20-\uDC7F]', '?'
    $t = $t -replace '[\u00AD\u0600-\u0605\u061C\u06DD\u070F\u0890-\u0891\u08E2\u115F-\u1160\u180E\u200B-\u200F\u202A-\u202E\u2060-\u2064\u2066-\u206F\u3164\uFEFF\uFFA0\uFFF9-\uFFFB]', '?'
    # Cut after 300 characters, counting a surrogate pair (an emoji, say) as one character.
    $sb = New-Object System.Text.StringBuilder
    $chars = 0; $i = 0
    while ($i -lt $t.Length -and $chars -lt 300) {
        if ([char]::IsSurrogatePair($t, $i)) { [void]$sb.Append($t, $i, 2); $i += 2 } else { [void]$sb.Append($t[$i]); $i++ }
        $chars++
    }
    return $sb.ToString()
}

function Get-SeverityName([int]$Level) {
    switch ($Level) { 1 { 'critical' } 2 { 'error' } 3 { 'warning' } default { 'info' } }
}

$out = Join-Path $env:TEMP 'wp-oracle-events.json'
$err = Join-Path $env:TEMP 'wp-oracle-events.err'
$p = Start-Dump $Exe @('events', "minutes_back=$MinutesBack", 'severity=info', 'logs=System,Application', 'top_n=50') $out $err
$dump = Complete-Dump $p $out $err

$end = [DateTime]::FromFileTimeUtc([int64]$dump.query_filetime)
$start = $end.AddMinutes(-$MinutesBack)
Write-OracleLine ("query window {0:yyyy-MM-ddTHH:mm:ss.fffZ} .. {1:yyyy-MM-ddTHH:mm:ss.fffZ}; winperf-mcp scanned {2} events, {3} groups, showing {4}" -f
    $start, $end, $dump.events_scanned, $dump.group_count, @($dump.groups).Count)

# Oracle: every event in the window, newest first, grouped the same way.
$oracle = @{}
foreach ($log in @('System', 'Application')) {
    $events = @(Get-WinEvent -FilterHashtable @{ LogName = $log; StartTime = $start.ToLocalTime(); EndTime = $end.ToLocalTime() } -ErrorAction SilentlyContinue)
    Write-OracleLine ("oracle: {0} events in {1}" -f $events.Count, $log)
    foreach ($e in $events) {
        $key = "$log|$($e.ProviderName)|$($e.Id)"
        if ($oracle.ContainsKey($key)) { $oracle[$key].Count++ }
        else { $oracle[$key] = [pscustomobject]@{ Count = 1; Newest = $e } }   # first seen = newest
    }
}

$countFail = @(); $timeFail = @(); $levelFail = @(); $msgMismatch = @(); $msgCompared = 0; $missing = @()
foreach ($g in $dump.groups) {
    $key = "$($g.log)|$($g.provider)|$($g.event_id)"
    if (-not $oracle.ContainsKey($key)) { $missing += $key; continue }
    $o = $oracle[$key]
    $tol = Get-Tolerance $o.Count $CountFloor $CountRel
    if ([math]::Abs($g.count - $o.Count) -gt $tol) { $countFail += "$key : ours $($g.count), oracle $($o.Count) (limit +/-$tol)" }
    $ourLast = [DateTime]::Parse($g.last_utc, [Globalization.CultureInfo]::InvariantCulture, [Globalization.DateTimeStyles]::AdjustToUniversal)
    $oracleLast = $o.Newest.TimeCreated.ToUniversalTime()
    $diffMs = [math]::Abs(($ourLast - $oracleLast).TotalMilliseconds)
    if ($diffMs -gt $TimeMs) { $timeFail += "$key : newest ours $($g.last_utc), oracle $($oracleLast.ToString('yyyy-MM-ddTHH:mm:ss.fffZ'))" }
    if ($g.level -ne (Get-SeverityName ([int]$o.Newest.Level))) { $levelFail += "$key : ours $($g.level), oracle level $($o.Newest.Level)" }
    $oracleMsg = Get-CleanMessage $o.Newest.Message
    if ($null -ne $g.sample_message -or $null -ne $oracleMsg) {
        $msgCompared++
        if ($g.sample_message -ne $oracleMsg) {
            $ours = if ($null -eq $g.sample_message) { '(none)' } else { $g.sample_message.Substring(0, [math]::Min(80, $g.sample_message.Length)) }
            $theirs = if ($null -eq $oracleMsg) { '(none)' } else { $oracleMsg.Substring(0, [math]::Min(80, $oracleMsg.Length)) }
            $msgMismatch += "$key :`n          ours   $ours`n          oracle $theirs"
        }
    }
}

Write-OracleLine ''
$n = @($dump.groups).Count
Write-OracleCheck ($missing.Count -eq 0) "every reported group exists in the oracle ($($missing.Count) missing)"
$missing | ForEach-Object { Write-OracleLine "      $_" }
Write-OracleCheck ($countFail.Count -eq 0) "group counts: $n compared, $($countFail.Count) outside the limit"
$countFail | ForEach-Object { Write-OracleLine "      $_" }
Write-OracleCheck ($timeFail.Count -eq 0) "newest event time: $($timeFail.Count) of $n differ by more than $TimeMs ms"
$timeFail | ForEach-Object { Write-OracleLine "      $_" }
Write-OracleCheck ($levelFail.Count -eq 0) "newest event level: $($levelFail.Count) of $n differ"
$levelFail | ForEach-Object { Write-OracleLine "      $_" }
$share = if ($msgCompared -gt 0) { ($msgCompared - $msgMismatch.Count) / $msgCompared } else { 1 }
Write-OracleCheck ($share -ge $MessageShare) ("sample messages: {0} of {1} identical after cleaning ({2:P0}; limit {3:P0})" -f
    ($msgCompared - $msgMismatch.Count), $msgCompared, $share, $MessageShare)
$msgMismatch | Select-Object -First 10 | ForEach-Object { Write-OracleLine "      $_" }
Write-OracleLine ("collector cost: {0} ms ({1} us)" -f $dump.cost_ms, $dump.cost_us)

Save-OracleReport $Report
if ($script:OracleFailures -gt 0) { Write-Host "events oracle: FAILED"; exit 1 }
Write-Host "events oracle: passed"
exit 0
