# build-all.ps1 - configure, build and test every preset, stopping at the first failure.
#
# Run from the repository root, in any PowerShell 5.1 window:
#   powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -Presets release
#   powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -SkipConfigure
#   powershell -ExecutionPolicy Bypass -File scripts\build-all.ps1 -Install
#
# -Install: after every preset passed, install the release build to the two copies the
# clients run (docs/BUILDING.md, "Clients run an installed copy"): install\ in the
# repository and %LOCALAPPDATA%\Programs\winperf-mcp. With the service installed the second
# is skipped: the AI apps then run the copy in Program Files, which --install-service updates. Quit Claude desktop and Antigravity first:
# Windows cannot replace a program that is running.
#
# Order: release first (its /analyze finds what the other compilers do not), then debug,
# then asan. For each: cmake --preset, cmake --build --preset, ctest --preset.
#
# The build step is rerun once on its own when, and only when, it failed with LNK1104 and
# nothing else: that has always been cleared by rerunning (docs/BUILDING.md). LNK1235 is
# no longer rerun: its cause was incremental linking, now off, so it should not come back
# and must stop the script if it does.
# Any other failure stops the script at once, as the working rule says.
#
# Everything is also written to build\build-all.log (overwritten each run).
# Exit code: 0 all passed, 1 a step failed, 2 the developer shell could not be set up.
#
# This file is ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark
# as ANSI, so a non-ASCII character would be misread (Phase 2 lesson).

param(
    [string[]]$Presets = @("release", "debug", "asan"),
    [switch]$SkipConfigure,
    [switch]$SkipTests,
    [switch]$Install
)

$ErrorActionPreference = "Continue" # native tools report failure by exit code, not by exception
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
New-Item -ItemType Directory -Force -Path (Join-Path $root "build") | Out-Null
$log = Join-Path $root "build\build-all.log"
"build-all.ps1 started $(Get-Date -Format s)" | Out-File -Encoding ascii $log

function Say([string]$text, [string]$color = "Gray") {
    Write-Host $text -ForegroundColor $color
    $text | Out-File -Encoding ascii -Append $log
}

# ---- the developer shell (the same three lines as docs/BUILDING.md) ---------------------
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    Say "cl.exe not on PATH: entering the developer shell (x64)" "Yellow"
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        Say "vswhere.exe not found; open a developer PowerShell (docs/BUILDING.md)" "Red"
        exit 2
    }
    $vs = & $vswhere -latest -products * -property installationPath
    Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64" | Out-Null
    Set-Location $root
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        Say "the developer shell did not put cl.exe on PATH" "Red"
        exit 2
    }
}

# ---- running one step ------------------------------------------------------------------
# Runs a native command, shows and logs its output, and returns the exit code and the text.
# Phase 12a item 5: the profile folder holds the account name; written as %LOCALAPPDATA% and
# %USERPROFILE% on screen and in build-all.log (cmake --install prints the paths it writes).
function Hide-Profile([string]$text) {
    foreach ($pair in @(@($env:LOCALAPPDATA, '%LOCALAPPDATA%'), @($env:USERPROFILE, '%USERPROFILE%'))) {
        if ([string]::IsNullOrEmpty($pair[0])) { continue }
        foreach ($form in @($pair[0], ($pair[0] -replace '\\', '/'))) {
            $text = [regex]::Replace($text, [regex]::Escape($form), $pair[1], 'IgnoreCase')
        }
    }
    return $text
}

function Run-Step([string]$label, [string[]]$cmdArgs) {
    $exe = $cmdArgs[0]
    $rest = @()
    if ($cmdArgs.Count -gt 1) { $rest = $cmdArgs[1..($cmdArgs.Count - 1)] }
    Say ""
    Say (Hide-Profile ("> " + ($cmdArgs -join " "))) "Cyan"
    $lines = New-Object System.Collections.Generic.List[string]
    & $exe @rest 2>&1 | ForEach-Object {
        $line = Hide-Profile "$_"
        $lines.Add($line)
        Write-Host $line
        $line | Out-File -Encoding ascii -Append $log
    }
    return @{ Code = $LASTEXITCODE; Text = ($lines -join "`n") }
}

# True when the build failed only because of the link error a rerun clears.
function Is-Rerunnable([string]$text) {
    if ($text -notmatch "LNK1104") { return $false }
    # a compiler error or another linker error means a real failure
    if ($text -match "error C\d{4}") { return $false }
    if ($text -match "error LNK(?!1104)\d{4}") { return $false }
    return $true
}

$summary = New-Object System.Collections.Generic.List[object]
$failed = $null
$started = Get-Date

foreach ($p in $Presets) {
    $t0 = Get-Date
    $steps = @()
    if (-not $SkipConfigure) { $steps += ,@("configure", @("cmake", "--preset", $p)) }
    $steps += ,@("build", @("cmake", "--build", "--preset", $p))
    if (-not $SkipTests) { $steps += ,@("test", @("ctest", "--preset", $p)) }

    foreach ($s in $steps) {
        $name = $s[0]
        $r = Run-Step "$p $name" $s[1]
        if ($r.Code -ne 0 -and $name -eq "build" -and (Is-Rerunnable $r.Text)) {
            Say "LNK1104 only: rerunning the build line once (docs/BUILDING.md)" "Yellow"
            $r = Run-Step "$p $name (rerun)" $s[1]
            if ($r.Code -eq 0) { $summary.Add([pscustomobject]@{ Preset = $p; Step = "build"; Result = "passed after one rerun" }) }
        }
        # C6 (ORACLE.md): spinner_e2e measures a window over 3100 ms once more, on every machine.
        # ctest hides a passing test's output, so say here when it happened and how long the
        # windows were: it must show if it ever becomes frequent (owner, 2026-12-07).
        if ($name -eq "test") {
            $reading = "build\$p\spinner_reading.txt"
            if ((Test-Path $reading) -and ((Get-Content $reading -Raw) -match "spinner_e2e window retry: first (\d+) ms.*second (\d+) ms")) {
                $summary.Add([pscustomobject]@{ Preset = $p; Step = "spinner"; Result = "window re-measured (C6): first $($Matches[1]) ms, second $($Matches[2]) ms" })
            }
        }
        if ($r.Code -ne 0) {
            $failed = "$p $name (exit code $($r.Code))"
            $summary.Add([pscustomobject]@{ Preset = $p; Step = $name; Result = "FAILED" })
            break
        }
        if ($name -eq "test" -and $r.Text -match "(\d+)% tests passed, (\d+) tests failed out of (\d+)") {
            $summary.Add([pscustomobject]@{ Preset = $p; Step = "test"; Result = "$($Matches[3] - $Matches[2])/$($Matches[3]) passed" })
        }
    }
    if ($failed) { break }
    $summary.Add([pscustomobject]@{ Preset = $p; Step = "all"; Result = ("done in {0:N0} s" -f ((Get-Date) - $t0).TotalSeconds) })
}

Say ""
Say "==== summary ====" "Cyan"
$summary | Format-Table -AutoSize | Out-String -Width 120 | ForEach-Object { Say $_.TrimEnd() }
if ($failed) {
    Say "STOPPED at the first failure: $failed" "Red"
    Say "Full output: $log" "Red"
    exit 1
}
if ($Install) {
    if ($Presets -notcontains "release") {
        Say "-Install needs the release preset in -Presets" "Red"
        exit 1
    }
    # The user's copy is where an installed front-end lives (DESIGN D24). With the service
    # installed the AI apps run the Program Files copy instead, which --install-service updates.
    # So with the service installed nothing is copied to the user's folder: there would be two
    # copies of the program, and D25 keeps one (seen on the owner's PC, 2026-12-09).
    $prefixes = @("install")
    $withService = $null -ne (Get-Service -Name "winperf-mcp" -ErrorAction SilentlyContinue)
    if (-not $withService) { $prefixes += (Join-Path $env:LOCALAPPDATA "Programs\winperf-mcp") }
    foreach ($prefix in $prefixes) {
        $r = Run-Step "install" @("cmake", "--install", "build/release", "--prefix", $prefix)
        if ($r.Code -ne 0) {
            Say "install to $(if ($prefix -eq 'install') { 'install\' } else { '%LOCALAPPDATA%\Programs\winperf-mcp' }) failed: if a copy is running, quit Claude desktop and Antigravity, then rerun with -Presets release -SkipTests -Install" "Red"
            exit 1
        }
    }
    # %LOCALAPPDATA% written as is: the expanded path holds the account name (Phase 12a item 5)
    if ($withService) {
        Say "installed: install\winperf-mcp.exe" "Green"
        Say "the service is installed, so the AI apps run the copy in Program Files, and nothing was copied to %LOCALAPPDATA%\Programs\winperf-mcp."
        Say "to update that copy and the service, in a window opened as administrator:  build\release\winperf-mcp.exe --install-service"
    } else {
        Say "installed: install\winperf-mcp.exe and %LOCALAPPDATA%\Programs\winperf-mcp\winperf-mcp.exe" "Green"
    }
}
Say ("all presets passed in {0:N0} s ({1})" -f ((Get-Date) - $started).TotalSeconds, ($Presets -join ", ")) "Green"
exit 0
