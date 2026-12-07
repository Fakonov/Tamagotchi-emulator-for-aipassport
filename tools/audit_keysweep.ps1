# audit_keysweep.ps1 -- key-sampling latency per cartridge slot.
# ASCII only: PowerShell 5.1 parses .ps1 as ANSI.
param(
    [string]$Port = 'COM5',
    [int]$Cycles = 2,
    [int]$KeyMs = 400,
    [string]$OutDir = 'docs\shots'
)

$names  = @('P1','P1J','P2','ANGEL','MORINO','MOTHRA','UMINO','GENJINTCH')
$bytes  = @('26','26','26','26','26','02','1C','02')
$here   = Split-Path -Parent $PSScriptRoot
$probe  = Join-Path $here 'tools\audit_probe.ps1'
$dir    = Join-Path $here $OutDir
New-Item -ItemType Directory -Force -Path $dir | Out-Null

foreach ($i in 0..7) {
    # P1 and MOTHRA were measured by hand already; keep them for completeness.
    $log = Join-Path $dir ("keysweep-slot{0}-{1}.log" -f $i, $names[$i])
    Write-Host "==== slot $i $($names[$i]) byte=$($bytes[$i]) ===="
    & powershell -NoProfile -ExecutionPolicy Bypass -File $probe `
        -Mode keylat -Slot $i -WarmupSec 10 -KeyMask 4 -KeyMs $KeyMs `
        -Cycles $Cycles -KeyByte $bytes[$i] -Port $Port -Out $log 2>&1 |
        Select-String "cycle|KEY |W 0" | ForEach-Object { $_.Line }
    Start-Sleep -Seconds 1
}
Write-Host "KEYSWEEP DONE"
