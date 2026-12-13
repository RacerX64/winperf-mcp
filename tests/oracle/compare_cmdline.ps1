# compare_cmdline.ps1 - Phase 9, Issue #4: does NtQueryInformationProcess(ProcessCommandLineInformation)
# with PROCESS_QUERY_LIMITED_INFORMATION read the same command lines as Win32_Process, and
# refuse the same ones?
#
# Usage (Windows PowerShell 5.1), right after making the dump in the same window:
#   build\release\winperf-mcp.exe --dump access > build\p9-access-user.json
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_cmdline.ps1 build\p9-access-user.json
# Run it once unelevated and once from an elevated window (a separate dump for each).
#
# Neither the dump nor this script writes a command line anywhere: the dump gives each
# one's visible length (up to the first NUL) and an FNV-1a 32 hash of those UTF-16LE bytes;
# this script hashes Win32_Process.CommandLine the same way and prints only pids, names,
# lengths and hashes.
# Processes that started or exited between the dump and the CIM query are left out
# (paired by pid and name).
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param([Parameter(Mandatory = $true)][string]$Dump)

Add-Type -TypeDefinition @"
public static class WpFnv {
    public static uint Hash(string s) {
        uint h = 2166136261;
        byte[] b = System.Text.Encoding.Unicode.GetBytes(s);
        for (int i = 0; i < b.Length; i++) { h = unchecked((h ^ b[i]) * 16777619u); }
        return h;
    }
}
"@

$failures = 0
function Check($ok, $what) {
    if ($ok) { Write-Host "ok:   $what" } else { Write-Host "FAIL: $what"; $script:failures++ }
}

Check ([WpFnv]::Hash("a") -eq 0x2B24D044) "the FNV-1a 32 of 'a' matches test_proc_cmdline (0x2B24D044)"

$d = Get-Content -Raw -Encoding UTF8 $Dump | ConvertFrom-Json
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
Write-Host "dump elevated=$($d.elevated); this window elevated=$admin"
Check ($d.elevated -eq $admin) "dump and oracle ran at the same elevation"

$cim = @{}
foreach ($p in Get-CimInstance Win32_Process) { $cim["$($p.ProcessId)|$($p.Name)"] = $p }

$n = @{ match = 0; shorter = 0; differ = 0; ours_only = 0; cim_only = 0; neither = 0; unpaired = 0 }
$differ = @(); $shorter = @(); $oursOnly = @(); $cimOnly = @()
$stages = @{}
foreach ($p in $d.processes) {
    $key = "$($p.pid)|$($p.name)"
    $c = $cim[$key]
    if ($null -eq $c) { $n.unpaired++; continue }
    $stageKey = "$($p.command_line_stage) $($p.command_line_error)"
    $stages[$stageKey] = 1 + [int]$stages[$stageKey]
    $ours = $p.command_line_stage -eq "done"
    $theirs = $null -ne $c.CommandLine
    if ($ours -and $theirs) {
        $h = '0x{0:X8}' -f [WpFnv]::Hash($c.CommandLine)
        $len = [int]$p.command_line_chars
        $hp = if ($len -le $c.CommandLine.Length) { '0x{0:X8}' -f [WpFnv]::Hash($c.CommandLine.Substring(0, $len)) } else { "" }
        if ($h -eq $p.command_line_fnv32 -and $c.CommandLine.Length -eq $len) { $n.match++ }
        elseif ($hp -eq $p.command_line_fnv32) {
            # Ours is the start of Win32_Process's text: we show less, never more (the NUL rule).
            $n.shorter++
            $shorter += "$($p.pid) $($p.name): ours $len chars, cim $($c.CommandLine.Length) chars; ours is its start"
        } else {
            $n.differ++
            $differ += "$($p.pid) $($p.name): ours $($p.command_line_chars) chars $($p.command_line_fnv32), cim $($c.CommandLine.Length) chars $h"
        }
    } elseif ($ours) {
        $n.ours_only++; $oursOnly += "$($p.pid) $($p.name) (session $($p.session)): ours $($p.command_line_chars) chars"
    } elseif ($theirs) {
        $n.cim_only++; $cimOnly += "$($p.pid) $($p.name) (session $($p.session)): ours $stageKey"
    } else { $n.neither++ }
}

Write-Host ""
Write-Host "paired: match $($n.match), ours shorter $($n.shorter), differ $($n.differ), ours only $($n.ours_only), cim only $($n.cim_only), neither $($n.neither); unpaired $($n.unpaired)"
Write-Host "our stages (paired processes):"
foreach ($k in ($stages.Keys | Sort-Object)) { Write-Host ("  {0,5}  {1}" -f $stages[$k], $k) }
if ($shorter.Count) { Write-Host "ours shorter (allowed):"; $shorter | ForEach-Object { Write-Host "  $_" } }
if ($differ.Count) { Write-Host "differ:"; $differ | ForEach-Object { Write-Host "  $_" } }
if ($oursOnly.Count) { Write-Host "ours only:"; $oursOnly | ForEach-Object { Write-Host "  $_" } }
if ($cimOnly.Count) { Write-Host "cim only:"; $cimOnly | ForEach-Object { Write-Host "  $_" } }
Write-Host ""
Check ($n.match -gt 20) "more than 20 command lines read identically by both"
Check ($n.differ -eq 0) "no command line differs where both read one, apart from ours being the start of theirs"
Write-Host "summary.command_line from the dump: $($d.summary.command_line | ConvertTo-Json -Compress); cut at a NUL: $($d.summary.command_line_nul_cut)"
if ($failures) { exit 1 } else { exit 0 }
