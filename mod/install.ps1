# Installs DualSense for RDR1 into the Red Dead Redemption folder (developer install from mod\build).
#   - your DualSenseRDR1.ini is kept if it already exists
#   - files of the pre-release name (DualSenseRDR.*) are moved to the new name
# Usage: powershell -ExecutionPolicy Bypass -File install.ps1 [-GameDir "D:\Games\Red Dead Redemption"]
param([string]$GameDir = "")
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$lab = Join-Path $here "..\tools\trigger_lab\data"
$extra = Join-Path $here "data"

function Find-GameDir {
    $cands = @()
    try {
        $steam = (Get-ItemProperty "HKCU:\Software\Valve\Steam").SteamPath -replace "/", "\"
        $cands += Join-Path $steam "steamapps\common\Red Dead Redemption"
        $vdf = Join-Path $steam "steamapps\libraryfolders.vdf"
        if (Test-Path $vdf) {
            Select-String -Path $vdf -Pattern '"path"\s+"(.+)"' | ForEach-Object {
                $cands += Join-Path ($_.Matches[0].Groups[1].Value -replace "\\\\", "\") "steamapps\common\Red Dead Redemption"
            }
        }
    } catch {}
    $cands += "C:\Program Files\Rockstar Games\Red Dead Redemption", "C:\Games\Red Dead Redemption"
    return $cands | Where-Object { Test-Path (Join-Path $_ "RDR.exe") } | Select-Object -First 1
}

if (-not $GameDir) { $GameDir = Find-GameDir }
if (-not $GameDir -or -not (Test-Path (Join-Path $GameDir "RDR.exe"))) { throw "Red Dead Redemption not found - pass -GameDir" }
if (Get-Process -Name RDR -ErrorAction SilentlyContinue) { throw "Close Red Dead Redemption first." }
Write-Host "Game: $GameDir"

$asi = Join-Path $here "build\DualSenseRDR1.asi"
if (-not (Test-Path $asi)) { throw "Build the mod first (build\DualSenseRDR1.asi missing)" }
foreach ($req in "ScriptHookRDR.dll", "dinput8.dll") {
    if (-not (Test-Path (Join-Path $GameDir $req))) { Write-Warning "$req is missing - install ScriptHookRDR (it brings the ASI loader)" }
}

# 1. the pre-release name: keep its settings and learned data under the new name
$data = Join-Path $GameDir "DualSenseRDR1"
New-Item -ItemType Directory -Force $data | Out-Null
$old = Join-Path $GameDir "DualSenseRDR"
if (Test-Path $old) {
    foreach ($f in "learned.json", "materials.json", "calibration.json") {
        $p = Join-Path $old $f
        if ((Test-Path $p) -and -not (Test-Path (Join-Path $data $f))) { Copy-Item $p (Join-Path $data $f) }
    }
    # kept (renamed), not deleted: anything else in it stays yours
    $keep = Join-Path $GameDir "DualSenseRDR.old"
    if (-not (Test-Path $keep)) { Rename-Item $old "DualSenseRDR.old" }
}
$oldIni = Join-Path $GameDir "DualSenseRDR.ini"
$ini = Join-Path $GameDir "DualSenseRDR1.ini"
if ((Test-Path $oldIni) -and -not (Test-Path $ini)) { Move-Item $oldIni $ini }
foreach ($f in "DualSenseRDR.asi", "DualSenseRDR.ini", "DualSenseRDR.log", "DualSenseRDR.prev.log", "DualSenseRDR.crash.log") {
    $p = Join-Path $GameDir $f
    if (Test-Path $p) { Remove-Item $p }
}

# 2. the mod and its data
Copy-Item $asi (Join-Path $GameDir "DualSenseRDR1.asi") -Force
foreach ($f in "weapons.json", "haptics.json", "calibration.json", "sound_labels.json") {
    $src = Join-Path $lab $f
    $dst = Join-Path $data $f
    if ($f -eq "calibration.json" -and (Test-Path $dst)) { continue }   # your calibration stays
    if (Test-Path $src) { Copy-Item $src $dst -Force; Write-Host "  data: $f" }
}
foreach ($f in "rdr1_shots.json", "dualsense_prompts.dds") {
    Copy-Item (Join-Path $extra $f) (Join-Path $data $f) -Force
    Write-Host "  data: $f"
}
Write-Host "Installed DualSenseRDR1.asi"

# 3. things that would fight over the controller
if (Get-Process -Name DSX, DS4Windows -ErrorAction SilentlyContinue) {
    Write-Warning "DSX / DS4Windows is running - quit it before playing (it overwrites trigger effects)."
}
Write-Host "Done. Settings: $GameDir\DualSenseRDR1.ini (created on first start). Log: DualSenseRDR1.log"
