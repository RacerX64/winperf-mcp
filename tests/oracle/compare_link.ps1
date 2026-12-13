# compare_link.ps1 - Phase 9, item 2: our link facts (--dump link) against the two oracles,
# netsh wlan show interfaces and Get-NetAdapter, read immediately before and after each dump so
# that fast-changing values (the rates move with every rate adaptation) are bracketed.
#
# Usage (Windows PowerShell 5.1, repository root, Wi-Fi connected):
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_link.ps1 build\debug\winperf-mcp.exe
#
# Privacy (owner, 2026-12-04): netsh also prints the network name and the access point addresses.
# Only lines that START with one of the field names below are kept, so neither the SSID, the
# "AP BSSID" line nor the per-link "BSSID: ..., Band: ..., Channel: ..." lines are ever stored
# or printed. Nothing from netsh is echoed whole. Every line this script prints goes through Say,
# which stops the script (exit 3) instead of printing anything that looks like a hardware
# address (six hex pairs joined by ':' or '-'); the dump's JSON is checked the same way before it
# is read. A stop is a bug to report, not something to work around.
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param([string]$Exe, [int]$Rounds = 3, [switch]$SelfTest)

$hwaddr = '([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}'

function Say([string]$text) {
    if ($text -match $hwaddr) {
        [Console]::Error.WriteLine('compare_link: STOPPED - a line would have contained a hardware address; nothing printed')
        exit 3
    }
    Write-Host $text
}

# -SelfTest: proves the guard stops; it must end with exit code 3 and print no address.
if ($SelfTest) { Say 'test line 02:00:00:00:00:00'; Write-Host 'compare_link: guard did NOT stop'; exit 1 }
if (-not $Exe) { Write-Host 'usage: compare_link.ps1 <path to winperf-mcp.exe> [-Rounds n] | -SelfTest'; exit 2 }

$fields = '^\s+(Description|State|Radio type|Band|Channel|Receive rate \(Mbps\)|Transmit rate \(Mbps\)|Signal|Rssi)\s+:\s*(.*?)\s*$'

function Read-Netsh {
    $h = @{}
    foreach ($line in (netsh wlan show interfaces)) {
        if ($line -match $fields) { $h[$Matches[1]] = $Matches[2] }
    }
    return $h
}

$phy = @{ 7 = '802.11n'; 8 = '802.11ac'; 10 = '802.11ax'; 11 = '802.11be' }

function Show($name, $ours, $oracle) {
    $same = "$ours" -eq "$oracle"
    Say ("  {0,-22} ours {1,-12} oracle {2,-24} {3}" -f $name, $ours, $oracle, $(if ($same) { 'same' } else { 'DIFFERS' }))
}

for ($i = 1; $i -le $Rounds; $i++) {
    $before = Read-Netsh
    $nb = Get-NetAdapter -Physical
    $json = & $Exe --dump link | Out-String
    $after = Read-Netsh
    $na = Get-NetAdapter -Physical
    if ($json -match $hwaddr) {
        [Console]::Error.WriteLine('compare_link: STOPPED - the dump contained a hardware address; nothing printed')
        exit 3
    }
    $d = $json | ConvertFrom-Json
    Say "round $i"
    foreach ($r in $d.interfaces) {
        $a = $na | Where-Object { $_.InterfaceDescription -eq $r.description }
        $b = $nb | Where-Object { $_.InterfaceDescription -eq $r.description }
        Say ("  {0} ({1}): ours rx {2} tx {3} bps; Get-NetAdapter before rx {4} tx {5}, after rx {6} tx {7}" -f $r.alias, $r.medium, $r.rx_link_bps, $r.tx_link_bps, $b.ReceiveLinkSpeed, $b.TransmitLinkSpeed, $a.ReceiveLinkSpeed, $a.TransmitLinkSpeed)
    }
    foreach ($w in $d.wlan.interfaces) {
        $row = $w.row
        Say ("  {0}: state ours {1} (software radio {2}, hardware radio {3}), netsh {4}" -f $w.description, $row.state, $row.software_radio, $row.hardware_radio, $after['State'])
        Say ("  radio_state: ok {0}, error {1}, phys {2}" -f $w.raw.radio_state.ok, $w.raw.radio_state.error, $w.raw.radio_state.phys)
        Say ("  radio degraded: {0}" -f $(if ($null -eq $row.radio_degraded) { 'none' } else { $row.radio_degraded }))
        Say ("  realtime: ok {0}, error {1}; rssi: ok {2}, error {3}; channel: ok {4}, error {5}" -f $w.raw.realtime_connection_quality.ok, $w.raw.realtime_connection_quality.error, $w.raw.rssi.ok, $w.raw.rssi.error, $w.raw.channel_number.ok, $w.raw.channel_number.error)
        if ($row.state -ne 'connected') { continue }
        Show 'signal %' $row.link_quality ($after['Signal'] -replace '%', '')
        Show 'rssi dBm' $row.rssi $after['Rssi']
        Show 'channel' $row.channel $after['Channel']
        Show 'band' $row.band $after['Band']
        Show 'radio type' $phy[[int]$row.phy_type] $after['Radio type']
        Say ("  rates Mbps: ours rx {0} tx {1}; netsh before rx {2} tx {3}, after rx {4} tx {5}" -f ($row.rx_rate / 1000), ($row.tx_rate / 1000), $before['Receive rate (Mbps)'], $before['Transmit rate (Mbps)'], $after['Receive rate (Mbps)'], $after['Transmit rate (Mbps)'])
        Say ("  frequency {0}, bandwidth {1}, rssi from {2}, degraded {3}" -f $row.frequency, $row.bandwidth, $row.rssi_from, $row.degraded)
    }
    if ($i -lt $Rounds) { Start-Sleep -Seconds 2 }
}
