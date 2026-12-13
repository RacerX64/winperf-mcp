# drive_oracle.ps1 - the drive_health oracle (docs/ORACLE.md, "drive_health"). Run ELEVATED
# from the repository root; test-only PowerShell (D6). It only reads.
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\drive_oracle.ps1
#
# In order, so the oracle readings fall between two tool readings a few seconds apart:
#   1. drive_health through the release build    -> build\oracle-drive-tool1-<user|admin>.json
#   2. smartctl -a -j for each disk (primary)     -> build\oracle-smart-disk<N>.json
#   3. Get-StorageReliabilityCounter (secondary)  -> build\oracle-reliability.json
#   4. drive_health again                         -> build\oracle-drive-tool2.json
# smartctl's output holds serial numbers; it stays under build\, which is not committed.
# Device names from `smartctl --scan-open` on the owner's PC (2026-11-28): sda = disk 0
# (SATA), sdb = disk 1 (NVMe), sdc = disk 2 (USB, ASMedia bridge), sdd = disk 3 (USB, JMicron).

param([string]$Exe = 'build\release\winperf-mcp.exe')

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Continue'

function Stamp([string]$what) { Write-Host ((Get-Date).ToUniversalTime().ToString('HH:mm:ss.fff') + " $what") }

# smartctl: on PATH, or where the smartmontools installer puts it. An elevated window may
# not have the PATH change a per-user install made, so look in both places, and stop before
# anything is written if it is in neither.
$smart = Get-Command smartctl -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -First 1
if (-not $smart) {
    foreach ($c in (Join-Path $env:ProgramFiles 'smartmontools\bin\smartctl.exe'), (Join-Path ${env:ProgramFiles(x86)} 'smartmontools\bin\smartctl.exe')) {
        if (Test-Path $c) { $smart = $c; break }
    }
}
if (-not $smart) { Write-Host 'smartctl not found (PATH, Program Files\smartmontools\bin): nothing written'; exit 1 }
Write-Host "smartctl: $smart"
$id = [Security.Principal.WindowsIdentity]::GetCurrent()
$admin = (New-Object Security.Principal.WindowsPrincipal $id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
$suffix = if ($admin) { 'admin' } else { 'user' }
Write-Host "elevated: $admin (files end in -$suffix)"

Stamp 'drive_health (1)'
node tests\oracle\call_tool.mjs $Exe drive_health | Set-Content -Encoding UTF8 "build\oracle-drive-tool1-$suffix.json"

$disks = @(
    @{ n = 0; dev = '/dev/sda'; type = 'ata' },
    @{ n = 1; dev = '/dev/sdb'; type = 'nvme' },
    @{ n = 2; dev = '/dev/sdc'; type = 'sntasmedia' },
    @{ n = 3; dev = '/dev/sdd'; type = 'sntjmicron' }
)
foreach ($d in $disks) {
    Stamp ("smartctl disk " + $d.n)
    & $smart -a -j -d $d.type $d.dev | Set-Content -Encoding UTF8 ("build\oracle-smart-disk" + $d.n + "-$suffix.json")
}

Stamp 'Get-StorageReliabilityCounter'
try {
    Get-PhysicalDisk | ForEach-Object {
        $r = $_ | Get-StorageReliabilityCounter
        [pscustomobject]@{ DeviceId = $_.DeviceId; Temperature = $r.Temperature; Wear = $r.Wear; PowerOnHours = $r.PowerOnHours; ReadErrorsTotal = $r.ReadErrorsTotal }
    } | ConvertTo-Json | Set-Content -Encoding UTF8 "build\oracle-reliability-$suffix.json"
} catch { Write-Host ("reliability counter failed: " + $_.Exception.Message) }

Stamp 'drive_health (2)'
node tests\oracle\call_tool.mjs $Exe drive_health | Set-Content -Encoding UTF8 "build\oracle-drive-tool2-$suffix.json"
Stamp 'done: build\oracle-drive-*.json, build\oracle-smart-disk*.json, build\oracle-reliability.json'
