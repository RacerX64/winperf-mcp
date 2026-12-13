<#
.SYNOPSIS
  Checks one signed file before it is used. CI only (Phase 13, pull request 7).

.DESCRIPTION
  Fails (exit 1) unless: the signature is valid; the signer is the expected one; the signer's
  key is RSA (Smart App Control does not accept ECC signatures); and, with -RequireTimestamp,
  the signature carries a timestamp (the certificates last three days).

  The expected signer is given by name (-Publisher, compared with the certificate's common name)
  or by thumbprint (-Thumbprint, for the self-test). The certificate's subject is never
  printed: the line says "publisher: as expected" or the check fails.
#>
param(
    [Parameter(Mandatory = $true, Position = 0)][string]$File,
    [string]$Publisher,
    [string]$Thumbprint,
    [switch]$RequireTimestamp
)

$ErrorActionPreference = 'Stop'
$name = Split-Path -Leaf $File
$failed = New-Object System.Collections.Generic.List[string]
if (-not (Test-Path -LiteralPath $File)) { Write-Host "check: no such file: $File"; exit 1 }
if (-not $Publisher -and -not $Thumbprint) { Write-Host 'check: give -Publisher or -Thumbprint'; exit 2 }

$sig = Get-AuthenticodeSignature -LiteralPath $File
Write-Host "check: $name"
Write-Host "  signature: $($sig.Status)"
if ($sig.Status -ne 'Valid') { $failed.Add('the signature is not valid') }

$cert = $sig.SignerCertificate
if ($null -eq $cert) {
    $failed.Add('the file has no signer')
} else {
    if ($Thumbprint) {
        $same = $cert.Thumbprint -eq $Thumbprint
    } else {
        $cn = $cert.GetNameInfo([System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false)
        $same = $cn -ceq $Publisher
    }
    if ($same) { Write-Host '  publisher: as expected' } else { Write-Host '  publisher: NOT the expected one'; $failed.Add('the publisher is not the expected one') }

    $algorithm = $cert.PublicKey.Oid.FriendlyName
    $rsa = $null
    try { $rsa = [System.Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPublicKey($cert) } catch { }
    if ($null -ne $rsa) {
        Write-Host "  signer's key: RSA, $($rsa.KeySize) bits"
    } else {
        Write-Host "  signer's key: $algorithm"
        $failed.Add("the signer's key is $algorithm, not RSA")
    }
    Write-Host "  certificate valid from $($cert.NotBefore.ToString('yyyy-MM-dd')) to $($cert.NotAfter.ToString('yyyy-MM-dd'))"

    # the chain's root, by name (Microsoft's root for the real thing); never the signer's own subject
    $chain = New-Object System.Security.Cryptography.X509Certificates.X509Chain
    $chain.ChainPolicy.RevocationMode = [System.Security.Cryptography.X509Certificates.X509RevocationMode]::NoCheck
    [void]$chain.Build($cert)
    if ($chain.ChainElements.Count -gt 1) {
        $rootCert = $chain.ChainElements[$chain.ChainElements.Count - 1].Certificate
        Write-Host "  chain: $($chain.ChainElements.Count) certificates; root: $($rootCert.GetNameInfo([System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false))"
    } else {
        Write-Host '  chain: the certificate stands alone (the self-test)'
    }
}

$stamp = $sig.TimeStamperCertificate
if ($null -ne $stamp) {
    Write-Host "  timestamp: present, by $($stamp.GetNameInfo([System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false))"
} else {
    Write-Host '  timestamp: none'
    if ($RequireTimestamp) { $failed.Add('the signature has no timestamp') }
}

if ($failed.Count -gt 0) {
    foreach ($f in $failed) { Write-Host "  FAILED: $f" }
    exit 1
}
Write-Host '  ok'
exit 0
