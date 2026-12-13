# procev-check.ps1 - Phase 7 PC checks of process events (DESIGN.md D20; build\p7-design.md
# section 12.5; owner 2026-12-02). Read-only helpers, except Invoke-Burst, which starts short
# cmd.exe processes. Load it into a PowerShell window (normal or elevated) with:
#
#   . .\scripts\procev-check.ps1
#
#   Get-PevState                the service's process-event state (server_info, from its greeting)
#   Show-Pev [-Minutes 2]       history metric=processes: process_events, periods, buckets
#   $t = Invoke-Burst 200       start 200 cmd.exe (exit codes 1-255), wait, keep Windows' own view
#   Compare-Burst $t            the listed cmd.exe rows against Windows' view (GetProcessTimes)
#
# Windows' view comes from System.Diagnostics.Process (StartTime, ExitTime: GetProcessTimes;
# ExitCode: GetExitCodeProcess), held open by -PassThru until the process has exited.

$script:Exe = Join-Path $PSScriptRoot '..\build\release\winperf-mcp.exe'
$script:Meta = '"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28",' +
               '"io.modelcontextprotocol/clientCapabilities":{},' +
               '"io.modelcontextprotocol/clientInfo":{"name":"procev-check","version":"1"}}'

function Invoke-Tool([string]$Name, [string]$ArgsJson = '{}') {
    $req = '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"' + $Name + '","arguments":' +
           $ArgsJson + ',' + $script:Meta + '}}'
    $r = $req | & $script:Exe 2>$null | ConvertFrom-Json
    if ($r.result.isError) { throw ($r.result.content | ForEach-Object { $_.text }) -join ' ' }
    return $r.result.structuredContent
}

function ConvertTo-Utc([string]$Iso) {
    if (-not $Iso) { return $null }
    return [datetime]::Parse($Iso, [Globalization.CultureInfo]::InvariantCulture,
                             [Globalization.DateTimeStyles]::RoundtripKind).ToUniversalTime()
}

function Get-PevState {
    $s = (Invoke-Tool 'server_info').data.service
    "service: $($s.state), pid $($s.pid)"
    $s.process_events | ConvertTo-Json -Depth 4
}

function Get-PevHistory([int]$Minutes = 2, [int]$Buckets = 4) {
    return (Invoke-Tool 'history' ('{"metric":"processes","minutes_back":' + $Minutes + ',"buckets":' + $Buckets + '}')).data
}

function Show-Pev([int]$Minutes = 2, [int]$Buckets = 4) {
    $d = Get-PevHistory $Minutes $Buckets
    $pe = $d.process_events
    "source $($pe.source); complete_through $($pe.complete_through_utc) $($pe.complete_through_reason)"
    "last cross-check $($pe.last_cross_check_utc); oldest event $($pe.oldest_event_utc)"
    "lost (window) $($pe.events_lost_at_least); late since start $($pe.late_events_since_start); periods $(@($pe.periods).Count)$(if ($pe.periods_more) { ' (more)' })"
    foreach ($p in @($pe.periods)) {
        "  period $($p.kind) $($p.from_utc) -> $($p.to_utc) causes [$($p.causes -join ',')] win_error $($p.win_error) lost $($p.lost_at_least) $($p.unread -join '; ')"
    }
    "events_total $($d.events_total), listed $($d.events_shown)"
    $d.buckets | Select-Object start_utc, starts, exits, counts_exact | Format-Table | Out-String
}

function Invoke-Burst([int]$Count = 200) {
    $started = Get-Date
    $procs = 1..$Count | ForEach-Object {
        Start-Process cmd.exe -ArgumentList '/c', "exit $($_ % 255 + 1)" -WindowStyle Hidden -PassThru
    }
    $procs | ForEach-Object { $_.WaitForExit() }
    "started $Count processes in $([math]::Round(((Get-Date) - $started).TotalSeconds, 1)) s" | Write-Host
    $procs | ForEach-Object {
        [pscustomobject]@{ pid = $_.Id; exit_code = $_.ExitCode;
                           start = $_.StartTime.ToUniversalTime(); exit = $_.ExitTime.ToUniversalTime() }
    }
}

function Compare-Burst($Truth, [int]$Minutes = 3) {
    $d = Get-PevHistory $Minutes 6
    $byPid = @{}
    foreach ($t in $Truth) { $byPid[[int]$t.pid] = $t }
    $listed = @($d.events | Where-Object { $_.name -eq 'cmd.exe' -and $byPid.ContainsKey([int]$_.pid) })
    $codeOk = 0; $bothEtw = 0; $worstStart = 0.0; $worstExit = 0.0
    foreach ($e in $listed) {
        $t = $byPid[[int]$e.pid]
        if ($e.exit_code -eq $t.exit_code) { $codeOk++ }
        if ($e.start_source -eq 'etw' -and $e.exit_source -eq 'etw') { $bothEtw++ }
        $ds = [math]::Abs(((ConvertTo-Utc $e.started_utc) - $t.start).TotalMilliseconds)
        if ($ds -gt $worstStart) { $worstStart = $ds }
        if ($e.exited_utc) {
            $dx = [math]::Abs(((ConvertTo-Utc $e.exited_utc) - $t.exit).TotalMilliseconds)
            if ($dx -gt $worstExit) { $worstExit = $dx }
        }
    }
    $starts = ($d.buckets | Measure-Object starts -Sum).Sum
    $exits = ($d.buckets | Measure-Object exits -Sum).Sum
    "burst: $(@($Truth).Count) processes; history ($Minutes min): starts $starts, exits $exits (all processes), events_total $($d.events_total)"
    "listed burst rows: $($listed.Count) (the newest 30 of everything are listed)"
    "  exit code equal to Windows': $codeOk of $($listed.Count); start and exit both from etw: $bothEtw"
    "  largest difference from GetProcessTimes: start $worstStart ms, exit $worstExit ms"
    "source $($d.process_events.source); periods $(@($d.process_events.periods).Count); lost $($d.process_events.events_lost_at_least)"
}
