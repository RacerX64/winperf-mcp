# OracleCommon.ps1 - shared helpers for the oracle comparison scripts (docs/ORACLE.md).
# Dot-source it:  . "$PSScriptRoot\OracleCommon.ps1"
#
# The oracle reads Windows performance counters (PDH) through .NET, which is a different
# path from the APIs winperf-mcp uses. Rates are computed by .NET's own
# CounterSample.Calculate, so the counter formulas are Windows', not ours.
# Counter and category names are the English ones; on a non-English Windows install these
# scripts would need the localized names.

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$script:OracleLines = New-Object System.Collections.Generic.List[string]
$script:OracleFailures = 0

function Write-OracleLine([string]$Text) {
    Write-Host $Text
    $script:OracleLines.Add($Text)
}

function Write-OracleCheck([bool]$Ok, [string]$What) {
    if ($Ok) { Write-OracleLine "ok:   $What" }
    else { Write-OracleLine "FAIL: $What"; $script:OracleFailures++ }
}

function Save-OracleReport([string]$Path) {
    $dir = Split-Path -Parent $Path
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
    Set-Content -Path $Path -Value $script:OracleLines -Encoding UTF8
    Write-Host "report written to $Path"
}

# A FILETIME (100-ns ticks since 1601, UTC) as readable text.
function Format-FileTime([int64]$Ft) {
    return [DateTime]::FromFileTimeUtc($Ft).ToString('yyyy-MM-ddTHH:mm:ss.fffZ')
}

# Milliseconds between two FILETIMEs (b - a).
function Get-FileTimeMs([int64]$A, [int64]$B) {
    return ($B - $A) / 10000.0
}

# Sleep until a FILETIME (UTC) is reached; returns at once if it has passed.
function Wait-UntilFileTime([int64]$Ft) {
    $ms = [int](($Ft - [DateTime]::UtcNow.ToFileTimeUtc()) / 10000)
    if ($ms -gt 0) { Start-Sleep -Milliseconds $ms }
}

# Check that a counter sample's TimeStamp100nSec is the wall clock (FILETIME, UTC). The
# alignment check depends on it, so if Windows ever reports something else we stop.
function Assert-WallClock([int64]$Ft, [string]$What) {
    $now = [DateTime]::UtcNow.ToFileTimeUtc()
    $skewMs = [math]::Abs($now - $Ft) / 10000.0
    if ($skewMs -gt 2000) {
        throw "$What timestamp $Ft is $skewMs ms from the wall clock; cannot align windows"
    }
}

# Start winperf-mcp --dump in the background, stdout to a file. Returns the process.
function Start-Dump([string]$Exe, [string[]]$DumpArgs, [string]$OutFile, [string]$ErrFile) {
    $all = @('--log-level', 'error', '--dump') + $DumpArgs
    $p = Start-Process -FilePath $Exe -ArgumentList $all -RedirectStandardOutput $OutFile `
        -RedirectStandardError $ErrFile -PassThru -NoNewWindow
    $null = $p.Handle # keeps ExitCode readable after exit (a Start-Process quirk)
    return $p
}

# Wait for a dump to finish and parse its JSON. Throws on a non-zero exit code.
function Complete-Dump($Proc, [string]$OutFile, [string]$ErrFile) {
    if (-not $Proc.WaitForExit(60000)) { $Proc.Kill(); throw "winperf-mcp --dump did not finish in 60 s" }
    if ($Proc.ExitCode -ne 0) {
        $err = Get-Content -Raw $ErrFile -ErrorAction SilentlyContinue
        throw "winperf-mcp --dump exited with $($Proc.ExitCode): $err"
    }
    return (Get-Content -Raw -Encoding UTF8 $OutFile | ConvertFrom-Json)
}

# |ours - oracle| <= max(floor, relative * |oracle|)
function Test-Within([double]$Ours, [double]$Oracle, [double]$Floor, [double]$Relative) {
    $tol = [math]::Max($Floor, $Relative * [math]::Abs($Oracle))
    return ([math]::Abs($Ours - $Oracle) -le $tol)
}

function Get-Tolerance([double]$Oracle, [double]$Floor, [double]$Relative) {
    return [math]::Max($Floor, $Relative * [math]::Abs($Oracle))
}
