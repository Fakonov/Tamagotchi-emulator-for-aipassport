# tama_con.ps1 -- serial console for the tama firmware, safe to script.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_con.ps1 -Send "GATE;ROMINFO"
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_con.ps1 -Send "SAVEOUT" -Out dump.log -Seconds 3
#
# Differences against the older docs\rc\*\serial-console.ps1 (which is kept for
# reference): one encoding for the whole log (UTF-8, no UTF-16 leak from
# Tee-Object -- that is what turned log lines into "0 1 : 0 6" and broke the
# SAVEIN parser), a hard deadline for the whole run, and a clean exit when the
# device goes quiet instead of blocking on the port forever.
#
# ASCII only: Windows PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM4',
    [int]$Baud = 115200,
    [string]$Send = '',
    [int]$Seconds = 2,
    [string]$Out = ''
)

if ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $Port) {
    throw "$Port is not present (COM6 is off limits)"
}

$cmds = @()
if ($Send) {
    # Split on ';' only: ROM names / notes in a command may contain commas.
    $cmds = @($Send -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' })
}

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 300
# 4 KiB is the .NET default and a ROMOUT dump (25 KB of hex) overruns it in the
# 25 ms between two reads, which showed up as a truncated block with a bad CRC.
$sp.ReadBufferSize = 262144
$sp.DtrEnable = $false
$sp.RtsEnable = $false

$script:sw = $null
function Log([string]$text) {
    if ($script:sw) { $script:sw.WriteLine($text) }
}

function Pump([int]$ms) {
    $end = (Get-Date).AddMilliseconds($ms)
    while ((Get-Date) -lt $end) {
        $chunk = ''
        try { $chunk = $sp.ReadExisting() } catch { $chunk = '' }
        if (-not $chunk) { Start-Sleep -Milliseconds 25; continue }
        $script:buf += $chunk
        while ($script:buf.Contains("`n")) {
            $i = $script:buf.IndexOf("`n")
            $line = $script:buf.Substring(0, $i).TrimEnd("`r")
            $script:buf = $script:buf.Substring($i + 1)
            if ($line.Trim()) {
                $stamped = "{0} {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $line
                Write-Host $stamped
                Log $stamped
            }
        }
    }
}

$script:Out = $Out
$script:buf = ''
if ($Out -and ($Out -match '\.bin$')) {
    # -Out opens in truncate mode.  A typo like docs\backup\flash-2026-11-11.bin
    # would replace a full-flash backup with a few lines of text.
    throw "refusing to write a text log to a .bin path: $Out"
}

$deadline = (Get-Date).AddSeconds([Math]::Max(5, $cmds.Count * 4 + $Seconds + 5))
try {
    # Open first: otherwise a busy port throws after the log file was already
    # truncated to its header line.
    try { $sp.Open() }
    catch { throw ("cannot open {0}: {1} (serial monitor / flasher / another tab holding it?)" -f $Port, $_.Exception.Message) }
    if ($Out) {
        # A StreamWriter instead of Add-Content per line: a ROMOUT dump is 384
        # lines and one disk write per line was slow enough to lose the tail.
        $script:sw = New-Object System.IO.StreamWriter($Out, $false, (New-Object System.Text.UTF8Encoding($false)))
        Log ("# {0} @ {1} started {2} send=[{3}]" -f $Port, $Baud, (Get-Date -Format s), ($cmds -join '|'))
    }
    Pump 800
    foreach ($c in $cmds) {
        if ($c -match '^SLEEP\s+(\d+)$') { Pump ([int]$Matches[1]); continue }
        $echo = "{0} >>> {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $c
        Write-Host $echo
        Log $echo
        $sp.Write($c + "`r`n")
        Pump 1400
        if ((Get-Date) -gt $deadline) { Write-Host '[deadline reached]'; break }
    }
    Pump ($Seconds * 1000)
} finally {
    if ($script:sw) { $script:sw.Flush(); $script:sw.Close(); $script:sw = $null }
    if ($sp.IsOpen) { $sp.Close() }
    $sp.Dispose()
}
if ($Out) { Write-Host "log -> $Out" }
