# check_versions_tool.ps1 - Phase 9, item 4: the five version fields as the three tools report
# them, against .NET's FileVersionInfo (Get-Item ... .VersionInfo; the Details tab of the file's
# Properties shows the same numbers), and the size each call grows by.
#
# Usage (Windows PowerShell 5.1, repository root, the service installed from the same build):
#   powershell -ExecutionPolicy Bypass -File tests\oracle\check_versions_tool.ps1 -Exe build\release\winperf-mcp.exe `
#       -Process iCUE.exe,crashpad_handler.exe -Service iCUEUpdateService,EABackgroundService -Startup iCUE
#
# -Process: file names of running processes (the first pid of each is used; process_detail);
# -Service: service names (services_overview filter=all include_versions=true top_n=200);
# -Startup: startup entries by their `entry` (startup_items include_versions=true).
# For each it prints our five fields, then .NET's for the same file, and "same" or the difference.
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string[]]$Process = @(),
    [string[]]$Service = @(),
    [string[]]$Startup = @()
)

# With powershell -File, "-Process a.exe,b.exe" arrives as one string: split on commas.
$Process = @($Process | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$Service = @($Service | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$Startup = @($Startup | ForEach-Object { $_ -split "," } | Where-Object { $_ })

function Call([string[]]$CallArgs) {
    $err = [System.IO.Path]::GetTempFileName()
    $out = & node tests\oracle\call_tool.mjs $Exe @CallArgs 2> $err
    # PowerShell 5.1 may prefix a native program's stderr lines, so match anywhere in the line.
    $size = (Get-Content $err | ForEach-Object { if ($_ -match "size: (\d+) characters") { "$($Matches[1]) characters" } }) -join " "
    Remove-Item $err
    if ($LASTEXITCODE -ne 0) { Write-Host "call failed: $CallArgs"; return $null }
    Write-Host ("  {0}: {1}" -f ($CallArgs -join " "), $size)
    return (($out -join "`n") | ConvertFrom-Json)
}

function Show($label, $row, [string]$path) {
    $ours = "file [{0}] {1} / product [{2}] {3} / name [{4}]" -f $row.file_version, (@($row.file_version_parts) -join "."),
        $row.product_version, (@($row.product_version_parts) -join "."), $row.product_name
    Write-Host "$label"
    Write-Host "  path: $path"
    Write-Host "  ours: $ours"
    if (-not $path) { Write-Host "  .NET: (no path)"; return }
    try { $vi = (Get-Item -LiteralPath ([Environment]::ExpandEnvironmentVariables($path)) -ErrorAction Stop).VersionInfo }
    catch { Write-Host "  .NET: unreadable ($($_.Exception.Message))"; return }
    $fp = "$($vi.FileMajorPart).$($vi.FileMinorPart).$($vi.FileBuildPart).$($vi.FilePrivatePart)"
    $pp = "$($vi.ProductMajorPart).$($vi.ProductMinorPart).$($vi.ProductBuildPart).$($vi.ProductPrivatePart)"
    Write-Host ("  .NET: file [{0}] {1} / product [{2}] {3} / name [{4}]" -f $vi.FileVersion, $fp, $vi.ProductVersion, $pp, $vi.ProductName)
    $none = ($null -eq $vi.FileVersion -and $fp -eq "0.0.0.0")
    if ($none) { Write-Host ("  {0}" -f $(if ($null -eq $row.file_version_parts) { "same: no version information" } else { "DIFFERENT: .NET sees none" })) }
    elseif ((@($row.file_version_parts) -join ".") -eq $fp -and (@($row.product_version_parts) -join ".") -eq $pp) { Write-Host "  parts: same" }
    else { Write-Host "  parts: DIFFERENT" }
}

Write-Host "sizes (compact JSON):"
foreach ($name in $Process) {
    $p = Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($name)) -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($null -eq $p) { Write-Host "process $name : not running"; continue }
    $r = Call @("process_detail", "pid=$($p.Id)", "window_seconds=1")
    if ($null -eq $r) { continue }
    Show "process $name (pid $($p.Id)), via_service $($r.via_service)" $r.data $r.data.image_path
    foreach ($e in $r.degraded) { if ($e.fields -contains "file_version") { Write-Host "  degraded: $($e.reason)" } }
}
if ($Service.Count) {
    $null = Call @("services_overview", "filter=all", "top_n=200", "window_seconds=1")
    $r = Call @("services_overview", "filter=all", "top_n=200", "window_seconds=1", "include_versions=true")
    foreach ($name in $Service) {
        $row = $r.data.services | Where-Object { $_.name -eq $name } | Select-Object -First 1
        if ($null -eq $row) { Write-Host "service $name : not listed"; continue }
        Show "service $name, via_service $($r.via_service)" $row $row.executable
    }
    foreach ($e in $r.degraded) { if ($e.fields -contains "services.file_version") { Write-Host "  degraded: $($e.reason)" } }
}
if ($Startup.Count) {
    $null = Call @("startup_items")
    $r = Call @("startup_items", "include_versions=true")
    foreach ($name in $Startup) {
        $row = $r.data.items | Where-Object { $_.entry -eq $name } | Select-Object -First 1
        if ($null -eq $row) { Write-Host "startup $name : not listed"; continue }
        Show "startup entry $name" $row $row.executable
    }
    foreach ($e in $r.degraded) { if ($e.fields -contains "items.file_version") { Write-Host "  degraded: $($e.reason)" } }
}
