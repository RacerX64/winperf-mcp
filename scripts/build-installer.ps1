<#
.SYNOPSIS
  Builds the winperf-mcp installer with Inno Setup (Phase 13; installer\winperf-mcp.iss).

.DESCRIPTION
  Downloads nothing. It needs Inno Setup 6.7.4 already installed (docs\DISTRIBUTION_NOTES.md,
  section G, says where it comes from and how to check the download); without it, or with
  another version, it stops with one sentence.

  The installer is written to installer\out\.

.PARAMETER Test
  For CI's tests only: packs the debug build and makes a setup that accepts a planted settings
  file. Such a setup is named ...-test.exe and is never released.

.PARAMETER Sign
  For CI's signing job only (a tag's run): the compiler calls installer\ci\sign.ps1 for Setup,
  the uninstaller and Setup's temporary copies, as Inno Setup's "Sign Tool". How that script
  signs comes from the environment the job set up. A test build is never signed this way.

.PARAMETER SelfTest
  For CI only: proves the signing mechanics with a throwaway certificate made on the runner.
  Packs -ExePath into a test-flavoured setup, written to installer\out\selftest\. Never kept.

.PARAMETER BigFont
  For CI's layout check only, with -Test: compiles the pages with a larger dialog font (in
  points), as a display set to 150% or 200% shows them. Written to installer\out\font<N>\.

.PARAMETER ExePath
  The winperf-mcp.exe to pack, when it is not the build tree's own (the signed copy; the self-test).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\build-installer.ps1
#>
param([switch]$Test, [switch]$Sign, [switch]$SelfTest, [string]$ExePath, [int]$BigFont)

$ErrorActionPreference = 'Stop'
$needed = '6.7.4'
$root = Split-Path -Parent $PSScriptRoot

# Where Inno Setup registered itself: for this account, or for all users.
$inno = $null
foreach ($key in 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1',
                 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1',
                 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1') {
    if (Test-Path $key) { $inno = Get-ItemProperty $key; break }
}
if ($null -eq $inno) {
    Write-Host "Stopped: Inno Setup $needed is not installed on this PC, and this script downloads nothing (docs\DISTRIBUTION_NOTES.md, section G, says where to get it and how to check the file)."
    exit 2
}
if ($inno.DisplayVersion -ne $needed) {
    Write-Host "Stopped: this PC has Inno Setup $($inno.DisplayVersion), and the installer is built with exactly $needed (docs\DISTRIBUTION_NOTES.md, section G)."
    exit 2
}
$iscc = Join-Path $inno.InstallLocation 'ISCC.exe'
if (-not (Test-Path $iscc)) {
    Write-Host "Stopped: Inno Setup $needed is registered, but its compiler is not at $iscc."
    exit 2
}

# The program's version, from the one place it is written.
$header = Get-Content (Join-Path $root 'src\version.h') -Raw
if ($header -notmatch '#define\s+WP_SERVER_VERSION\s+"([0-9]+\.[0-9]+\.[0-9]+)"') {
    Write-Host 'Stopped: the version could not be read from src\version.h.'
    exit 2
}
$version = $Matches[1]

if ($BigFont -and -not $Test) {
    Write-Host 'Stopped: -BigFont is for a test build (-Test).'
    exit 2
}
if ($Sign -and $Test) {
    Write-Host 'Stopped: a test build is never signed.'
    exit 2
}
if (($Sign -or $SelfTest) -and @('azure', 'selftest') -notcontains $env:WP_SIGN_MODE) {
    Write-Host 'Stopped: -Sign and -SelfTest are for CI, which sets WP_SIGN_MODE first (installer\ci\sign.ps1).'
    exit 2
}
if ($SelfTest -and $env:WP_SIGN_MODE -ne 'selftest') {
    Write-Host 'Stopped: -SelfTest signs only with the throwaway certificate (WP_SIGN_MODE=selftest).'
    exit 2
}
$preset = if ($Test) { 'debug' } else { 'release' }
$exe = if ($ExePath) { $ExePath } else { Join-Path $root "build\$preset\winperf-mcp.exe" }
if (-not (Test-Path $exe)) {
    Write-Host "Stopped: $exe does not exist; build the $preset preset first (scripts\build-all.ps1)."
    exit 2
}
$exe = (Resolve-Path $exe).Path

$arguments = @("/DAppVer=$version", "/DExePath=$exe")
if ($Test) { $arguments += '/DTestBuild' }
if ($SelfTest) { $arguments += @('/DTestBuild', '/DSelfTest', '/DSigned', "/O$(Join-Path $root 'installer\out\selftest')") }
if ($Sign) { $arguments += '/DSigned' }
if ($BigFont) { $arguments += @("/DBigFont=$BigFont", "/O$(Join-Path $root "installer\out\font$BigFont")") }
if ($Sign -or $SelfTest) {
    # Inno Setup's "Sign Tool": a name and the command the compiler runs for each file it signs.
    # $f is the compiler's own placeholder for the quoted file name and $q for a quote, so this
    # string is single-quoted: PowerShell must not read them as its own variables.
    # /S and /O are the short forms of --signtool and --output-dir (the compiler's help).
    $signScript = Join-Path $root 'installer\ci\sign.ps1'
    $arguments += ('/Swpsign=powershell.exe -NoProfile -ExecutionPolicy Bypass -File $q' + $signScript + '$q $f')
}
$arguments += (Join-Path $root 'installer\winperf-mcp.iss')
Write-Host "Inno Setup $needed, winperf-mcp $version, packing $exe"
& $iscc @arguments
if ($LASTEXITCODE -ne 0) {
    Write-Host "Stopped: the Inno Setup compiler exited with $LASTEXITCODE."
    exit 1
}
$name = if ($Test -or $SelfTest) { "winperf-mcp-setup-$version-test.exe" } else { "winperf-mcp-setup-$version.exe" }
$out = if ($SelfTest) { Join-Path $root "installer\out\selftest\$name" } elseif ($BigFont) { Join-Path $root "installer\out\font$BigFont\$name" } else { Join-Path $root "installer\out\$name" }
$file = Get-Item $out
Write-Host "Built $($file.FullName) ($([int]($file.Length / 1KB)) KB)"
