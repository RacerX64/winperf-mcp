# compare_installs.ps1 - what one install of winperf-mcp answers, in counts (Phase 14, the
# measured table of "what an install for the AI assistant only can and cannot do, against one
# with the service"; build\p14-batch3.md).
#
# One run looks at one state of one PC. It starts the installed program as an AI app would
# (--stdio), asks which tools it lists, calls each tool once with fixed arguments, and writes
# what came back as COUNTS ONLY: answered or not, where the answer was produced (via_service),
# how many degraded[] entries by reason, and for every field of the answer how often it held a
# value and how often null. No process name, path, account or address is written: field names
# come from the tool's own schema, and a key that is not a plain field name is written {key}.
#
# What a degraded[] reason can hold (searched in the source on 2026-12-12, accepted by the
# design reviewer). A reason is the program's own sentence: fixed words, the name of the
# Windows call that failed, a counter's path, a status name, and numbers. No reason was found
# that carries the name of a program, a service, a network adapter or a drive model. Three
# carry something taken from the PC, none of it a name:
#   - "<X:\> left out: GetDiskFreeSpaceExW failed ..." and "<X:\> label and file system:
#     GetVolumeInformationW failed ..." (src\tools\snapshot_sections.c): a volume's root. Both
#     are withheld whole by the rule below: nothing with a backslash is written, with no
#     exception for a drive letter.
#   - "DXGI lists no adapter with LUID ..." (src\tools\gpu_activity.c): the adapter's locally
#     unique ID, a number Windows makes up at each start. Folded to N below.
# (When the graphics card vendor's library refuses a query, the reason carries that library's
# own name for the error: the vendor's fixed text, nothing about this PC.)
# That was a search of the source for where reasons are built, not a reading of every call
# site, and a search can miss something. So a result file is read by a person before any
# reason or number from it goes into a tracked page.
#
# It enables nothing and changes nothing on the PC. It does not pass --enable-ping, never
# calls network_latency (which sends packets) and only reports whether that tool is listed.
# It needs nothing but Windows PowerShell 5.1: no Node.js, so it can run on a PC that has only
# the installed program.
#
# Usage, from the repository root (Windows PowerShell 5.1):
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_installs.ps1
#       one run, the program as it is installed. Writes build\p14-compare\<state>.json and .txt
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_installs.ps1 -NoService
#       the same program told not to use the service (a rehearsal of an install without it)
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_installs.ps1 -Compare build\p14-compare\with-service.json,build\p14-compare\no-service.json
#       the two runs side by side: what differs
#   -Exe <path>   another copy of the program; -Out <folder> another folder for the results.

param(
    [string]$Exe = '',
    [string]$Out = 'build\p14-compare',
    [switch]$NoService,
    [string[]]$Compare = @()
)

# Before anything else: where a Windows policy restricts unsigned scripts, PowerShell runs them
# in a mode that cannot start a program and talk to it. Say so, and stop.
if ($ExecutionContext.SessionState.LanguageMode -ne 'FullLanguage') {
    Write-Host "PowerShell runs this script in '$($ExecutionContext.SessionState.LanguageMode)' mode (a Windows policy, for example Smart App Control, restricts scripts that are not signed). In that mode a script cannot start a program and talk to it, so nothing was measured. Nothing was changed."
    exit 3
}

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

function Say([string]$Text) {
    Write-Host $Text
    [void]$script:Lines.Add($Text)
}
$script:Lines = New-Object System.Collections.Generic.List[string]

# ---- comparing two saved runs ---------------------------------------------------------------
if ($Compare.Count -gt 0) {
    $files = @($Compare | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
    if ($files.Count -ne 2) { Write-Host 'give -Compare two files: first.json,second.json'; exit 2 }
    foreach ($f in $files) { if (-not (Test-Path -LiteralPath $f)) { Write-Host "no such file: $f (run the script once in each state first)"; exit 2 } }
    $a = Get-Content -Raw -LiteralPath $files[0] | ConvertFrom-Json
    $b = Get-Content -Raw -LiteralPath $files[1] | ConvertFrom-Json
    Say "A: $($a.state)   (service: $($a.service_state); process events: $($a.process_events_state); tools listed: $($a.tools_listed); network_latency listed: $($a.network_latency_listed))"
    Say "B: $($b.state)   (service: $($b.service_state); process events: $($b.process_events_state); tools listed: $($b.tools_listed); network_latency listed: $($b.network_latency_listed))"
    Say "A was run $($a.run_utc); B was run $($b.run_utc). Counts only."
    Say 'The two runs are moments apart on a PC that is doing other things: a difference of a few rows in a long list can be the moment, not the install.'
    Say ''
    $bCalls = @{}
    foreach ($c in @($b.calls)) { $bCalls[[string]$c.label] = $c }
    foreach ($ca in @($a.calls)) {
        $label = [string]$ca.label
        if (-not $bCalls.ContainsKey($label)) { Say "$label`: in A only"; continue }
        $cb = $bCalls[$label]
        Say "$label"
        Say "    answered: A $($ca.outcome) | B $($cb.outcome)"
        if ($ca.outcome -eq 'answered' -or $cb.outcome -eq 'answered') {
            Say "    via_service: A $($ca.via_service) | B $($cb.via_service);   elevated: A $($ca.elevated) | B $($cb.elevated);   cost_ms: A $($ca.cost_ms) | B $($cb.cost_ms)"
            Say "    degraded entries: A $($ca.degraded_count) | B $($cb.degraded_count)"
            foreach ($side in @(@('A', $ca), @('B', $cb))) {
                foreach ($d in @($side[1].degraded)) { if ($null -ne $d) { Say "        $($side[0]): $($d.times) x $($d.reason)   [$($d.fields) field(s)]" } }
            }
        }
        if ($ca.outcome -ne 'answered' -or $cb.outcome -ne 'answered') {
            if ($ca.outcome -eq 'answered') { Say "    fields: not compared, B gave no answer (A's answer had $(@($ca.fields).Count) fields)" }
            elseif ($cb.outcome -eq 'answered') { Say "    fields: not compared, A gave no answer (B's answer had $(@($cb.fields).Count) fields)" }
            continue
        }
        $pathsA = @{}
        $pathsB = @{}
        foreach ($f in @($ca.fields)) { if ($null -ne $f) { $pathsA[[string]$f.path] = $f } }
        foreach ($f in @($cb.fields)) { if ($null -ne $f) { $pathsB[[string]$f.path] = $f } }
        $differ = 0
        # lists that were empty, or not there, in one run only: said once, their fields skipped
        $skip = @()
        foreach ($path in @(@($pathsA.Keys) + @($pathsB.Keys) | Sort-Object -Unique)) {
            $ea = -1; if ($pathsA.ContainsKey($path)) { $ea = [int]$pathsA[$path].elements }
            $eb = -1; if ($pathsB.ContainsKey($path)) { $eb = [int]$pathsB[$path].elements }
            if (($ea -gt 0 -and $eb -le 0) -or ($eb -gt 0 -and $ea -le 0)) {
                $wa = "$ea element(s)"; if ($ea -lt 0) { if ($pathsA.ContainsKey($path)) { $wa = 'null' } else { $wa = 'not there' } }
                $wb = "$eb element(s)"; if ($eb -lt 0) { if ($pathsB.ContainsKey($path)) { $wb = 'null' } else { $wb = 'not there' } }
                $inside = $false
                foreach ($s in $skip) { if ($path.StartsWith($s)) { $inside = $true } }
                if (-not $inside) { Say "    $path`: a list with $wa in A | $wb in B (its fields are not compared)"; $differ++ }
                $skip += ($path + '[]')
            }
        }
        foreach ($path in @(@($pathsA.Keys) + @($pathsB.Keys) | Sort-Object -Unique)) {
            $inside = $false
            foreach ($s in $skip) { if ($path.StartsWith($s)) { $inside = $true } }
            if ($inside) { continue }
            if ($pathsA.ContainsKey($path) -and $pathsB.ContainsKey($path)) {
                $f = $pathsA[$path]
                $g = $pathsB[$path]
                $ta = [int]$f.nulls + [int]$f.filled
                $tb = [int]$g.nulls + [int]$g.filled
                $sa = 0.0; if ($ta -gt 0) { $sa = [int]$f.nulls / $ta }
                $sb = 0.0; if ($tb -gt 0) { $sb = [int]$g.nulls / $tb }
                if ([Math]::Abs($sa - $sb) -ge 0.005) { Say "    $path`: null in A $($f.nulls) of $ta | in B $($g.nulls) of $tb"; $differ++ }
            } elseif ($pathsA.ContainsKey($path)) {
                $f = $pathsA[$path]
                Say "    $path`: in A only ($([int]$f.nulls + [int]$f.filled) time(s))"; $differ++
            } else {
                $g = $pathsB[$path]
                Say "    $path`: in B only ($([int]$g.nulls + [int]$g.filled) time(s))"; $differ++
            }
        }
        if ($differ -eq 0) { Say '    fields: no field differs in how often it is null' }
    }
    $report = Join-Path (Split-Path -Parent (Resolve-Path -LiteralPath $files[0]).Path) 'comparison.txt'
    [System.IO.File]::WriteAllLines($report, $script:Lines)
    Write-Host ''
    Write-Host "written to $report"
    exit 0
}

# ---- which program -------------------------------------------------------------------------
if (-not $Exe) {
    $pf = Join-Path $env:ProgramFiles 'winperf-mcp\winperf-mcp.exe'
    $user = Join-Path $env:LOCALAPPDATA 'Programs\winperf-mcp\winperf-mcp.exe'
    if (Test-Path -LiteralPath $pf) { $Exe = $pf } elseif (Test-Path -LiteralPath $user) { $Exe = $user }
    else { Write-Host 'no installed winperf-mcp.exe was found (Program Files, or your Programs folder); give -Exe <path>'; exit 2 }
}
if (-not (Test-Path -LiteralPath $Exe)) { Write-Host 'the program named with -Exe is not there'; exit 2 }
$where = 'another place (-Exe)'
if ($Exe -like (Join-Path $env:ProgramFiles '*')) { $where = 'Program Files' }
elseif ($Exe -like (Join-Path $env:LOCALAPPDATA 'Programs\*')) { $where = 'your Programs folder' }

# ---- talking to it: one JSON-RPC message a line, as an AI app does ---------------------------
# The requests of one start are written to a temporary file, and the program reads them from
# it through cmd's "<". They are not sent through this shell: Windows PowerShell 5.1 writes a
# byte order mark into a started program's input, at the moment it starts it, when the
# console's code page is UTF-8 (65001), and the program then refuses the first message.
# (Seen with scripts\package-bundle.ps1 in CI run 49652969746 and on the owner's PC after
# "chcp 65001", 2026-12-15. Writing bytes to the stream itself, as this script did before,
# comes too late.) The file is made in the account's temporary folder and removed afterwards.
# So there is no open conversation: a start gets all its requests at once, and the calls that
# need an earlier answer (a process to look at, found by find_processes) go in a second start.
$script:ProgramArguments = '--stdio --no-log-file --log-level error'
if ($NoService) { $script:ProgramArguments += ' --no-service' }

function Message([int]$Id, [string]$Method, $Params) {
    return (@{ jsonrpc = '2.0'; id = $Id; method = $Method; params = $Params } | ConvertTo-Json -Compress -Depth 8)
}

function Plan([string]$Label, [string]$Tool, [hashtable]$Arguments) {
    return @{ Label = $Label; Tool = $Tool; Arguments = $Arguments; Id = 0 }
}

# One start of the program: initialize (id 1), tools/list (id 2), then the planned calls
# (ids from 3). Returns the replies by id.
function Run-Start([int]$Number, $Planned) {
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add((Message 1 'initialize' @{ protocolVersion = '2025-11-25'; capabilities = @{}; clientInfo = @{ name = 'compare-installs'; version = '1' } }))
    $lines.Add('{"jsonrpc":"2.0","method":"notifications/initialized"}')
    $lines.Add((Message 2 'tools/list' @{}))
    $id = 3
    foreach ($c in $Planned) {
        $c.Id = $id
        $lines.Add((Message $id 'tools/call' @{ name = $c.Tool; arguments = $c.Arguments }))
        $id++
    }
    $inFile = [System.IO.Path]::GetTempFileName()
    try {
        if ("$Exe$inFile" -match '["%]') { throw 'a path holds a quotation mark or a percent sign, and the program cannot be given its requests from a file' }
        [System.IO.File]::WriteAllBytes($inFile, [System.Text.Encoding]::ASCII.GetBytes(($lines -join "`n") + "`n"))
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $env:ComSpec
        $psi.Arguments = '/d /s /c ""' + $Exe + '" ' + $script:ProgramArguments + ' < "' + $inFile + '""'
        $psi.UseShellExecute = $false
        $psi.RedirectStandardInput = $false
        $psi.RedirectStandardOutput = $true
        $psi.CreateNoWindow = $true
        $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
        $proc = [System.Diagnostics.Process]::Start($psi)
        $outTask = $proc.StandardOutput.ReadToEndAsync()
        if (-not $proc.WaitForExit(300000)) {
            try { $proc.Kill() } catch { }
            throw "start $Number`: the program did not end within 300 s"
        }
        $proc.WaitForExit()
        $replies = @{}
        foreach ($line in ($outTask.Result -split "`r?`n")) {
            if ($line.Length -eq 0) { continue }
            $msg = $null
            try { $msg = $line | ConvertFrom-Json } catch { continue }
            if ($null -ne $msg -and ($msg.PSObject.Properties.Name -contains 'id') -and $null -ne $msg.id) { $replies[[int]$msg.id] = $msg }
        }
        if (-not $replies.ContainsKey(1) -or -not (Has $replies[1] 'result')) { throw "start $Number`: the program did not answer initialize" }
        return $replies
    } finally {
        if (Test-Path -LiteralPath $inFile) { Remove-Item -LiteralPath $inFile -Force -ErrorAction SilentlyContinue }
    }
}

function Has($Object, [string]$Name) {
    return ($null -ne $Object) -and ($Object -is [System.Management.Automation.PSCustomObject]) -and ($Object.PSObject.Properties.Name -contains $Name)
}

# ---- the census of one answer: per field, how often a value and how often null ----------------
function Walk($Node, [string]$Path) {
    if ($null -eq $Node) {
        if (-not $script:Census.ContainsKey($Path)) { $script:Census[$Path] = @(0, 0) }
        $script:Census[$Path][0]++
        return
    }
    if ($Node -is [System.Array]) {
        # the list itself counts as a value, and its elements are counted, so that a list that
        # happened to be empty in one run is not read as fields that are missing
        if (-not $script:Census.ContainsKey($Path)) { $script:Census[$Path] = @(0, 0) }
        $script:Census[$Path][1]++
        if (-not $script:Elements.ContainsKey($Path)) { $script:Elements[$Path] = 0 }
        $script:Elements[$Path] += $Node.Count
        foreach ($element in $Node) { Walk $element ($Path + '[]') }
        return
    }
    if ($Node -is [System.Management.Automation.PSCustomObject]) {
        foreach ($prop in $Node.PSObject.Properties) {
            $key = $prop.Name
            if ($key -notmatch '^[A-Za-z_][A-Za-z0-9_]*$') { $key = '{key}' }
            Walk $prop.Value ($Path + '.' + $key)
        }
        return
    }
    if (-not $script:Census.ContainsKey($Path)) { $script:Census[$Path] = @(0, 0) }
    $script:Census[$Path][1]++
}

# What one planned call's reply held, as counts. $Start is the start it was sent in.
function Record-Call([int]$Start, $Planned, $Replies) {
    $Label = [string]$Planned.Label
    $entry = [ordered]@{ label = $Label; tool = [string]$Planned.Tool; start = $Start; outcome = ''; via_service = $null; elevated = $null; cost_ms = $null
                         truncated = $null; degraded_count = 0; degraded = @(); fields = @() }
    $reply = $null
    if ($Replies.ContainsKey([int]$Planned.Id)) { $reply = $Replies[[int]$Planned.Id] }
    if ($null -eq $reply) {
        $entry.outcome = 'no reply (the program ended first)'
    } elseif (Has $reply 'error') {
        $entry.outcome = 'protocol error (text not shown)'
    } elseif ((Has $reply.result 'isError') -and $reply.result.isError) {
        $text = ''
        if ((Has $reply.result 'content') -and @($reply.result.content).Count -gt 0) { $text = [string]@($reply.result.content)[0].text }
        # the history tool's own sentences name nothing of this PC: their first sentence is kept
        if ($text -match '^history (needs|is not available)[^.]*\.') { $entry.outcome = 'tool error: ' + $Matches[0] }
        else { $entry.outcome = "tool error ($($text.Length) characters, text not shown)" }
    } else {
        $sc = $reply.result.structuredContent
        $entry.outcome = 'answered'
        foreach ($name in 'via_service', 'elevated', 'cost_ms', 'truncated') { if (Has $sc $name) { $entry[$name] = $sc.$name } }
        $groups = [ordered]@{}
        if (Has $sc 'degraded') {
            foreach ($d in @($sc.degraded)) {
                if ($null -eq $d) { continue }
                $entry.degraded_count++
                $reason = [string]$d.reason
                # a reason is the program's own sentence (the header says what one can hold). Short
                # numbers stay (a count of services, a Windows error, a disk's number); an
                # adapter's LUID, a number of five digits or more and anything written with dots
                # between digits are folded to N; and a reason that holds a backslash or an @ (a
                # path, a volume's root, an address) is not written at all.
                if ($reason -match '[\\@]') { $reason = '(a reason holding a path or an address: not shown)' }
                else {
                    $reason = $reason -replace 'LUID \S+', 'LUID N'
                    $reason = $reason -replace '\d+(\.\d+)+', 'N'
                    $reason = $reason -replace '\d{5,}', 'N'
                    if ($reason.Length -gt 160) { $reason = $reason.Substring(0, 160) + '...' }
                }
                $count = 0
                if (Has $d 'fields') { $count = @($d.fields).Count }
                $key = "$reason|$count"
                if (-not $groups.Contains($key)) { $groups[$key] = [ordered]@{ reason = $reason; fields = $count; times = 0 } }
                $groups[$key].times++
            }
        }
        $entry.degraded = @($groups.Values)
        $script:Census = @{}
        $script:Elements = @{}
        if (Has $sc 'data') { Walk $sc.data 'data' }
        # elements: for a list, how many elements it had in all; -1 for a field that is not a list
        $entry.fields = @($script:Census.Keys | Sort-Object | ForEach-Object {
            $n = -1
            if ($script:Elements.ContainsKey($_)) { $n = $script:Elements[$_] }
            [ordered]@{ path = $_; nulls = $script:Census[$_][0]; filled = $script:Census[$_][1]; elements = $n }
        })
    }
    $nulls = 0
    foreach ($f in $entry.fields) { $nulls += $f.nulls }
    Say ("{0,-34} start {6}   {1}   via_service {2}   degraded {3}   fields {4}   nulls {5}" -f $Label, $entry.outcome, $entry.via_service, $entry.degraded_count, @($entry.fields).Count, $nulls, $Start)
    [void]$script:Calls.Add($entry)
    return $reply
}

# ---- the run --------------------------------------------------------------------------------
$script:Calls = New-Object System.Collections.Generic.List[object]
$run = [ordered]@{ state = ''; run_utc = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ'); program_in = $where; no_service_option = [bool]$NoService
                   service_state = ''; process_events_state = ''; server_version = ''; tools_listed = 0; network_latency_listed = $false; calls = @() }
# The first start: every call that needs no earlier answer, in the order they always had.
# system_snapshot's three calls come first after server_info, so "time for a first answer
# after starting" (the install guide, section 11) is measured in this start, as before.
$first = @(
    (Plan 'server_info' 'server_info' @{}),
    (Plan 'system_snapshot #1' 'system_snapshot' @{ window_seconds = 1 }),
    (Plan 'system_snapshot #2' 'system_snapshot' @{ window_seconds = 1 }),
    (Plan 'system_snapshot #3' 'system_snapshot' @{ window_seconds = 1 }),
    (Plan 'top_processes' 'top_processes' @{ window_seconds = 1; top_n = 25 }),
    # processes to look at closely, chosen by kind and not by name: this PowerShell itself, a
    # host of Windows services, Windows' session manager's client-server process, and the
    # System process (pid 4)
    (Plan 'process_detail: own' 'process_detail' @{ pid = $PID; window_seconds = 1 }),
    (Plan 'find_processes: a service host' 'find_processes' @{ name = 'svchost.exe' }),
    (Plan 'find_processes: csrss' 'find_processes' @{ name = 'csrss.exe' }),
    (Plan 'process_detail: System (pid 4)' 'process_detail' @{ pid = 4; window_seconds = 1 }),
    (Plan 'cpu_core_activity' 'cpu_core_activity' @{ window_seconds = 1 }),
    (Plan 'gpu_activity' 'gpu_activity' @{ window_seconds = 1 }),
    (Plan 'disk_net_activity' 'disk_net_activity' @{ window_seconds = 1 }),
    (Plan 'recent_events' 'recent_events' @{}),
    (Plan 'startup_items' 'startup_items' @{}),
    (Plan 'services_overview' 'services_overview' @{ window_seconds = 1; filter = 'all'; top_n = 200 }),
    (Plan 'drive_health' 'drive_health' @{}),
    (Plan 'wmi_activity' 'wmi_activity' @{ window_seconds = 1 }),
    (Plan 'history (cpu)' 'history' @{}),
    (Plan 'history (processes)' 'history' @{ metric = 'processes' })
)
$r1 = Run-Start 1 $first
if (-not $r1.ContainsKey(2) -or -not (Has $r1[2] 'result')) { throw 'start 1: the program did not answer tools/list' }
$listed = @($r1[2].result.tools | ForEach-Object { [string]$_.name })
$run.tools_listed = $listed.Count
$run.network_latency_listed = $listed -contains 'network_latency'

Say 'start 1 of 2: every call that needs no earlier answer'
$info = Record-Call 1 $first[0] $r1
if ($null -eq $info -or -not (Has $info 'result') -or -not (Has $info.result 'structuredContent')) { throw 'start 1: server_info gave no answer' }
$data = $info.result.structuredContent.data
if (Has $data 'server') { if (Has $data.server 'version') { $run.server_version = [string]$data.server.version } }
if (Has $data 'service') {
    if (Has $data.service 'state') { $run.service_state = [string]$data.service.state }
    if ((Has $data.service 'process_events') -and (Has $data.service.process_events 'state')) { $run.process_events_state = [string]$data.service.process_events.state }
} else { $run.service_state = '(not asked: --no-service)' }
if ($NoService) { $run.state = 'no-service' }
elseif ($run.service_state -eq 'running') { $run.state = 'with-service' }
else { $run.state = 'without-service' }
Say "state: $($run.state); the program is in $where; version $($run.server_version); service: $($run.service_state); process events: $($run.process_events_state)"
Say "tools listed: $($listed.Count); network_latency listed: $($run.network_latency_listed) (never called by this script)"
Say ''
$found = @{}
for ($i = 1; $i -lt $first.Count; $i++) { $found[[string]$first[$i].Label] = Record-Call 1 $first[$i] $r1 }

# The second start: the two processes that find_processes found in the first.
$second = @()
foreach ($kind in @('a service host', 'csrss')) {
    $reply = $found["find_processes: $kind"]
    $rows = @()
    if ((Has $reply 'result') -and (Has $reply.result 'structuredContent') -and (Has $reply.result.structuredContent 'data') -and (Has $reply.result.structuredContent.data 'processes')) { $rows = @($reply.result.structuredContent.data.processes) }
    if ($rows.Count -gt 0) { $second += ,(Plan "process_detail: $kind" 'process_detail' @{ pid = [int64]$rows[$rows.Count - 1].pid; window_seconds = 1 }) }
    else { Say "process_detail: $kind`: not called, no such process was found" }
}
Say ''
if ($second.Count -gt 0) {
    Say 'start 2 of 2: the calls that needed an answer of the first start'
    $r2 = Run-Start 2 $second
    foreach ($c in $second) { [void](Record-Call 2 $c $r2) }
} else { Say 'start 2 of 2: not made, no call needed it' }

# ToArray, not @(...): Windows PowerShell 5.1 fails on @() around a generic list of these
# entries ("Argument types do not match").
$run.calls = $script:Calls.ToArray()
# a full path: .NET's file calls do not follow PowerShell's current folder
if (-not [System.IO.Path]::IsPathRooted($Out)) { $Out = Join-Path (Get-Location).Path $Out }
if (-not (Test-Path -LiteralPath $Out)) { New-Item -ItemType Directory -Path $Out | Out-Null }
$json = Join-Path $Out "$($run.state).json"
$utf8 = New-Object System.Text.UTF8Encoding $false
[System.IO.File]::WriteAllText($json, ($run | ConvertTo-Json -Depth 8), $utf8)
[System.IO.File]::WriteAllLines((Join-Path $Out "$($run.state).txt"), $script:Lines, $utf8)
Write-Host ''
Write-Host "written to $json (and .txt). Counts only: no name, path or address is in either file."
exit 0
