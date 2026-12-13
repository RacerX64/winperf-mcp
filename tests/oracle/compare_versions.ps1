# compare_versions.ps1 - Phase 9, item 4: our version-resource reads (--dump versions) against
# .NET's FileVersionInfo (Get-Item ... .VersionInfo, the Details tab of a file's Properties).
#
# Usage (Windows PowerShell 5.1, repository root, the same elevation for both lines):
#   cmd /c "build\release\winperf-mcp.exe --dump versions > build\p9-versions-admin.json"
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_versions.ps1 build\p9-versions-admin.json
#
# For every row we read (tried, a path), it compares: the four file and product parts with
# FileMajorPart..FilePrivatePart and ProductMajorPart..ProductPrivatePart; the FileVersion,
# ProductVersion and ProductName texts. A path starting with %VAR% is expanded here with the
# environment (the server uses known folders; the two agree for the variables it accepts).
# Each distinct path is compared once.
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param([Parameter(Mandatory = $true)][string]$Dump)

$d = Get-Content -Raw -Encoding UTF8 $Dump | ConvertFrom-Json
Write-Host "dump elevated=$($d.elevated)"
foreach ($k in "process", "service", "startup", "path") {
    $s = $d.summary.$k
    if ($null -ne $s) { Write-Host ("{0,-8} rows {1}, tried {2}, read {3}, fixed {4}, no resource {5}, other error {6}, not tried {7}, {8} ms" -f $k, $s.rows, $s.tried, $s.read, $s.fixed, $s.no_resource, $s.other_error, $s.not_tried, [math]::Round($s.us / 1000.0, 1)) }
}

$seen = @{}
$n = @{ compared = 0; parts_differ = 0; text_differ = 0; ours_none_net_some = 0; net_unreadable = 0 }
$diffs = @()
foreach ($r in $d.rows) {
    if (-not $r.tried -or $null -eq $r.path) { continue }
    $p = [Environment]::ExpandEnvironmentVariables($r.path)
    if ($seen.ContainsKey($p)) { continue }
    $seen[$p] = 1
    try { $vi = (Get-Item -LiteralPath $p -ErrorAction Stop).VersionInfo } catch { $n.net_unreadable++; continue }
    $n.compared++
    $netHas = $vi.FileMajorPart -ne 0 -or $vi.FileMinorPart -ne 0 -or $vi.FileBuildPart -ne 0 -or $vi.FilePrivatePart -ne 0 -or $null -ne $vi.FileVersion
    if (-not $r.fixed) {
        if ($netHas) { $n.ours_none_net_some++; $diffs += "$p : ours none (error $($r.error)), .NET $($vi.FileVersion)" }
        continue
    }
    $fp = "$($vi.FileMajorPart).$($vi.FileMinorPart).$($vi.FileBuildPart).$($vi.FilePrivatePart)"
    $pp = "$($vi.ProductMajorPart).$($vi.ProductMinorPart).$($vi.ProductBuildPart).$($vi.ProductPrivatePart)"
    $ofp = ($r.file_parts -join "."); $opp = ($r.product_parts -join ".")
    if ($fp -ne $ofp -or $pp -ne $opp) { $n.parts_differ++; $diffs += "$p : parts ours $ofp / $opp, .NET $fp / $pp" }
    $t = @()
    if ("$($r.file_version)" -ne "$($vi.FileVersion)") { $t += "FileVersion ours [$($r.file_version)] .NET [$($vi.FileVersion)]" }
    if ("$($r.product_version)" -ne "$($vi.ProductVersion)") { $t += "ProductVersion ours [$($r.product_version)] .NET [$($vi.ProductVersion)]" }
    if ("$($r.product_name)" -ne "$($vi.ProductName)") { $t += "ProductName ours [$($r.product_name)] .NET [$($vi.ProductName)]" }
    if ($t.Count) { $n.text_differ++; $diffs += "$p : " + ($t -join "; ") }
}
Write-Host ""
Write-Host "distinct paths compared $($n.compared): parts differ $($n.parts_differ), texts differ $($n.text_differ), ours none but .NET some $($n.ours_none_net_some), unreadable by .NET $($n.net_unreadable)"
if ($diffs.Count) { Write-Host "differences (first 60):"; $diffs | Select-Object -First 60 | ForEach-Object { Write-Host "  $_" } }
