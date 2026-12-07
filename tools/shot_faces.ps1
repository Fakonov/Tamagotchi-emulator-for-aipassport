$py   = "<workstation>\py311\python.exe"
$node = "<workstation>\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\node\bin\node.exe"
$root = "<workstation>\Desktop\dsh sth\tama dg roms\tama roms"
$skin = "<workspace>\tama-passport\docs\ui-m1\skins"
$tools = "<workspace>\tama-passport\tools"

$pairs = @(
  @("P1","TamagotchiP1.bin"),
  @("P1J","TamagotchiP1J.bin"),
  @("P2","TamagotchiP2.bin"),
  @("ANGEL","TamagotchiAngel.bin"),
  @("MORINO","TamagotchiMorino.bin"),
  @("MOTHRA","TamagotchiMothra.bin"),
  @("UMINO","TamagotchiUmino.bin"),
  @("GENJINTCH","TamagotchiGenjintch.bin")
)
$skins = @("P1","P1J","P2","ANGEL","MORINO","MOTHRA","UMINO","GENJINTCH")

foreach ($p in $pairs) {
    $name = $p[0]
    $rom  = $p[1]
    $bin  = Join-Path $skin ("t_$name.bin")
    $a = @("$tools\mk_full_bin.py", "--out", $bin, "--rom", "0=$root\$rom`:$name")
    for ($i = 0; $i -lt 8; $i++) {
        $a += "--skin"
        $a += "$i=$skin\$($skins[$i]).565"
    }
    & $py -X utf8 @a | Out-Null
    & $node "$tools\tama_sim_ui.mjs" $bin (Join-Path $skin ("shot_$name")) boot | Out-Null
    Write-Output "done $name"
}

