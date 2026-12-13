# ci-msvc-env.ps1 - the compiler's environment for a GitHub Actions job (Phase 14).
#
# Puts cl.exe and the Windows SDK on PATH for the steps that follow, as the "x64 Native Tools
# Command Prompt" does. CMake and Ninja are not Visual Studio's: on GitHub's runner they are
# the image's own copies, already on PATH (seen in CI run 48987859792), and this script only
# checks that both are there and prints their versions. It replaces the action
# ilammy/msvc-dev-cmd, whose newest release (v1.13.0, January 2024) targets Node.js 20, which
# GitHub's runners no longer have (build\p14-batch2.md, decisions 2 and 3).
#
# What it does, and nothing else:
#   1. finds Visual Studio with the vswhere.exe that is already on the runner;
#   2. enters the developer shell with the same lines as BUILDING.md and build-all.ps1;
#   3. hands the variables that this changed, and only those, to the following steps, by
#      writing them to the file GitHub names in GITHUB_ENV;
#   4. prints the runner image and the tools it found, and fails if cl.exe, cmake or ninja is
#      not on PATH afterwards.
# It downloads nothing, runs no Node.js, and tells Visual Studio's script not to send its
# usage report. It works in PowerShell 7 and in Windows PowerShell 5.1 (the `service` job).
#
# For a CI job only. On a PC use the three lines in BUILDING.md, or scripts\build-all.ps1.

$ErrorActionPreference = 'Stop'

function Fail([string]$why) {
    Write-Host "::error title=ci-msvc-env.ps1::$why"
    Write-Host "ci-msvc-env.ps1: $why"
    exit 1
}

if (-not $env:GITHUB_ENV -or -not (Test-Path -LiteralPath $env:GITHUB_ENV)) {
    Fail 'this script is for a GitHub Actions job: GITHUB_ENV names no file. On a PC, see BUILDING.md.'
}

$image = if ($env:ImageOS) { $env:ImageOS } else { '(not given)' }
$imageVersion = if ($env:ImageVersion) { $env:ImageVersion } else { '(not given)' }
"runner image: $image, version $imageVersion; PowerShell $($PSVersionTable.PSVersion)"

# ---- 1. find Visual Studio ------------------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path -LiteralPath $vswhere)) { Fail "vswhere.exe is not on this runner (looked in $vswhere)" }
$vs = & $vswhere -latest -products * -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $vs) { Fail "vswhere.exe found no Visual Studio (exit code $LASTEXITCODE)" }
$vs = @($vs)[0]
$module = Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
if (-not (Test-Path -LiteralPath $module)) { Fail "Visual Studio at $vs has no developer shell module ($module)" }
"Visual Studio: $vs"

# ---- 2. enter the developer shell, remembering the environment before ------------------------
$before = @{}
foreach ($v in Get-ChildItem Env:) { $before[$v.Name] = $v.Value }
$env:VSCMD_SKIP_SENDTELEMETRY = '1' # Visual Studio's script would otherwise report its use
$before['VSCMD_SKIP_SENDTELEMETRY'] = '1' # only this step needs it: not handed on
try {
    Import-Module $module
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
} catch {
    Fail "entering the developer shell failed: $($_.Exception.Message)"
}

# ---- 3. hand on what changed -----------------------------------------------------------------
# Never handed on, whatever happened to them: GitHub's own variables, and PowerShell's module
# path, which differs between PowerShell 7 and 5.1 and is not the compiler's business.
$never = '^(GITHUB_|RUNNER_|ACTIONS_)|^PSModulePath$'
$utf8 = New-Object System.Text.UTF8Encoding $false # no byte-order mark: GitHub reads the file as UTF-8
$text = New-Object System.Text.StringBuilder
$names = @()
foreach ($v in Get-ChildItem Env: | Sort-Object Name) {
    if ($v.Name -match $never) { continue }
    if ($before.ContainsKey($v.Name) -and $before[$v.Name] -ceq $v.Value) { continue }
    if ($v.Value -match "[\r\n]") { Fail "the variable $($v.Name) holds a line break; it cannot be handed on safely" }
    # GitHub's form for a value that may hold any character: NAME<<MARK, the value, MARK.
    $mark = "wp_env_$([guid]::NewGuid().ToString('N'))"
    [void]$text.Append("$($v.Name)<<$mark`n$($v.Value)`n$mark`n")
    $names += $v.Name
}
if ($names.Count -eq 0) { Fail 'the developer shell changed no variable: nothing would reach the next step' }
try {
    [System.IO.File]::AppendAllText($env:GITHUB_ENV, $text.ToString(), $utf8)
} catch {
    Fail "the variables could not be written to GITHUB_ENV: $($_.Exception.Message)"
}
$oldPath = @(([string]$before['Path']) -split ';' | Where-Object { $_ })
$newPath = @($env:Path -split ';' | Where-Object { $_ })
$added = @($newPath | Where-Object { $oldPath -notcontains $_ })
"handed to the following steps: $($names.Count) variables that changed ($($names -join ', '))"
"PATH: $($oldPath.Count) folders before, $($newPath.Count) after, $($added.Count) new"

# ---- 4. the tools are there ------------------------------------------------------------------
foreach ($tool in 'cl.exe', 'cmake.exe', 'ninja.exe') {
    $found = Get-Command $tool -ErrorAction SilentlyContinue
    if (-not $found) { Fail "$tool is not on PATH after entering the developer shell" }
    "${tool}: $($found.Source)"
}
# cl prints its version on the error stream; cmd joins the two streams, so PowerShell 5.1 does
# not take the line for an error.
"cl:    $(@(cmd /c 'cl 2>&1')[0])"
"cmake: $(@(cmake --version)[0])"
"ninja: $(@(ninja --version)[0])"
exit 0
