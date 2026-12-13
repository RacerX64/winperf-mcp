# disk_latency_log.ps1 - one line per second of C:'s PhysicalDisk latency counters, for the
# disk-latency oracle (docs/ORACLE.md, "Disk latency at light load"). Test-only (D6).
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\disk_latency_log.ps1 -Seconds 70 -Out build\disklat-read.csv
#
# Columns: utc second, sec/Read, sec/Write, sec/Transfer (all in ms), reads/s, writes/s, and
# the three candidate definitions of Task Manager's "Average response time":
#   a_transfer_ms    sec/Transfer (the per-I/O mean, what winperf-mcp reports)
#   b_unweighted_ms  (sec/Read + sec/Write) / 2
#   c_present_ms     the mean of sec/Read and sec/Write over only the kinds that had I/Os

param([int]$Seconds = 70, [string]$Disk = '', [string]$Out = 'build\disklat.csv')

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

if ($Disk -eq '') {
    $Disk = (Get-Counter -ListSet PhysicalDisk).PathsWithInstances |
        Where-Object { $_ -match '\\PhysicalDisk\((\d+ [^)]*C:[^)]*)\)\\% Idle Time$' } |
        ForEach-Object { $Matches[1] } | Select-Object -First 1
}
Write-Host "disk instance: $Disk"
$names = 'Avg. Disk sec/Read', 'Avg. Disk sec/Write', 'Avg. Disk sec/Transfer', 'Disk Reads/sec', 'Disk Writes/sec'
$paths = $names | ForEach-Object { "\PhysicalDisk($Disk)\$_" }
$rows = New-Object System.Collections.Generic.List[string]
$rows.Add('utc,read_ms,write_ms,transfer_ms,reads_per_s,writes_per_s,a_transfer_ms,b_unweighted_ms,c_present_ms')
Get-Counter -Counter $paths -SampleInterval 1 -MaxSamples $Seconds | ForEach-Object {
    $v = @{}
    foreach ($c in $_.CounterSamples) {
        foreach ($n in $names) { if ($c.Path -like "*\$n") { $v[$n] = $c.CookedValue } }
    }
    $r = 1000.0 * $v['Avg. Disk sec/Read']
    $w = 1000.0 * $v['Avg. Disk sec/Write']
    $t = 1000.0 * $v['Avg. Disk sec/Transfer']
    $rps = $v['Disk Reads/sec']
    $wps = $v['Disk Writes/sec']
    $kinds = @()
    if ($rps -gt 0) { $kinds += $r }
    if ($wps -gt 0) { $kinds += $w }
    $c = 0.0
    if ($kinds.Count -gt 0) { $c = ($kinds | Measure-Object -Average).Average }
    $line = '{0},{1:F3},{2:F3},{3:F3},{4:F1},{5:F1},{3:F3},{6:F3},{7:F3}' -f $_.Timestamp.ToUniversalTime().ToString('HH:mm:ss'), $r, $w, $t, $rps, $wps, (($r + $w) / 2.0), $c
    Write-Host $line
    $rows.Add($line)
}
$dir = Split-Path -Parent $Out
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
Set-Content -Path $Out -Value $rows -Encoding ASCII
Write-Host "written to $Out"
