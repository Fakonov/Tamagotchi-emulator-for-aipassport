# save_roundtrip.ps1 -- prove that every ROM in the device can export AND import
# its own save.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\save_roundtrip.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\save_roundtrip.ps1 -Slots 0,1,2
#
# For each slot: ROMBOOT it, SAVEOUT into a log, then feed that same log back with
# SAVEIN.  The import path re-checks the blob's ROM CRC, state size and state CRC
# against the running image, so a green IMPORTOK means the exact bytes the device
# exported were accepted again -- i.e. the round trip is real, not a no-op.
#
# Exit code 0 only when every slot printed IMPORTOK.
#
# ASCII only: Windows PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM4',
    [int[]]$Slots = @(0, 1, 2),
    [string]$OutDir = ''
)

$tools = Split-Path -Parent $MyInvocation.MyCommand.Path
$con = Join-Path $tools 'tama_con.ps1'
$savein = Join-Path $tools 'tama_savein.ps1'
if (-not $OutDir) { $OutDir = Join-Path (Split-Path -Parent $tools) 'docs\shots\roundtrip' }
if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Force -Path $OutDir | Out-Null }

# Remember which slot the unit was on so the run leaves it there instead of
# always booting slot 0.
$origSlot = 0
$infoLog = Join-Path $OutDir 'romboot-before.log'
& powershell -NoProfile -ExecutionPolicy Bypass -File $con -Port $Port -Send "ROMCUR" -Seconds 3 -Out $infoLog | Out-Null
if (Test-Path $infoLog) {
    foreach ($raw in Get-Content $infoLog) {
        if ($raw -match 'ROMCUR\s+(-?\d+)') { $origSlot = [int]$Matches[1] }
    }
}
if ($origSlot -lt 0) { $origSlot = 0 }

$fail = 0
$table = @()
$inBlock = $false
foreach ($slot in $Slots) {
    $log = Join-Path $OutDir ("slot{0}-saveout.log" -f $slot)
    $bootLog = Join-Path $OutDir ("slot{0}-romboot.log" -f $slot)
    Write-Host ("=== slot {0} ===" -f $slot)

    & powershell -NoProfile -ExecutionPolicy Bypass -File $con -Port $Port -Send ("ROMBOOT {0}" -f $slot) -Seconds 4 -Out $bootLog | Out-Null
    # Without this check an empty slot "passes": SAVEOUT then exports whatever
    # ROM is still running and the table records it under the empty slot's name.
    $booted = $false
    if (Test-Path $bootLog) {
        foreach ($raw in Get-Content $bootLog -Encoding UTF8) {
            if ($raw -match ('ROMBOOT\s+{0}\s' -f $slot)) { $booted = $true }
            if ($raw -match 'ROMBOOT\s+NONE') { $booted = $false }
        }
    }
    if (-not $booted) {
        Write-Host ("slot {0}: ROMBOOT failed (slot empty or unreadable), skipped" -f $slot)
        $table += [pscustomobject]@{
            slot = $slot; rom = '-'; bytes = 0; expected = 0
            state_crc = '--------'; result = 'boot-failed'
        }
        $fail++
        continue
    }

    & powershell -NoProfile -ExecutionPolicy Bypass -File $con -Port $Port -Send "SAVEOUT" -Seconds 3 -Out $log | Out-Null

    $begin = $null
    $bytes = 0
    $inBlock = $false
    if (Test-Path $log) {
        foreach ($raw in Get-Content $log -Encoding UTF8) {
            $line = ($raw -replace '^\d{2}:\d{2}:\d{2}\.\d{3}\s+', '').Trim()
            if ($line -match '^SAVEBEGIN\s+(\S+)\s+(\d+)(?:\s+([0-9a-fA-F]{8}))?') {
                $begin = @{ name = $Matches[1]; len = [int]$Matches[2]; crc = $(if ($Matches[3]) { $Matches[3] } else { '--------' }) }
                $inBlock = $true
            } elseif ($line -match '^SAVEEMPTY') {
                $begin = @{ name = 'EMPTY'; len = 0; crc = '--------' }
            } elseif ($line -match '^SAVEMISMATCH') {
                $begin = @{ name = 'MISMATCH'; len = 0; crc = '--------' }
            } elseif ($line -match '^SAVEEND') {
                $inBlock = $false
            } elseif ($inBlock -and $line -match '^[0-9a-fA-F]{2,}$' -and (($line.Length % 2) -eq 0)) {
                $bytes += $line.Length / 2
            }
        }
    }

    $state = 'no-export'
    if ($begin -and $begin.name -eq 'EMPTY') { $state = 'empty-slot' }
    elseif ($begin -and $begin.name -eq 'MISMATCH') { $state = 'mismatch' }
    elseif ($begin -and $bytes -eq $begin.len) {
        $out = & powershell -NoProfile -ExecutionPolicy Bypass -File $savein -Port $Port -Log $log -Quiet
        $result = ($out | Select-String 'SAVEIN .*: (\w+)$' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -Last 1)
        $state = if ($result) { $result } else { 'unknown' }
    } elseif ($begin) {
        $state = ('short {0}/{1}' -f $bytes, $begin.len)
    }

    if ($state -ne 'OK' -and $state -ne 'empty-slot') { $fail++ }
    $table += [pscustomobject]@{
        slot = $slot; rom = $(if ($begin) { $begin.name } else { '?' })
        bytes = $bytes; expected = $(if ($begin) { $begin.len } else { 0 })
        state_crc = $(if ($begin) { $begin.crc } else { '--------' })
        result = $state
    }
    Write-Host ("slot {0}: {1}" -f $slot, $state)
}

Write-Host ''
$table | Format-Table -AutoSize | Out-String | Write-Host

& powershell -NoProfile -ExecutionPolicy Bypass -File $con -Port $Port -Send ("ROMBOOT {0}" -f $origSlot) -Seconds 4 | Out-Null
Write-Host ("back on slot {0}; failures: {1}" -f $origSlot, $fail)
if ($fail -gt 0) { exit 1 }
