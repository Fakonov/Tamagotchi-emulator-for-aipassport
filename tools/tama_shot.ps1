# tama_shot.ps1 -- ask the tama firmware for a screenshot and save the raw dump
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_shot.ps1 -Out shots.txt
#   python tools\tama_shot.py shots.txt out.png
#
# Read/write is plain System.IO.Ports, so no pyserial is needed.  The firmware
# streams STRIP/STRIPEND blocks (see shot_flush_cb in main/digimon_app.c);
# everything else on the wire is log noise and is kept in the dump on purpose.
#
# ASCII only: Windows PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM4',
    [int]$Baud = 115200,
    [int]$TimeoutSec = 20,
    [string]$Out = '<workspace>\tama-passport\docs\shots\shot.txt'
)

if ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $Port) {
    throw "$Port is not present (COM6 is off limits)"
}

$dir = Split-Path $Out -Parent
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 500
$sp.ReadBufferSize = 65536
$sp.NewLine = "`n"
$sp.DtrEnable = $false
$sp.RtsEnable = $false

function Pump([System.IO.StreamWriter]$w, [int]$ms) {
    $end = (Get-Date).AddMilliseconds($ms)
    while ((Get-Date) -lt $end) {
        try { $chunk = $sp.ReadExisting() } catch { $chunk = '' }
        if ($chunk) {
            $script:buf += $chunk
            while ($script:buf -match "`n") {
                $i = $script:buf.IndexOf("`n")
                $line = $script:buf.Substring(0, $i).TrimEnd("`r")
                $script:buf = $script:buf.Substring($i + 1)
                $w.WriteLine($line)
                if ($line -match '^STRIPEND') { $script:strips++ }
                if ($line -match '^STRIP ') { $script:started = $true }
            }
        } else {
            Start-Sleep -Milliseconds 5
        }
    }
    $w.Flush()
}

$script:buf = ''
$script:strips = 0
$script:started = $false

$w = New-Object System.IO.StreamWriter($Out, $false, [System.Text.Encoding]::ASCII)
try {
    $sp.Open()
    Pump $w 400                    # drain boot chatter
    # Two passes: a lost line costs one row, and the second pass overwrites that
    # row with identical pixels (the parser pastes strips by coordinate).
    for ($pass = 1; $pass -le 2; $pass++) {
        $script:started = $false
        $before = $script:strips
        $sp.Write("SHOT`r`n")
        $deadline = (Get-Date).AddSeconds($TimeoutSec)
        while ((Get-Date) -lt $deadline) {
            Pump $w 200
            if ($script:started -and ($script:strips - $before) -ge 6) { break }
        }
        Start-Sleep -Milliseconds 200
    }
} finally {
    $w.Close()
    if ($sp.IsOpen) { $sp.Close() }
    $sp.Dispose()
}
Write-Host ("dump -> {0}  strips={1}" -f $Out, $script:strips)

