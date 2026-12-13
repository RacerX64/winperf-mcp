<#
.SYNOPSIS
  Signs one file. CI only (Phase 13, pull request 7; DESIGN D25; docs\DISTRIBUTION_NOTES.md, D).

.DESCRIPTION
  Called three ways with the same command line: by the signing job for winperf-mcp.exe, by the
  Inno Setup compiler for Setup, the uninstaller and Setup's temporary copies (its "Sign Tool"),
  and by the self-test. How it signs is read from the environment, never from an argument:

    WP_SIGN_MODE = azure      Microsoft's documented command: signtool with the Artifact Signing
                              library (WP_SIGN_DLIB) and a metadata file (WP_SIGN_METADATA),
                              timestamped by Microsoft's server. The sign-in already exists
                              (the job signed in; the library uses that).
    WP_SIGN_MODE = selftest   A throwaway certificate made on the runner (WP_SIGN_THUMBPRINT).
                              Proves the mechanics on every run without signing anything real.

  It never prints a certificate's subject. Exit code 0 when the file was signed.
#>
param([Parameter(Mandatory = $true, Position = 0)][string]$File)

$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $File)) { Write-Host "sign: no such file: $File"; exit 2 }

# signtool.exe from the Windows SDK: the newest x64 one on this machine (Microsoft: at least
# 10.0.2261.755, and not the 20348 SDK, which its library does not support)
$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$signtool = @(Get-ChildItem $kits -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^10\.0\.\d+\.\d+$' -and $_.Name -notmatch '^10\.0\.20348\.' -and (Test-Path (Join-Path $_.FullName 'x64\signtool.exe')) } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1)
if ($signtool.Count -eq 0) { Write-Host 'sign: signtool.exe was not found in the Windows SDK'; exit 2 }
$signtool = Join-Path $signtool[0].FullName 'x64\signtool.exe'

if ($env:WP_SIGN_MODE -eq 'azure') {
    foreach ($need in 'WP_SIGN_DLIB', 'WP_SIGN_METADATA') {
        $value = [Environment]::GetEnvironmentVariable($need)
        if (-not $value -or -not (Test-Path -LiteralPath $value)) { Write-Host "sign: $need is not set, or its file is missing"; exit 2 }
    }
    # /fd, /tr and /td exactly as Microsoft's page gives them. Certificates last three days,
    # so the timestamp is what keeps a signature valid afterwards.
    $arguments = @('sign', '/fd', 'SHA256', '/tr', 'http://timestamp.acs.microsoft.com', '/td', 'SHA256',
                   '/dlib', $env:WP_SIGN_DLIB, '/dmdf', $env:WP_SIGN_METADATA, $File)
} elseif ($env:WP_SIGN_MODE -eq 'selftest') {
    if ($env:WP_SIGN_THUMBPRINT -notmatch '^[0-9A-Fa-f]{40}$') { Write-Host 'sign: WP_SIGN_THUMBPRINT is not a thumbprint'; exit 2 }
    $arguments = @('sign', '/fd', 'SHA256', '/sha1', $env:WP_SIGN_THUMBPRINT, $File)
} else {
    Write-Host 'sign: WP_SIGN_MODE must be azure or selftest'
    exit 2
}

# Windows PowerShell turns a native program's error text into errors of its own when the
# preference is Stop; here the exit code decides.
$ErrorActionPreference = 'Continue'
$output = @(& $signtool @arguments 2>&1 | ForEach-Object { [string]$_ })
$code = $LASTEXITCODE
foreach ($line in $output) {
    # belt and braces: GitHub already masks the secret; the name is also removed here
    if ($env:WP_SIGN_PUBLISHER) { $line = $line.Replace($env:WP_SIGN_PUBLISHER, '(publisher)') }
    Write-Host "  signtool: $line"
}
Write-Host "sign ($($env:WP_SIGN_MODE)): $(Split-Path -Leaf $File): exit code $code"
exit $code
