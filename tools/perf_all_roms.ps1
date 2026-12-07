param(
    [string]$Port = "COM5",
    [int]$WarmupSec = 14,
    [int]$WindowSec = 40,
    [string]$Out = "docs\shots\perf-all-roms.log"
)

# Baseline sweep: boot each cartridge slot, let it settle, then read PERF over a
# fixed window.  PERF clears its counters when it prints, so the reading covers
# everything since the previous PERF -- one call per slot is enough.
#
# Why 14 s warm-up: the 16K models run their own date/time setup dialogue for
# about 4.6 s after reset, and the first frame after a slot swap does a full
# canvas rebuild.  Reading earlier measures the boot, not the steady state.

$names = @('P1', 'P1J', 'P2', 'ANGEL', 'MORINO', 'MOTHRA', 'UMINO', 'GENJINTCH')
$here = Split-Path -Parent $PSScriptRoot
$con = Join-Path $here 'tools\tama_con.ps1'
$log = Join-Path $here $Out
$lines = New-Object System.Collections.Generic.List[string]

function Say([string]$text) {
    Write-Host $text
    $lines.Add($text) | Out-Null
    Set-Content -Path $log -Value $lines -Encoding UTF8
}

Say "PERF-sweep start $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') port=$Port warmup=${WarmupSec}s window=${WindowSec}s"

foreach ($i in 0..7) {
    $name = $names[$i]
    & powershell -NoProfile -ExecutionPolicy Bypass -File $con -Port $Port -Send "ROMBOOT $i" -Seconds 2 2>&1 |
        Select-String "ROMBOOT|boot|fail" | ForEach-Object { $_.Line } | Out-Null
    Start-Sleep -Seconds $WarmupSec
    Start-Sleep -Seconds $WindowSec
    $raw = & powershell -NoProfile -ExecutionPolicy Bypass -File $con -Port $Port -Send "PERF" -Seconds 3 2>&1
    $perf = ($raw | Select-String "PERF frames=" | Select-Object -Last 1)
    if ($perf) { Say ("SLOT {0} {1,-10} {2}" -f $i, $name, $perf.Line.Trim()) }
    else { Say ("SLOT {0} {1,-10} NO-ANSWER" -f $i, $name) }
    Start-Sleep -Seconds 2
}

Say "PERF-sweep done $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
