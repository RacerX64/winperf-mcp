# pipe-limits.ps1 - Phase 6, Part C: the service's pipe rejects oversized and stalled
# requests, and keeps serving afterwards (design build\p6-design.md 3.1 and 5.1).
#
# Run from the repository root, in a normal (not elevated) PowerShell 5.1 window, with the
# service running:
#   powershell -ExecutionPolicy Bypass -File scripts\pipe-limits.ps1
#
# Read-only: it only opens the pipe, sends bad frames and reads the replies. Each case uses
# its own connection. It asks for exactly the rights the pipe grants you (a plain
# read/write open asks for more and is refused), at Identification level, like the proxy.
# Then look at the service log for the matching lines:
#   Get-Content C:\ProgramData\winperf-mcp\logs\service.log -Tail 20

$ErrorActionPreference = 'Stop'
$rights = [System.IO.Pipes.PipeAccessRights]'ReadData, WriteData, ReadAttributes, ReadExtendedAttributes, ReadPermissions, Synchronize'
$results = @()

function Open-Pipe {
    $p = New-Object System.IO.Pipes.NamedPipeClientStream('.', 'winperf-mcp', $rights,
        [System.IO.Pipes.PipeOptions]::Asynchronous,
        [System.Security.Principal.TokenImpersonationLevel]::Identification,
        [System.IO.HandleInheritability]::None)
    $p.Connect(2000)
    return $p
}

# The 4-byte little-endian length, then the body.
function Frame([uint32]$len, [byte[]]$body) {
    $h = [System.BitConverter]::GetBytes($len) # little-endian on x64
    if ($null -eq $body) { return $h }
    return $h + $body
}

# Read one reply frame, or report how the connection ended. Waits at most $ms.
function Read-Reply($p, [int]$ms) {
    $clock = [System.Diagnostics.Stopwatch]::StartNew()
    $hdr = New-Object byte[] 4
    $have = 0
    while ($have -lt 4) {
        $t = $p.ReadAsync($hdr, $have, 4 - $have)
        if (-not $t.Wait([Math]::Max(1, $ms - [int]$clock.ElapsedMilliseconds))) {
            return @{ how = 'no reply'; ms = $clock.ElapsedMilliseconds }
        }
        if ($t.Result -eq 0) { return @{ how = 'closed, no reply'; ms = $clock.ElapsedMilliseconds } }
        $have += $t.Result
    }
    $len = [System.BitConverter]::ToUInt32($hdr, 0)
    if ($len -gt 4096) { return @{ how = "reply header says $len bytes"; ms = $clock.ElapsedMilliseconds } }
    $body = New-Object byte[] $len
    $have = 0
    while ($have -lt $len) {
        $t = $p.ReadAsync($body, $have, $len - $have)
        if (-not $t.Wait(5000) -or $t.Result -eq 0) { return @{ how = 'reply cut off'; ms = $clock.ElapsedMilliseconds } }
        $have += $t.Result
    }
    $text = [System.Text.Encoding]::UTF8.GetString($body)
    # After its last reply the service waits (CLOSING, at most 10 s) for the client to close
    # its end, so the reply is never discarded by a disconnect. Nothing more may arrive.
    $t = $p.ReadAsync($hdr, 0, 1)
    $more = $t.Wait(1000) -and $t.Result -gt 0
    return @{ how = $text + $(if ($more) { ' AND MORE DATA' } else { '' }); ms = $clock.ElapsedMilliseconds }
}

function Case([string]$name, [string]$expect, [byte[]]$bytes, [int]$waitMs) {
    $p = $null
    try {
        $p = Open-Pipe
        if ($bytes.Length -gt 0) { $p.Write($bytes, 0, $bytes.Length); $p.Flush() }
        $r = Read-Reply $p $waitMs
        $script:results += [pscustomobject]@{ case = $name; expected = $expect; got = $r.how; ms = $r.ms }
    } catch {
        $script:results += [pscustomobject]@{ case = $name; expected = $expect; got = "error: $($_.Exception.Message)"; ms = '' }
    } finally {
        if ($null -ne $p) { $p.Dispose() }
    }
}

$ascii = [System.Text.Encoding]::ASCII
$cap = 65536

# 1-3: the length header alone decides; no body byte is read or kept.
Case 'header 65537 (cap + 1)'    'too_large' (Frame 65537 $null) 3000
Case 'header 4294967295'         'too_large' (Frame ([uint32]::MaxValue) $null) 3000
Case 'header 0 (empty frame)'    'too_large' (Frame 0 $null) 3000

# 4: exactly at the cap is read in full: not JSON, so bad_frame (not too_large).
$body = $ascii.GetBytes('{' + (' ' * ($cap - 1)))
Case 'body of exactly 65536'     'bad_frame' (Frame $cap $body) 5000

# 5: one byte over, actually sent: refused on the header, before the body. The service
# replies too_large, then the rest of the body arrives while it waits for the close, so it
# disconnects at once: Windows discards the unread reply. The log shows too_large.
# Two outcomes are right: usually the disconnect wins (closed, no reply); sometimes the client
# reads the reply's 4-byte header first and then loses the body (reply cut off; CI, PR #51,
# 2026-12-04). Either way no complete reply arrives; a full reply, more data or an open
# connection fails the case.
$body = $ascii.GetBytes('{' + (' ' * $cap))
Case 'body of 65537, sent'       'closed, no reply (log: too_large)' (Frame ($cap + 1) $body) 5000

# 6-7: stalled clients are dropped after 5 s (SVC_FRAME_MS, SVC_FIRST_BYTE_MS).
Case 'header 1000, 10 bytes sent' 'closed, no reply, ~5000 ms' (Frame 1000 ($ascii.GetBytes('{"v":1,"ty'))) 9000
Case 'connect, send nothing'     'closed, no reply, ~5000 ms' ([byte[]]@()) 9000

# 8: a call before the hello is refused (the protocol starts with a hello).
$body = $ascii.GetBytes('{"v":1,"type":"call","id":1,"tool":"system_snapshot","args":{}}')
Case 'call without hello'        'bad_frame' (Frame ([uint32]$body.Length) $body) 5000

# Judge each case against its expectation, so CI can use the exit code.
function Passed($r) {
    $e = $r.expected
    if ($e -match '^(too_large|bad_frame)$') {
        return $r.got -eq ('{"v":1,"type":"error","code":"' + $e + '"}')
    }
    if ($e -like 'closed, no reply, ~5000 ms') {
        return $r.got -eq 'closed, no reply' -and $r.ms -ge 4000 -and $r.ms -le 7000
    }
    if ($e -eq 'closed, no reply (log: too_large)') { return $r.got -eq 'closed, no reply' -or $r.got -eq 'reply cut off' }
    if ($e -like 'closed, no reply*') { return $r.got -eq 'closed, no reply' }
    return $false
}
$failed = 0
foreach ($r in $results) {
    $ok = Passed $r
    $r | Add-Member -NotePropertyName ok -NotePropertyValue $(if ($ok) { 'yes' } else { 'NO' })
    if (-not $ok) { $failed++ }
}
$results | Format-Table case, expected, got, ms, ok -AutoSize -Wrap
Write-Host "$failed of $($results.Count) cases differ from the expectation."
Write-Host 'Now check that the service still serves:  build\debug\winperf-mcp.exe --probe-pipe'
if ($failed -gt 0) { exit 1 }
