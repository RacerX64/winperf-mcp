# compare_system.ps1 - Phase 2: machine-wide CPU and memory from `winperf-mcp --dump system`
# against PDH counters (docs/ORACLE.md).
#
# Runs unattended. Exit code 0 = pass, 1 = a limit was exceeded, 2 = inconclusive (the two
# CPU windows never lined up closely enough).
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_system.ps1
#
# CPU: \Processor Information(_Total)\% Processor Time, read at the start and end of the
# dump's window and combined by CounterSample.Calculate. Memory: \Memory counters read at
# the end of the window. Total memory: Win32_ComputerSystem (test-only use of CIM).
param(
    [string]$Exe = 'build\release\winperf-mcp.exe',
    [int]$WindowMs = 3000,
    [int]$Attempts = 3,
    [int]$MaxSkewMs = 100,
    [string]$Report = 'build\oracle-system.txt'
)

. "$PSScriptRoot\OracleCommon.ps1"
Set-Location (Join-Path $PSScriptRoot '..\..')

# Limits from docs/ORACLE.md, "Tolerances".
$CpuPoints = 3.0
$AvailFloor = 64MB;  $AvailRel = 0.02
$CommitFloor = 64MB; $CommitRel = 0.01
$LimitRel = 0.001

if (-not (Test-Path $Exe)) { throw "not found: $Exe (build first)" }
$Exe = (Resolve-Path $Exe).Path   # Start-Process needs an absolute path (see compare_processes.ps1)

$cpuCounter = New-Object System.Diagnostics.PerformanceCounter('Processor Information', '% Processor Time', '_Total', $true)
$memAvail = New-Object System.Diagnostics.PerformanceCounter('Memory', 'Available Bytes', $true)
$memCommit = New-Object System.Diagnostics.PerformanceCounter('Memory', 'Committed Bytes', $true)
$memLimit = New-Object System.Diagnostics.PerformanceCounter('Memory', 'Commit Limit', $true)

$leadMs = 30
$tailMs = 10
$best = $null
for ($attempt = 1; $attempt -le $Attempts; $attempt++) {
    $out = Join-Path $env:TEMP "wp-oracle-system-$attempt.json"
    $err = Join-Path $env:TEMP "wp-oracle-system-$attempt.err"
    if ($leadMs -ge 0) {
        $p = Start-Dump $Exe @('system', "window_ms=$WindowMs") $out $err
        if ($leadMs -gt 0) { Start-Sleep -Milliseconds $leadMs }
        $s1 = $cpuCounter.NextSample()
    } else {
        $s1 = $cpuCounter.NextSample()
        Start-Sleep -Milliseconds (-$leadMs)
        $p = Start-Dump $Exe @('system', "window_ms=$WindowMs") $out $err
    }
    $t1 = [int64]$s1.TimeStamp100nSec
    Assert-WallClock $t1 'PDH Processor Information sample'
    Wait-UntilFileTime ($t1 + ([int64]$WindowMs + $tailMs) * 10000)
    $s2 = $cpuCounter.NextSample()
    $avail = $memAvail.NextSample().RawValue
    $commit = $memCommit.NextSample().RawValue
    $limit = $memLimit.NextSample().RawValue
    $t2 = [int64]$s2.TimeStamp100nSec
    $dump = Complete-Dump $p $out $err

    $ourStart = [int64]$dump.window_start_filetime
    $ourEnd = [int64]$dump.window_end_filetime
    $skewStart = Get-FileTimeMs $ourStart $t1
    $skewEnd = Get-FileTimeMs $ourEnd $t2
    $skew = [math]::Max([math]::Abs($skewStart), [math]::Abs($skewEnd))
    Write-OracleLine ("attempt {0}: winperf-mcp window {1} .. {2} ({3} ms)" -f $attempt,
        (Format-FileTime $ourStart), (Format-FileTime $ourEnd), $dump.window_ms_actual)
    Write-OracleLine ("           PDH window         {0} .. {1} ({2:N0} ms); start {3:+0;-0} ms, end {4:+0;-0} ms" -f
        (Format-FileTime $t1), (Format-FileTime $t2), (Get-FileTimeMs $t1 $t2), $skewStart, $skewEnd)
    $run = [pscustomobject]@{ Dump = $dump; Cpu = [System.Diagnostics.CounterSample]::Calculate($s1, $s2)
        Avail = $avail; Commit = $commit; Limit = $limit; Skew = $skew }
    if ($null -eq $best -or $skew -lt $best.Skew) { $best = $run }
    if ($skew -le $MaxSkewMs) { break }
    $leadMs = [int]($leadMs - $skewStart)
    $tailMs = [int]($tailMs - ($skewEnd - $skewStart))
}

$d = $best.Dump
$aligned = $best.Skew -le $MaxSkewMs
Write-OracleLine ("using the best attempt: windows differ by at most {0:N0} ms (limit {1} ms): {2}" -f
    $best.Skew, $MaxSkewMs, $(if ($aligned) { 'CPU compared' } else { 'CPU NOT compared (inconclusive)' }))
Write-OracleLine ''

if ($aligned) {
    $ours = [double]$d.cpu.total_pct
    Write-OracleCheck ([math]::Abs($ours - $best.Cpu) -le $CpuPoints) (
        "cpu.total_pct: ours {0:N2}, oracle {1:N2} (limit +/-{2})" -f $ours, $best.Cpu, $CpuPoints)
}
Write-OracleCheck (Test-Within ([double]$d.memory.available_bytes) ([double]$best.Avail) $AvailFloor $AvailRel) (
    "memory.available_bytes: ours {0:N0}, oracle {1:N0} (limit +/-{2:N0})" -f $d.memory.available_bytes, $best.Avail, (Get-Tolerance $best.Avail $AvailFloor $AvailRel))
Write-OracleCheck (Test-Within ([double]$d.memory.commit_bytes) ([double]$best.Commit) $CommitFloor $CommitRel) (
    "memory.commit_bytes: ours {0:N0}, oracle {1:N0} (limit +/-{2:N0})" -f $d.memory.commit_bytes, $best.Commit, (Get-Tolerance $best.Commit $CommitFloor $CommitRel))
Write-OracleCheck (Test-Within ([double]$d.memory.commit_limit_bytes) ([double]$best.Limit) 0 $LimitRel) (
    "memory.commit_limit_bytes: ours {0:N0}, oracle {1:N0} (limit +/-{2:N0})" -f $d.memory.commit_limit_bytes, $best.Limit, (Get-Tolerance $best.Limit 0 $LimitRel))
$firmware = [double](Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory
$total = [double]$d.memory.total_bytes
Write-OracleCheck ($total -le $firmware -and $total -ge 0.95 * $firmware) (
    "memory.total_bytes: ours {0:N0}, oracle {1:N0} (must be 95-100% of it)" -f $total, $firmware)
Write-OracleLine ("cpu self-check: accounted_pct {0}; collector cost {1} ms" -f $d.cpu.accounted_pct, $d.cost_ms)

Save-OracleReport $Report
if ($script:OracleFailures -gt 0) { Write-Host "system oracle: FAILED"; exit 1 }
if (-not $aligned) { Write-Host "system oracle: INCONCLUSIVE (windows never lined up)"; exit 2 }
Write-Host "system oracle: passed"
exit 0
