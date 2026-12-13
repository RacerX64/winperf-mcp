# cmdline_units.ps1 - Phase 9, Issue #4: what our route returns for ONE named process, unit by
# unit, against Win32_Process.CommandLine for the same pid. Only for processes whose command
# line is known not to be secret (WMI hosts, audiodg): it prints the text, including anything
# after a NUL.
#
# Usage (Windows PowerShell 5.1, the same elevation for both lines):
#   cmd /c "build\release\winperf-mcp.exe --dump access pid=12612 units_pid=12612 units_count=128 > build\p9-units-12612.json"
#   powershell -ExecutionPolicy Bypass -File tests\oracle\cmdline_units.ps1 build\p9-units-12612.json
#
# Prints: Windows' Length (units) and MaximumLength (bytes), the first NUL, the number of NULs,
# our units as text (a NUL as <NUL>, anything outside printable ASCII as <U+XXXX>), the
# Win32_Process text, and each position where the two differ.
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param([Parameter(Mandatory = $true)][string]$Dump)

$d = Get-Content -Raw -Encoding UTF8 $Dump | ConvertFrom-Json
$u = $d.command_line_units
if ($null -eq $u) { Write-Host "no command_line_units in the dump (units_pid not given)"; exit 1 }
if ($u.stage -ne "done") { Write-Host "pid $($u.pid): $($u.stage) $($u.error)"; exit 1 }

Write-Host "pid $($u.pid) $($u.name): length_units $($u.length_units), maximum_length_bytes $($u.maximum_length_bytes), first_nul $($u.first_nul), nul_count $($u.nul_count), visible_chars $($u.visible_chars)"
$listed = @($u.units)
if ($listed.Count -lt $u.length_units) { Write-Host "(units $($listed[0].i)-$($listed[-1].i) of $($u.length_units) listed)" }

$ours = ""
foreach ($x in $listed) {
    $code = [Convert]::ToInt32($x.hex.Substring(2), 16)
    if ($code -eq 0) { $ours += "<NUL>" }
    elseif ($code -ge 0x20 -and $code -le 0x7E) { $ours += [char]$code }
    else { $ours += ("<U+{0:X4}>" -f $code) }
}
Write-Host "ours:  [$ours]"

$c = Get-CimInstance Win32_Process -Filter "ProcessId=$($u.pid)"
if ($null -eq $c) { Write-Host "Win32_Process: no such pid now"; exit 1 }
Write-Host "wmi:   [$($c.CommandLine)]  ($(if ($null -eq $c.CommandLine) { 'null' } else { "$($c.CommandLine.Length) chars" }))"

if ($null -ne $c.CommandLine) {
    $w = $c.CommandLine
    $diffs = @()
    $n = [Math]::Max($w.Length, $listed.Count)
    for ($k = 0; $k -lt $n; $k++) {
        $a = if ($k -lt $listed.Count) { [Convert]::ToInt32($listed[$k].hex.Substring(2), 16) } else { -1 }
        $b = if ($k -lt $w.Length) { [int][char]$w[$k] } else { -1 }
        if ($a -ne $b) {
            $diffs += ("  i={0}: ours {1} wmi {2}" -f $k, $(if ($a -lt 0) { "(end)" } else { "0x{0:X4}" -f $a }), $(if ($b -lt 0) { "(end)" } else { "0x{0:X4}" -f $b }))
        }
    }
    if ($diffs.Count -eq 0) { Write-Host "identical over the listed units" }
    else { Write-Host "differences (first 40):"; $diffs | Select-Object -First 40 | ForEach-Object { Write-Host $_ } }
}
