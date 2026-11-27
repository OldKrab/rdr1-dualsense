# DualSense for RDR1

Full DualSense support for Red Dead Redemption on PC — adaptive triggers made from each gun's own data,
voice-coil haptics from the game's own sounds and steps, lightbar and PlayStation buttons, driven by what the game
is actually doing (ScriptHookRDR `.asi` mod).

Players: download it from the [GitHub release](https://github.com/OldKrab/rdr1-dualsense/releases/latest) and read
`release/README.txt`.

## Repository layout
| Path | What |
|---|---|
| `mod/` | The mod (C++20, CMake + MinGW-w64). `mod/README.md`: build, install, where each effect comes from. |
| `mod/src/` | Controller I/O (HID, WASAPI haptics & speaker), trigger engine, game state (natives, the game's footstep call), features. |
| `mod/data/` | The game's gun-sound table (`rdr1_shots.json`) and the PlayStation button atlas (`dualsense_prompts.dds`). |
| `tools/trigger_lab/data/` | `weapons.json` (trigger profiles) and `haptics.json` (haptic recipes). |
| `tools/weapons/`, `tools/audio/`, `tools/surfaces/`, `tools/icons/` | Generators: trigger profiles from the game's weapon data, the gun-sound table, the ground table, the button atlas. |
| `tools/rpf6/` | Reads the game's RPF6 archives (the key is read from your own `RDR.exe`). |
| `tools/dev/` | Release script. |
| `release/` | Player README. |

## Build
```powershell
cmake -S mod -B mod/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build mod/build
powershell -ExecutionPolicy Bypass -File mod/install.ps1
powershell -ExecutionPolicy Bypass -File tools/dev/make_release.ps1
```

## Credits
ScriptHookRDR by kepmehz.

## License
MIT — see `LICENSE`. Uses nlohmann/json (MIT).
