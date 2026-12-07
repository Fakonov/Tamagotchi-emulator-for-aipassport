# lat_test.ps1 -- drive the firmware-side key latency probe over the console.
# ASCII only: PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM5',
    [int]$Cycles = 6,
    [string]$Key = 'A',
    [int]$HoldMs = 120
)

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.ReadTimeout = 150
$sp.ReadBufferSize = 262144
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.Open()
Start-Sleep -Milliseconds 300
$sp.DiscardInBuffer()

function Pump([int]$ms) {
    $end = (Get-Date).AddMilliseconds($ms)
    $buf = ''
    while ((Get-Date) -lt $end) {
        $chunk = ''
        try { $chunk = $sp.ReadExisting() } catch { $chunk = '' }
        if (-not $chunk) { Start-Sleep -Milliseconds 8; continue }
        $buf += $chunk
        while ($buf.Contains("`n")) {
            $i = $buf.IndexOf("`n")
            $line = $buf.Substring(0, $i).TrimEnd("`r")
            $buf = $buf.Substring($i + 1)
            if ($line.Trim()) { Write-Host ("{0} {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $line) }
        }
    }
}

function Send([string]$cmd) { $sp.Write("$cmd`r`n") }

Pump 300
Send "LAT"                      # clear any stale window
Pump 400

for ($i = 0; $i -lt $Cycles; $i++) {
    Write-Host "---- press $i $Key ----"
    Send "BTN $Key 1"
    Pump $HoldMs
    Send "BTN $Key 0"
    Pump 260
}

Send "LAT"
Pump 1200
$sp.Close()
