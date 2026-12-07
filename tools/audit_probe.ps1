# audit_probe.ps1 -- one long-lived serial session for the tama audit.
# ASCII only: Windows PowerShell 5.1 parses .ps1 as ANSI.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\audit_probe.ps1 -Mode steady -Slot 0 -WindowSec 60
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\audit_probe.ps1 -Mode keylat -Slot 3 -KeyMask 4 -KeyMs 120 -Cycles 5
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\audit_probe.ps1 -Mode sweep -WindowSec 30
#
# Modes:
#   steady : ROMBOOT slot -> warmup -> PERF(clear) -> window -> PERF(read)
#   keylat : ROMBOOT slot -> warmup -> repeat { KEY mask ms -> WATCH keybyte 12 10 }
#   sweep  : steady for all eight slots, appending to -Out
param(
    [string]$Port = 'COM5',
    [int]$Baud = 115200,
    [string]$Mode = 'steady',
    [int]$Slot = 0,
    [int]$WarmupSec = 12,
    [int]$WindowSec = 60,
    [int]$KeyMask = 4,
    [int]$KeyMs = 120,
    [int]$Cycles = 5,
    [string]$KeyByte = '26',
    [string]$Out = ''
)

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 200
$sp.ReadBufferSize = 262144
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.Open()
Start-Sleep -Milliseconds 300
$sp.DiscardInBuffer()

$script:lines = New-Object System.Collections.Generic.List[string]

function Emit([string]$text) {
    $stamped = "{0} {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $text
    Write-Host $stamped
    $script:lines.Add($stamped) | Out-Null
    if ($Out) { Set-Content -Path $Out -Value $script:lines -Encoding UTF8 }
}

function Pump([int]$ms) {
    $end = (Get-Date).AddMilliseconds($ms)
    $buf = ''
    while ((Get-Date) -lt $end) {
        $chunk = ''
        try { $chunk = $sp.ReadExisting() } catch { $chunk = '' }
        if (-not $chunk) { Start-Sleep -Milliseconds 10; continue }
        $buf += $chunk
        while ($buf.Contains("`n")) {
            $i = $buf.IndexOf("`n")
            $line = $buf.Substring(0, $i).TrimEnd("`r")
            $buf = $buf.Substring($i + 1)
            if ($line.Trim()) { Emit $line }
        }
    }
    if ($buf.Trim()) { Emit $buf.Trim() }
}

function SendCmd([string]$cmd, [int]$ms) {
    Emit ">>> $cmd"
    $sp.Write("$cmd`r`n")
    Pump $ms
}

function SteadyOne([int]$slot, [string]$name, [int]$warm, [int]$win) {
    SendCmd "ROMBOOT $slot" 2500
    Pump ($warm * 1000)
    SendCmd "PERF" 800          # clears the counters
    Pump ($win * 1000)
    SendCmd "PERF" 1500         # reads the clean window
}

switch ($Mode) {
    'steady' {
        $names = @('P1','P1J','P2','ANGEL','MORINO','MOTHRA','UMINO','GENJINTCH')
        SteadyOne $Slot $names[$Slot] $WarmupSec $WindowSec
    }
    'sweep' {
        $names = @('P1','P1J','P2','ANGEL','MORINO','MOTHRA','UMINO','GENJINTCH')
        Emit "SWEEP start warm=${WarmupSec}s window=${WindowSec}s"
        foreach ($i in 0..7) {
            Emit "==== SLOT $i $($names[$i]) ===="
            SteadyOne $i $names[$i] $WarmupSec $WindowSec
            Pump 1500
        }
        Emit "SWEEP done"
    }
    'keylat' {
        $names = @('P1','P1J','P2','ANGEL','MORINO','MOTHRA','UMINO','GENJINTCH')
        SendCmd "ROMBOOT $Slot" 2500
        Pump ($WarmupSec * 1000)
        SendCmd "PEEK $KeyByte 1 1" 400
        for ($c = 0; $c -lt $Cycles; $c++) {
            Emit "---- cycle $c mask=$KeyMask ----"
            # Start the sampler first: WATCH is advanced from the frame loop, so
            # it needs a frame to arm.  The key then lands inside the window.
            SendCmd "WATCH $KeyByte 40 5" 120
            SendCmd "KEY $KeyMask $KeyMs" 300
            Pump 1500
        }
    }
    default { throw "unknown mode $Mode" }
}

$sp.Close()
Emit "DONE"
