# build_local.ps1 -- build the tama firmware.
#
# History:
#   * 2026-11-05: created so PS 5.1 would stop tripping over export.ps1's stderr
#     ($ErrorActionPreference = 'Stop' turned its progress output into a
#     terminating error).
#   * 2026-12-02: the project moved to <repo>.  As on the
#     digimon sibling, `export.ps1` + a bare `idf.py` no longer work here: the
#     bare `python` on PATH is 3.8.2 and has no click, so idf.py dies with
#     "No module named 'click'".  This script now assembles PATH by hand and
#     calls idf.py through the IDF venv's own Python.  $PSScriptRoot anchors the
#     project root, so a future move needs no edit.
#
# If a tool directory is upgraded, bump the version segment below.
# `idf.py --version` printing "ESP-IDF v5.5.3" is the sanity check.
$ErrorActionPreference = 'Continue'

$IDF   = "%USERPROFILE%\idf-setup\esp-idf-5.5.3"
$TOOLS = "%USERPROFILE%\.espressif"
$PY    = "$TOOLS\python_env\idf5.5_py3.11_env\Scripts\python.exe"
$ROOT  = $PSScriptRoot

$env:IDF_PATH            = $IDF
$env:IDF_TOOLS_PATH      = $TOOLS
$env:IDF_PYTHON_ENV_PATH = "$TOOLS\python_env\idf5.5_py3.11_env"

# idf.py's link step needs ESP_ROM_ELF_DIR when PATH is assembled by hand
# instead of by export.ps1; without it the build dies with OSError after the
# link.  Pick the newest installed esp-rom-elfs.
if (-not $env:ESP_ROM_ELF_DIR) {
    $romelfs = Join-Path $TOOLS 'tools\esp-rom-elfs'
    if (Test-Path $romelfs) {
        $pick = Get-ChildItem $romelfs -Directory |
                Sort-Object Name -Descending | Select-Object -First 1
        if ($pick) { $env:ESP_ROM_ELF_DIR = $pick.FullName }
    }
}

$toolPath = @(
    "$TOOLS\tools\riscv32-esp-elf\esp-14.2.0_20251107\riscv32-esp-elf\bin",
    "$TOOLS\tools\ninja\1.12.1",
    "$TOOLS\tools\cmake\3.30.2\bin",
    "$TOOLS\tools\ccache\4.12.1",
    "$TOOLS\tools\idf-exe\1.0.3",
    "%USERPROFILE%\py311",
    "%USERPROFILE%\py311\Scripts"
) -join ';'
$env:Path = $toolPath + ";" + $env:Path

Push-Location "$ROOT\firmware\tama-passport"
try {
    & $PY "$IDF\tools\idf.py" build
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
"BUILD_EXIT=$code"
exit $code
