<#
.SYNOPSIS
  Gets Microsoft's Artifact Signing library (the "dlib" that signtool.exe loads) at a pinned
  version, and proves it genuine before it is used. CI only (Phase 13, pull request 7).

.DESCRIPTION
  Reads DLIB_VERSION, DLIB_URL, DLIB_SHA256 and DLIB_PUBLISHER from the environment (written in
  the workflow). Three checks: the package's SHA-256 is the one written in the workflow; the
  library inside carries a valid signature; and that signature's publisher is the expected one.
  With -Discover an empty DLIB_SHA256 is allowed and the fingerprint is printed, so it can be
  pinned; the signing job never uses -Discover.

  Writes WP_SIGN_DLIB (the library's path) to the job's environment.
#>
param([switch]$Discover)

$ErrorActionPreference = 'Stop'
$package = Join-Path $env:RUNNER_TEMP "artifact-signing-client-$($env:DLIB_VERSION).zip"
$folder = Join-Path $env:RUNNER_TEMP "artifact-signing-client-$($env:DLIB_VERSION)"
Invoke-WebRequest -Uri $env:DLIB_URL -OutFile $package
$hash = (Get-FileHash $package -Algorithm SHA256).Hash.ToLower()
"library package: $((Get-Item $package).Length) bytes, SHA-256 $hash"
if ($env:DLIB_SHA256) {
    if ($hash -ne $env:DLIB_SHA256.ToLower()) { throw 'the package is not the one pinned in the workflow (SHA-256 differs)' }
    'SHA-256: as written in the workflow'
} elseif ($Discover) {
    'SHA-256: NOT PINNED YET (discovery). The signing job refuses to run until it is.'
} else {
    throw 'DLIB_SHA256 is empty: the library is not pinned'
}
if (Test-Path $folder) { Remove-Item $folder -Recurse -Force }
Expand-Archive -Path $package -DestinationPath $folder
$dll = @(Get-ChildItem $folder -Recurse -Filter 'Azure.CodeSigning.Dlib.dll' | Where-Object { $_.FullName -match '\\x64\\' })
if ($dll.Count -ne 1) { throw "expected one x64 Azure.CodeSigning.Dlib.dll in the package, found $($dll.Count)" }
$sig = Get-AuthenticodeSignature $dll[0].FullName
$signer = if ($sig.SignerCertificate) { $sig.SignerCertificate.GetNameInfo([System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false) } else { '(none)' }
"library: $($dll[0].FullName.Substring($folder.Length + 1)), file version $($dll[0].VersionInfo.FileVersion)"
"signature: $($sig.Status); signed by: $signer"
if ($sig.Status -ne 'Valid') { throw 'the library has no valid signature' }
if ($signer -ne $env:DLIB_PUBLISHER) { throw "the library is signed by '$signer', not by '$($env:DLIB_PUBLISHER)'" }
"WP_SIGN_DLIB=$($dll[0].FullName)" >> $env:GITHUB_ENV
