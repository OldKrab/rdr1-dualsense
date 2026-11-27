DualSense for RDR1  v1.0.0  -  by OldKrab
==========================================

Full DualSense support for Red Dead Redemption on PC: adaptive triggers made from each gun's own data,
voice-coil haptics from the game's own sounds and steps, lightbar and PlayStation buttons - driven by what the
game is actually doing.


REQUIREMENTS
------------
- Red Dead Redemption (PC, 2024 release), story mode
- ScriptHookRDR by kepmehz - it brings the ASI loader (dinput8.dll) that loads this mod
  https://www.nexusmods.com/reddeadredemption/mods/164
- A DualSense controller on a USB cable or Bluetooth (over Bluetooth everything but the controller's speaker).
  Plug it in before or after starting the game - both work.
- Close DSX / DS4Windows, and turn Steam Input OFF for Red Dead Redemption
  (Steam -> Red Dead Redemption -> Properties -> Controller -> Disable Steam Input)
- Remove other DualSense mods - they fight over the controller


INSTALL
-------
Copy everything from this zip into the game folder - the folder with RDR.exe in it, not a subfolder
(a file one folder too deep is simply never loaded):
    DualSenseRDR1.asi
    DualSenseRDR1\  (folder with weapons.json, haptics.json, sound_labels.json, rdr1_shots.json,
                     dualsense_prompts.dds)
Start the game. Settings are created on first start in DualSenseRDR1.ini.

UNINSTALL: delete DualSenseRDR1.asi, the DualSenseRDR1 folder, DualSenseRDR1.ini and DualSenseRDR1.log.
UPDATE: copy the new files over the old ones - your DualSenseRDR1.ini is kept.
The mod changes none of the game's own files - nothing to repair afterwards.


WHAT YOU FEEL
-------------
Triggers   Every gun has its own pull, made from the game's own data for it: the time between shots, the
           clip, how it reloads, and its action (revolver hammer, lever, bolt, pump, break-open). The shot
           fires exactly when the trigger breaks. Recoil shoves back against your finger. Automatic guns
           (the Mauser, the Gatling and Browning) keep firing while held, every round kicks.
Shots      Every gun's shot is built from its own recordings in the game's sound archives.
Dead Eye   Every target you paint ticks under your finger; each shot of the volley kicks as it really fires.
           A heartbeat while it lasts.
Melee      Fists and knives kick on every blow that lands, harder when it puts someone down.
Lasso      Both triggers stiffen while you hold someone on the rope.
Horse      Hoofbeats from the game's own hooves at every gait, on the real ground (dirt, grass, mud, stone,
           gravel, wood, sand, snow, water), getting on and off, its heartbeat when it is spent.
On foot    Footsteps from John's own steps on the real ground - lighter when you walk slowly, heavier while
           you carry someone hogtied - and landings from a jump.
Water      Wading drags at every step - the deeper and the faster, the heavier; a splash as you go in.
Bushes     A rustle as you walk or ride into them, brushing while you move through.
Around you Hits you take, gunfire around you and explosions from where they go off, a heartbeat at low
           health.
Weather    Rain drops on the hat, thunder from where the lightning strikes.
Trains     Riding a train; bumps of a wagon or stagecoach.
Weapon wheel  L2/R2 click like a selector switch while you browse.
Honor      A warm swell and gold glow when honor rises, a sinking thud when it falls.
Skinning   The knife at work while you skin an animal.
Lightbar   Muzzle flash, hits, Dead Eye, the torch, wanted police flash, low health, time of day.
           Player LEDs (under the touchpad): rounds left while armed, your health for a few seconds when it
           changes, a police sweep while you're wanted.
Buttons    Rockstar's own PlayStation button icons (they ship in the game's files) in prompts and menus.
Menus      Triggers go slack and the controller goes quiet in the pause menu and loading screens.
Cutscenes  Steps, hooves, shots and hits are felt in cutscenes too.
Speaker    (off by default) Clicks for cocking, every round you load, dry fire, the weapon wheel and Dead Eye
           marks from the controller's speaker.


SETTINGS
--------
Everything is in DualSenseRDR1.ini, next to RDR.exe (every effect has its own strength, 0 = off). F9 - or
holding the PS button for a second - reloads the file in game.
Debug=1 writes details to DualSenseRDR1.log - attach it when reporting a problem.


CREDITS
-------
ScriptHookRDR by kepmehz. Game research: TheRouletteBoi's rdr-nativedb-data, the Magic-RDR tool (archive
format). nlohmann/json (MIT). Haptics over Bluetooth: the report format worked out by SAxense
(https://apps.sdore.me/SAxense).
Source code (MIT): see the mod page.


CHANGES
-------
1.0.0  First release.
