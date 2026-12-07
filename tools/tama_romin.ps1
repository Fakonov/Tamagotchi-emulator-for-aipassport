# tama_romin.ps1 -- push a ROM file into a slot over the USB console.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_romin.ps1 `
#       -Slot 0 -Rom "C:\...\TamagotchiP1.bin" -Name P1
#
# Protocol (rom_import_cmd in main/digimon_app.c):
#   host:  ROMIN <slot> <len> <crc32-hex> <name>
#   dev :  ROMREADY <slot> <len>
#   host:  hex lines (even length, <= 95 chars), then ROMEND
#   dev :  ROMOK <slot> <len> <crc32>   (or ROMBAD ...)
#
# Exit code: 0 = ROMOK seen, 1 = anything else.  V1.0 keeps four slots (0..3).
#
# ASCII only: Windows PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM4',
    [int]$Baud = 115200,
    [int]$Slot = 0,
    [string]$Rom = '',
    [string]$Name = '',
    [int]$TimeoutSec = 120
)

$ErrorActionPreference = 'Stop'

$ROMSLOTS = 8          # firmware DG_ROM_SLOTS
$ROM_MAX  = 16384      # DG_ROM_MAX_LEN
$LINE_HEX = 80         # 40 bytes per line, well below the firmware's 95-char cap

if ($Port -eq 'COM6') { throw "COM6 is off limits (another board is using it)" }
if (-not $Rom -or -not [System.IO.File]::Exists($Rom)) { throw "Rom file not found: $Rom" }
if ($Slot -lt 0 -or $Slot -ge $ROMSLOTS) {
    throw ("Slot {0} out of range 0..{1} (firmware DG_ROM_SLOTS={1}+1-1)" -f $Slot, ($ROMSLOTS - 1))
}

$romPath = (Resolve-Path -LiteralPath $Rom).ProviderPath
$bytes = [System.IO.File]::ReadAllBytes($romPath)
if ($bytes.Length -eq 0 -or $bytes.Length -gt $ROM_MAX) {
    throw ("ROM size {0} B outside 1..{1}" -f $bytes.Length, $ROM_MAX)
}
if ($bytes.Length -ne 12288 -and $bytes.Length -ne 16384) {
    Write-Host ("WARN  {0} B is not 12288/16384; the firmware will treat it as an unknown model" -f $bytes.Length)
}

if (-not $Name) {
    $Name = [System.IO.Path]::GetFileNameWithoutExtension($romPath).ToUpper()
    if ($Name.Length -gt 11) { $Name = $Name.Substring(0, 11) }
}

# CRC32 for the ROMIN header line.  Python's zlib is the reference (identical to
# the firmware's dg_crc32), but the path is not hardcoded: PATH python is tried
# next, and if neither exists we send 00000000 -- the firmware treats a zero
# expect_crc as "do not check" and still reports the real value in ROMOK.
# (A pure-PowerShell CRC is not worth it: -bxor/-shr promote to Int32 and every
# [uint32] cast above 0x7FFFFFFF throws.)
function Get-Crc32Hex([string]$path) {
    $candidates = @()
    if (Test-Path -LiteralPath '<workstation>\py311\python.exe') {
        $candidates += '<workstation>\py311\python.exe'
    }
    $candidates += 'python'
    foreach ($py in $candidates) {
        try {
            $out = & $py -c "import zlib,sys;print('%08x'%(zlib.crc32(open(sys.argv[1],'rb').read())&0xffffffff))" $path 2>$null
            $hex = (($out -join '') -replace '\s', '').ToLower()
            if ($hex -match '^[0-9a-f]{8}$') { return $hex }
        } catch { }
    }
    Write-Host "WARN  no python for CRC32: sending 00000000, the device will report the real CRC in ROMOK"
    return '00000000'
}

$crc = Get-Crc32Hex $romPath
if ($crc -notmatch '^[0-9a-f]{8}$') { throw "bad CRC value: $crc" }

Write-Host ("ROM   {0}  {1} B  crc {2}  -> slot {3} on {4}" -f $Name, $bytes.Length, $crc, $Slot, $Port)

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 500
$sp.WriteTimeout = 3000

$script:buf = ''
$script:tail = New-Object System.Collections.Generic.List[string]

function Pump([int]$ms) {
    $end = (Get-Date).AddMilliseconds($ms)
    while ((Get-Date) -lt $end) {
        try { $chunk = $sp.ReadExisting() } catch { $chunk = '' }
        if ($chunk) {
            $script:buf += $chunk
            while ($script:buf -match "`n") {
                $i = $script:buf.IndexOf("`n")
                $line = $script:buf.Substring(0, $i).TrimEnd("`r")
                $script:buf = $script:buf.Substring($i + 1)
                if ($line) {
                    # Pump drains $buf, so the completion check has to look at
                    # these remembered lines -- the old code tested $buf and
                    # therefore could never see ROMOK / ROMBAD.
                    $script:tail.Add($line)
                    while ($script:tail.Count -gt 400) { $script:tail.RemoveAt(0) }
                    Write-Host ("  | " + $line)
                }
            }
        } else {
            Start-Sleep -Milliseconds 5
        }
    }
}

function Find-Line([string]$pattern) {
    foreach ($l in $script:tail) { if ($l -match $pattern) { return $l } }
    return $null
}

function Wait-Line([string]$pattern, [int]$timeoutMs) {
    $deadline = (Get-Date).AddMilliseconds($timeoutMs)
    while ((Get-Date) -lt $deadline) {
        $hit = Find-Line $pattern
        if ($hit) { return $hit }
        Pump 100
    }
    return $null
}

$code = 1
try {
    try { $sp.Open() }
    catch { throw ("cannot open {0}: {1} (serial monitor / flasher / another tab holding it?)" -f $Port, $_.Exception.Message) }

    # USB-Serial-JTAG: an asserted DTR holds the chip in reset, so the console
    # never answers and the handshake times out ("device never sent ROMREADY").
    # tama_shot.ps1 and tama_con.ps1 already release both lines; ROMIN did not.
    $sp.DtrEnable = $false
    $sp.RtsEnable = $false

    Pump 600
    $sp.Write(("ROMIN {0} {1} {2} {3}`r`n" -f $Slot, $bytes.Length, $crc, $Name))

    # Wait for the handshake instead of guessing with a fixed delay: without it the
    # hex lines are silently dropped when the device never saw the command.
    # The console sometimes glues the handshake onto the tail of a status line
    # (con_printf does not always emit a newline), so match anywhere in the line.
    $ready = Wait-Line ('ROMREADY\s+{0}\s+{1}\s*$' -f $Slot, $bytes.Length) 5000
    if (-not $ready) {
        $bad = Find-Line '^ROMBAD'
        throw ("device never sent ROMREADY" + $(if ($bad) { " -- it said: $bad" } else { "" }))
    }

    $hex = New-Object System.Text.StringBuilder
    foreach ($b in $bytes) { [void]$hex.Append($b.ToString('x2')) }
    $hexs = $hex.ToString()

    $sent = 0
    for ($i = 0; $i -lt $hexs.Length; $i += $LINE_HEX) {
        $n = [Math]::Min($LINE_HEX, $hexs.Length - $i)
        $sp.Write($hexs.Substring($i, $n) + "`r`n")
        $sent += [int]($n / 2)
        if (($sent % 4096) -lt ($LINE_HEX / 2)) { Pump 60 }   # let the USB FIFO drain
    }
    Pump 200
    $sp.Write("ROMEND`r`n")

    $ok = Wait-Line 'ROMOK\s+' ($TimeoutSec * 1000)
    if ($ok) {
        Write-Host ("OK    " + $ok)
        $code = 0
    } else {
        $bad = Find-Line '^ROMBAD'
        if ($bad) { throw ("device rejected the upload: " + $bad) }
        throw "no ROMOK within $TimeoutSec s"
    }
    Pump 400
} catch {
    Write-Host ("FAIL  " + $_.Exception.Message)
    $code = 1
} finally {
    if ($sp.IsOpen) { $sp.Close() }
    $sp.Dispose()
}

exit $code

