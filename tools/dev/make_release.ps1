# Builds the release zip: release\DualSenseRDR1-v<version>.zip
#   DualSenseRDR1.asi, DualSenseRDR1\ (weapons, haptics, sound labels, the game's gun-sound table, PlayStation button
#   icons), README.txt, LICENSE.txt
# Your personal calibration.json / learned.json are NOT included (players get estimated zones + auto-align).
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$version = (Select-String -Path "$root\mod\src\common.h" -Pattern 'kVersion = "([^"]+)"').Matches[0].Groups[1].Value
$asi = "$root\mod\build\DualSenseRDR1.asi"
if (-not (Test-Path $asi)) { throw "build the mod first" }
# (no self-test here: dsr1_test.exe is the standalone runner - it takes over the controller)

$stage = "$root\release\stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
try {
    New-Item -ItemType Directory -Force "$stage\DualSenseRDR1" | Out-Null
    Copy-Item $asi $stage
    foreach ($f in "weapons.json", "haptics.json", "sound_labels.json") { Copy-Item "$root\tools\trigger_lab\data\$f" "$stage\DualSenseRDR1\" }
    foreach ($f in "rdr1_shots.json", "dualsense_prompts.dds") { Copy-Item "$root\mod\data\$f" "$stage\DualSenseRDR1\" }
    Copy-Item "$root\release\README.txt" $stage
    Copy-Item "$root\LICENSE" "$stage\LICENSE.txt"

    $zip = "$root\release\DualSenseRDR1-v$version.zip"
    if (Test-Path $zip) { Remove-Item $zip }
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        $stageFull = (Resolve-Path $stage).Path
        Get-ChildItem $stageFull -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring($stageFull.Length + 1).Replace('\', '/')
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $rel, [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally {
        $archive.Dispose()
    }
    Get-Item $zip | Select-Object Name, Length
} finally {
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
}
