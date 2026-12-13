# compare_processes.ps1 - Phase 2 acceptance: process CPU, memory and handle counts from
# `winperf-mcp --dump processes` against the PDH "Process" counters (docs/ORACLE.md).
#
# Runs unattended: no prompts. Exit code 0 = pass, 1 = a limit was exceeded,
# 2 = inconclusive (the two sampling windows never lined up closely enough to compare CPU).
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_processes.ps1
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_processes.ps1 -Exe build\debug\winperf-mcp.exe -Spinner build\debug\spinner.exe
#
# How it works:
#  1. Starts the spinner (one busy thread) as a known load.
#  2. Starts `--dump processes` and, alongside it, reads every PDH Process counter at four
#     moments: the start of the dump's window, one third and two thirds in, and the end.
#  3. Lines the windows up using the dump's window_start/end_filetime and the PDH
#     samples' own timestamps (both are FILETIME, UTC). If they differ by more than
#     -MaxSkewMs at either end, it adjusts and tries again, up to -Attempts times.
#  4. Matches processes by PID through the PDH "ID Process" counter.
#  5. CPU: the spinner and every steady process are held to the limit; a process is
#     steady when each third of the window is within the CPU limit of the whole-window
#     rate. Bursty processes are reported, not failed.
#     Memory and handles: every matched process is held to its limits. The only
#     exceptions are the two measuring instruments: this PowerShell and the dump itself.
param(
    [string]$Exe = 'build\release\winperf-mcp.exe',
    [string]$Spinner = 'build\release\spinner.exe',
    [int]$WindowMs = 3000,
    [int]$Attempts = 3,
    [int]$MaxSkewMs = 100,
    [string]$Report = 'build\oracle-processes.txt'
)

. "$PSScriptRoot\OracleCommon.ps1"
Set-Location (Join-Path $PSScriptRoot '..\..')

# Limits from docs/ORACLE.md, "Tolerances".
$CpuFloor = 2.0;   $CpuRel = 0.10          # percentage points of one core, or 10%
$MemFloor = 1MB;   $MemRel = 0.02          # 1 MiB or 2%
$HandleFloor = 10; $HandleRel = 0.02       # 10 handles or 2%
$SpinMin = 90;     $SpinMax = 102

# One reading of every Process counter, indexed by PID.
function Get-ProcessReading {
    $data = (New-Object System.Diagnostics.PerformanceCounterCategory('Process')).ReadCategory()
    $byPid = @{}
    $dupes = @{}
    foreach ($inst in $data['ID Process'].Values) {
        if ($inst.InstanceName -eq '_Total') { continue }
        $procId = [int64]$inst.RawValue
        if ($byPid.ContainsKey($procId)) { $dupes[$procId] = $true } else { $byPid[$procId] = $inst.InstanceName }
    }
    foreach ($k in @($dupes.Keys)) { $byPid.Remove($k) }   # a PID shown twice is ambiguous
    $any = $null
    foreach ($inst in $data['% Processor Time'].Values) { $any = $inst; break }
    $time = [int64]$any.Sample.TimeStamp100nSec
    Assert-WallClock $time 'PDH Process sample'
    return [pscustomobject]@{ Data = $data; ByPid = $byPid; Time = $time; Ambiguous = $dupes.Count }
}

function Get-Sample($Reading, [string]$Counter, [int64]$ProcId) {
    if (-not $Reading.ByPid.ContainsKey($ProcId)) { return $null }
    $inst = $Reading.Data[$Counter][$Reading.ByPid[$ProcId]]
    if ($null -eq $inst) { return $null }
    return $inst.Sample
}

function Get-Rate($R1, $R2, [int64]$ProcId) {
    $s1 = Get-Sample $R1 '% Processor Time' $ProcId
    $s2 = Get-Sample $R2 '% Processor Time' $ProcId
    if ($null -eq $s1 -or $null -eq $s2) { return $null }
    return [System.Diagnostics.CounterSample]::Calculate($s1, $s2)
}

foreach ($f in @($Exe, $Spinner)) { if (-not (Test-Path $f)) { throw "not found: $f (build first)" } }
# Start-Process resolves relative paths from the process's working directory, which
# Set-Location does not change, so make them absolute.
$Exe = (Resolve-Path $Exe).Path
$Spinner = (Resolve-Path $Spinner).Path

$spin = Start-Process -FilePath $Spinner -ArgumentList ([string](30 + $Attempts * ($WindowMs / 1000 + 5))) -PassThru -WindowStyle Hidden
try {
    Start-Sleep -Milliseconds 1000   # let the spinner reach full speed
    # The first PDH read in a new PowerShell takes about a second to set up (observed
    # 2026-11-26: attempt 1 was 898 ms late). Do one untimed read first.
    $null = Get-ProcessReading
    # leadMs: how long after starting the dump to take the first PDH reading. Negative
    # means "read first, then start the dump". tailMs: how far past the nominal window
    # length to take the last reading. Both start as guesses and are corrected from each
    # attempt's measured skew.
    $leadMs = 60
    $tailMs = 20
    $best = $null
    for ($attempt = 1; $attempt -le $Attempts; $attempt++) {
        $out = Join-Path $env:TEMP "wp-oracle-processes-$attempt.json"
        $err = Join-Path $env:TEMP "wp-oracle-processes-$attempt.err"
        if ($leadMs -ge 0) {
            $p = Start-Dump $Exe @('processes', "window_ms=$WindowMs") $out $err
            if ($leadMs -gt 0) { Start-Sleep -Milliseconds $leadMs }
            $A = Get-ProcessReading
        } else {
            $A = Get-ProcessReading
            Start-Sleep -Milliseconds (-$leadMs)
            $p = Start-Dump $Exe @('processes', "window_ms=$WindowMs") $out $err
        }
        Wait-UntilFileTime ($A.Time + [int64]$WindowMs * 10000 / 3);          $M1 = Get-ProcessReading
        Wait-UntilFileTime ($A.Time + [int64]$WindowMs * 20000 / 3);          $M2 = Get-ProcessReading
        Wait-UntilFileTime ($A.Time + ([int64]$WindowMs + $tailMs) * 10000);  $B = Get-ProcessReading
        $dump = Complete-Dump $p $out $err

        $ourStart = [int64]$dump.window_start_filetime
        $ourEnd = [int64]$dump.window_end_filetime
        $skewStart = Get-FileTimeMs $ourStart $A.Time
        $skewEnd = Get-FileTimeMs $ourEnd $B.Time
        $skew = [math]::Max([math]::Abs($skewStart), [math]::Abs($skewEnd))
        Write-OracleLine ("attempt {0}: winperf-mcp window {1} .. {2} ({3} ms)" -f $attempt,
            (Format-FileTime $ourStart), (Format-FileTime $ourEnd), $dump.window_ms_actual)
        Write-OracleLine ("           PDH window         {0} .. {1} ({2:N0} ms); start {3:+0;-0} ms, end {4:+0;-0} ms" -f
            (Format-FileTime $A.Time), (Format-FileTime $B.Time), (Get-FileTimeMs $A.Time $B.Time), $skewStart, $skewEnd)

        $run = [pscustomobject]@{ Dump = $dump; A = $A; M1 = $M1; M2 = $M2; B = $B; Skew = $skew }
        if ($null -eq $best -or $skew -lt $best.Skew) { $best = $run }
        if ($skew -le $MaxSkewMs) { break }
        # PDH started (or ended) this much after our window did: shift it next time.
        $leadMs = [int]($leadMs - $skewStart)
        $tailMs = [int]($tailMs - ($skewEnd - $skewStart))
    }
} finally {
    if (-not $spin.HasExited) { $spin.Kill() }
}

$dump = $best.Dump; $A = $best.A; $M1 = $best.M1; $M2 = $best.M2; $B = $best.B
$aligned = $best.Skew -le $MaxSkewMs
Write-OracleLine ("using the best attempt: windows differ by at most {0:N0} ms (limit {1} ms): {2}" -f
    $best.Skew, $MaxSkewMs, $(if ($aligned) { 'CPU compared' } else { 'CPU NOT compared (inconclusive)' }))
Write-OracleLine ("machine: {0} logical processors, {1} processes, elevated={2}" -f
    $dump.logical_processors, $dump.process_count, $dump.elevated)

$excluded = @{ ([int64]$PID) = 'this PowerShell (the oracle)'; ([int64]$dump.self_pid) = 'winperf-mcp itself' }
$cpuChecked = 0; $cpuFailed = @(); $bursty = @()
$memChecked = 0; $memFailed = @(); $notInOracle = 0; $spinnerSeen = $false

foreach ($proc in $dump.processes) {
    $procId = [int64]$proc.pid
    if ($proc.window_status -ne 'steady') { continue }
    if (-not ($A.ByPid.ContainsKey($procId) -and $M1.ByPid.ContainsKey($procId) -and
              $M2.ByPid.ContainsKey($procId) -and $B.ByPid.ContainsKey($procId))) { $notInOracle++; continue }
    $isSpinner = ($procId -eq [int64]$spin.Id)

    # ---- CPU
    if ($aligned -and $null -ne $proc.cpu_pct_of_one_core) {
        $whole = Get-Rate $A $B $procId
        $thirds = @((Get-Rate $A $M1 $procId), (Get-Rate $M1 $M2 $procId), (Get-Rate $M2 $B $procId))
        $tol = Get-Tolerance $whole $CpuFloor $CpuRel
        $steady = $true
        foreach ($t in $thirds) { if ($null -eq $t -or [math]::Abs($t - $whole) -gt $tol) { $steady = $false } }
        $ours = [double]$proc.cpu_pct_of_one_core
        $line = "{0,7:N2} ours {1,7:N2} oracle  (limit +/-{2:N2}; thirds {3})  pid {4} {5}" -f $ours, $whole, $tol,
            (($thirds | ForEach-Object { '{0:N1}' -f $_ }) -join '/'), $procId, $proc.name
        if ($isSpinner) {
            $spinnerSeen = $true
            Write-OracleCheck ((Test-Within $ours $whole $CpuFloor $CpuRel) -and $ours -ge $SpinMin -and $ours -le $SpinMax) "spinner CPU: $line"
        } elseif ($steady) {
            $cpuChecked++
            if (-not (Test-Within $ours $whole $CpuFloor $CpuRel)) { $cpuFailed += $line }
        } else {
            $bursty += $line
        }
    }

    # ---- memory and handles (point in time: our second snapshot vs the PDH end reading)
    if ($excluded.ContainsKey($procId)) { continue }
    $memChecked++
    $checks = @(
        @('private_ws_bytes', 'Working Set - Private', $MemFloor, $MemRel),
        @('commit_bytes', 'Private Bytes', $MemFloor, $MemRel),
        @('handles', 'Handle Count', $HandleFloor, $HandleRel))
    foreach ($c in $checks) {
        $s = Get-Sample $B $c[1] $procId
        if ($null -eq $s) { continue }
        $oracle = [double]$s.RawValue
        $ours = [double]$proc.($c[0])
        if (-not (Test-Within $ours $oracle $c[2] $c[3])) {
            $memFailed += ("{0}: ours {1:N0}, oracle {2:N0} (limit +/-{3:N0})  pid {4} {5}" -f $c[0], $ours, $oracle,
                (Get-Tolerance $oracle $c[2] $c[3]), $procId, $proc.name)
        }
    }
}

Write-OracleLine ''
if ($aligned) {
    Write-OracleCheck $spinnerSeen 'spinner found in both outputs'
    Write-OracleCheck ($cpuFailed.Count -eq 0) "CPU of steady processes: $cpuChecked compared, $($cpuFailed.Count) outside the limit"
    $cpuFailed | ForEach-Object { Write-OracleLine "      $_" }
    Write-OracleLine "bursty (reported, not judged): $($bursty.Count)"
    $bursty | Sort-Object -Descending | Select-Object -First 15 | ForEach-Object { Write-OracleLine "      $_" }
}
Write-OracleCheck ($memFailed.Count -eq 0) "memory and handles: $memChecked processes x 3 figures, $($memFailed.Count) outside the limit"
$memFailed | Select-Object -First 40 | ForEach-Object { Write-OracleLine "      $_" }
Write-OracleLine "not compared: $notInOracle steady processes missing from a PDH reading; $($A.Ambiguous + $B.Ambiguous) ambiguous PDH PIDs; excluded from memory: this PowerShell, winperf-mcp"
Write-OracleLine ("collector cost: {0} ms ({1} us)" -f $dump.cost_ms, $dump.cost_us)

Save-OracleReport $Report
if ($script:OracleFailures -gt 0) { Write-Host "processes oracle: FAILED"; exit 1 }
if (-not $aligned) { Write-Host "processes oracle: INCONCLUSIVE (windows never lined up)"; exit 2 }
Write-Host "processes oracle: passed"
exit 0
