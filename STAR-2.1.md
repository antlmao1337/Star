# Star 2.1 for solo play

Launch Larp with series-x.cmd or series-s.cmd. Both use the same bin\larp.exe
and mods folder. ViceHook loads Star.asi automatically. Continue through the
game's start screen as usual. Once the game starts running scripts, use F4
or hold RB and tap D-pad Left to open Star. Leave the standalone Star.exe
closed while playing with ViceHook.

## Build and test

Run build_asi.cmd from a Visual Studio 2022 Community installation with
the x64 C++ tools. With Larp closed, copy build\Star.asi to Larp\mods\Star.asi.
Keep data\themes and the three catalog files under Larp\mods\Star.
Leave star_settings.ini and star_bookmarks.ini in place when updating.

Run tests\run.cmd to exercise the production UI with a local simulation
of ViceHook. The tests measure CPU time preparing frames with simulated
game queries and draw calls. They do not measure game FPS or GPU time.
The test writes its artifacts under build\tests. The other build.cmd and
CMakeLists.txt build the separate standalone application.

## What changed

Star loads shared artwork and the selected theme at startup. The first visit
to each additional theme loads its artwork once. It caches the active list
and visible descriptions, and refreshes the displayed position and clock
about ten times a second. Saving a bookmark queries the position immediately.
Active effects still update on game script ticks. With the menu closed and
no active effects, Star skips the game queries.

The top-right card shows the latest change in the current theme. Toggle
messages last two seconds. A newer change replaces the previous one.
Warnings stay visible for four seconds. The compact indicator and normal
position line remain available.

## Startup checks

Larp\mods\ViceHook.log records "plugin Star.asi loaded" at launch.
"Star UI 2.1 ready" follows once the game runs the script. "Star: missing"
identifies an unavailable texture. If the loader or plugin was deliberately
disabled, leave it disabled until you want to use mods again.
