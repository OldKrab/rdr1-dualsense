# Removes DualSense for RDR1 from the Red Dead Redemption folder.
# Usage: powershell -ExecutionPolicy Bypass -File uninstall.ps1 [-GameDir "..."] [-KeepSettings]
param([string]$GameDir = "", [switch]$KeepSettings)
$ErrorActionPreference = "Stop"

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
foreach ($f in "DualSenseRDR1.asi", "DualSenseRDR1.log", "DualSenseRDR1.prev.log", "DualSenseRDR1.crash.log") {
    $p = Join-Path $GameDir $f
    if (Test-Path $p) { Remove-Item $p; Write-Host "Removed $f" }
}
if (-not $KeepSettings) {
    $ini = Join-Path $GameDir "DualSenseRDR1.ini"
    if (Test-Path $ini) { Remove-Item $ini }
    $data = Join-Path $GameDir "DualSenseRDR1"
    if (Test-Path $data) { Remove-Item $data -Recurse }
}
Write-Host "Done."
