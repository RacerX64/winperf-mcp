# build-loop.ps1 - a steady build load for a fixed time: rebuild one preset from scratch, again
# and again, until -Minutes have passed. It is the "busy" load of COLLECTOR_NOTES 18 (the debug
# preset rebuilt in a loop), used beside `--dump procevents` (Phase 7 Step 0) and any later
# measurement that needs the same load.
#
# Run from the repository root, in any PowerShell 5.1 window, AFTER the preset was configured
# once (scripts\build-all.ps1 does that):
#   powershell -ExecutionPolicy Bypass -File scripts\build-loop.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\build-loop.ps1 -Minutes 11 -Preset debug
#
# The release preset is refused: the measurements run build\release\winperf-mcp.exe, and
# relinking a running program fails (LNK1168) or replaces what is being measured.
# A failed build does not stop the loop (the load is what matters); each build's start, length
# and exit code go to the screen and to build\build-loop.log (overwritten each run).
#
# This file is ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark
# as ANSI, so a non-ASCII character would be misread (Phase 2 lesson).

param(
    [int]$Minutes = 11,
    [string]$Preset = "debug"
)

$ErrorActionPreference = "Continue" # native tools report failure by exit code, not by exception
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
if ($Preset -eq "release") {
    Write-Host "refused: the release build is the one being measured; use debug or asan" -ForegroundColor Red
    exit 2
}
if ($Minutes -lt 1 -or $Minutes -gt 240) {
    Write-Host "-Minutes must be 1-240" -ForegroundColor Red
    exit 2
}
$log = Join-Path $root "build\build-loop.log"

# ---- the developer shell (the same three lines as docs/BUILDING.md and build-all.ps1) ------
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        Write-Host "vswhere.exe not found; open a developer PowerShell (docs/BUILDING.md)" -ForegroundColor Red
        exit 2
    }
    $vs = & $vswhere -latest -products * -property installationPath
    Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64" | Out-Null
    Set-Location $root
}
if (-not (Test-Path (Join-Path $root "build\$Preset\CMakeCache.txt"))) {
    Write-Host "build\$Preset is not configured; run scripts\build-all.ps1 -Presets $Preset first" -ForegroundColor Red
    exit 2
}

$start = Get-Date
$end = $start.AddMinutes($Minutes)
"build-loop.ps1 preset $Preset, $Minutes minutes, started $(Get-Date -Format s)" | Out-File -Encoding ascii $log
Write-Host "rebuilding $Preset from scratch until $(Get-Date $end -Format HH:mm:ss)" -ForegroundColor Yellow
$n = 0
while ((Get-Date) -lt $end) {
    $n++
    $t0 = Get-Date
    cmake --build --preset $Preset --clean-first *> $null
    $code = $LASTEXITCODE
    $line = "{0} build {1}: {2:N0} s, exit {3}" -f (Get-Date $t0 -Format HH:mm:ss), $n, ((Get-Date) - $t0).TotalSeconds, $code
    Write-Host $line
    $line | Out-File -Encoding ascii -Append $log
}
$done = "done: $n builds in {0:N1} minutes" -f ((Get-Date) - $start).TotalMinutes
Write-Host $done -ForegroundColor Green
$done | Out-File -Encoding ascii -Append $log
