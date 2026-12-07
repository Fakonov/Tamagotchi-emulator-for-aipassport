# tama_savein.ps1 -- feed a SAVEOUT dump back into the tama console (SAVEIN).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_savein.ps1 `
#       -Log docs\shots\p1-saveout.log
#
# The dump is a console log, so the parser is defensive: the timestamp is
# stripped, only "SAVEBEGIN" .. "SAVEEND" is replayed, and every line in between
# must be pure even-length hex.  The byte count has to match the length declared
# on the SAVEBEGIN line -- a short block is reported here instead of being fed to
# the ROM, which is what turned the old attempts into 30-second timeouts with no
# explanation.
#
# The ROM of the target slot must be the active one (ROMBOOT it first): the
# firmware checks the blob's ROM CRC against the running image and rejects a
# mismatch with IMPORTBAD.
#
# ASCII only: Windows PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM4',
    [int]$Baud = 115200,
    [string]$Log = '',
    [int]$TimeoutSec = 45,
    [switch]$Quiet
)

if (-not $Log -or -not (Test-Path $Log)) { throw "Log not found: $Log" }
if ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $Port) {
    throw "$Port is not present (COM6 is off limits)"
}

# ---- parse the dump -------------------------------------------------------
$begin = $null
$hex = New-Object System.Collections.Generic.List[string]
$seenEnd = $false
foreach ($raw in Get-Content $Log) {
    $line = ($raw -replace '^\d{2}:\d{2}:\d{2}\.\d{3}\s+', '').Trim()
    if (-not $begin) {
        if ($line -match '^SAVEBEGIN\s+(\S+)\s+(\d+)') {
            $begin = @{ name = $Matches[1]; len = [int]$Matches[2]; line = $line }
        }
        continue
    }
    if ($line -match '^SAVEEND') { $seenEnd = $true; break }
    if ($line -match '^[0-9a-fA-F]{2,}$' -and (($line.Length % 2) -eq 0)) { $hex.Add($line) }
}
if (-not $begin) { throw "no SAVEBEGIN line in $Log" }
if (-not $seenEnd) { throw "no SAVEEND line in $Log (dump truncated)" }

$bytes = 0
foreach ($h in $hex) { $bytes += $h.Length / 2 }
if ($bytes -ne $begin.len) {
    throw ("dump is short: {0} of {1} bytes -- re-run SAVEOUT" -f $bytes, $begin.len)
}
if (-not $Quiet) {
    Write-Host ("dump {0}: {1} B in {2} hex lines" -f $begin.name, $bytes, $hex.Count)
}

# ---- replay ---------------------------------------------------------------
$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 300
$sp.WriteTimeout = 3000
$sp.DtrEnable = $false
$sp.RtsEnable = $false

$script:buf = ''
$script:tail = ''
function Pump([int]$ms) {
    $end = (Get-Date).AddMilliseconds($ms)
    while ((Get-Date) -lt $end) {
        $chunk = ''
        try { $chunk = $sp.ReadExisting() } catch { $chunk = '' }
        if (-not $chunk) { Start-Sleep -Milliseconds 20; continue }
        $script:buf += $chunk
        while ($script:buf.Contains("`n")) {
            $i = $script:buf.IndexOf("`n")
            $line = $script:buf.Substring(0, $i).TrimEnd("`r")
            $script:buf = $script:buf.Substring($i + 1)
            if ($line.Trim()) {
                $script:tail += $line + "`n"
                if (-not $Quiet) { Write-Host ("  | " + $line) }
            }
        }
    }
}

function Attempt {
    $script:tail = ''
    $sp.Write("SAVEIN`r`n")
    $ready = (Get-Date).AddSeconds(12)
    while ((Get-Date) -lt $ready) {
        Pump 250
        if ($script:tail -match 'IMPORTREADY') { break }
    }
    if (-not ($script:tail -match 'IMPORTREADY')) { return 'NOREADY' }
    # Header first -- the firmware only starts collecting bytes after it sees
    # SAVEBEGIN, so the old version (which replayed the hex lines only) had every
    # line rejected as a stray and timed out with 0 bytes in.
    $sp.Write($begin.line + "`r`n")
    Start-Sleep -Milliseconds 80
    foreach ($h in $hex) { $sp.Write($h + "`r`n"); Start-Sleep -Milliseconds 25 }
    $sp.Write("SAVEEND`r`n")
    $done = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $done) {
        Pump 300
        if ($script:tail -match 'IMPORTOK') { return 'OK' }
        if ($script:tail -match 'IMPORTBAD|IMPORTFAIL') { return 'BAD' }
    }
    return 'TIMEOUT'
}

$result = 'NOREADY'
try {
    $sp.Open()
    Pump 600
    for ($i = 1; $i -le 2; $i++) {
        $result = Attempt
        if ($result -eq 'OK') { break }
        if ($result -eq 'BAD') { break }        # CRC mismatch: retrying is pointless
        if (-not $Quiet) { Write-Host ("[attempt {0}: {1}, retrying]" -f $i, $result) }
        Pump 800
    }
} finally {
    if ($sp.IsOpen) { $sp.Close() }
    $sp.Dispose()
}

Write-Host ("SAVEIN {0}: {1}" -f $begin.name, $result)
if ($result -ne 'OK') { exit 1 }
