<img width="1548" height="846" alt="star-intro" src="https://github.com/user-attachments/assets/77c338c4-835b-454d-aecc-e5251da75b48" />

# Star — GTA VI Mod Menu (ViceHook ASI)

**Star** is a native C++20 in-process mod menu (`Star.asi`) built for GTA VI (`1.0.2.1`, build `1794606036`) using [ViceHook](https://github.com/0x000NULL/vicehook) on Vodka, Larp, and compatible ViceHook launchers.

## Features

- **Player:** God Mode, **Staying Alive (Natural Godmode)** (locks Hunger, Fatigue, and Dirtiness, prevents Body Weight, Muscle, and Stat decay, and gently restores vitals), NoClip (free-fly on foot or in vehicle with adjustable speed), No Ragdoll, Infinite Stamina, Unlimited Focus, Run Speed multiplier, Never Wanted / Wanted Star selector, **Clear Police Identity** (erases active witnesses, law recognition, and suspect/vehicle descriptions), Invisibility, and Heal & Clean.
- **Bodyguards:** Spawn 1–7 armed bodyguards (Quick `+1` or `Spawn Crew (4)`), 4 model presets (Tactical Crew, Partner Clone, Street Enforcer, Security Guard), 5 weapon loadouts (Pistol, SMG, Assault Rifle, Shotgun, Heavy Tactical), **Defend Me** vs **Raid & Rob** combat stances, Bodyguard God Mode, automatic vehicle boarding, squad heal/rearm, and regroup warp.
- **Fight Club MMA:** Directional grappling, clinches, double-leg/rear takedowns, ground-and-pound, choke submissions with opponent counter-resistance, verified brawling styles (`bs_bjj`, `bs_lucia`, `bs_counter`), difficulty presets, opponent AI grapples, ring anti-stuck recovery, and instant Fight Club venue teleports.
- **Stats & Criminal Profile (Jason & Lucia):** Target Both, Jason, or Lucia to set Criminal Profile (`Professional`, `Hardened`, `Violent`, `Psycho`, `Irredeemable`, or fine-tune score with Auto-Hold) and max or edit Health, Stamina, Endurance, Focus, Strength, Body Muscle, Grit, and Body Weight via verified GTA VI 1.0.2.1 script natives (`0x4FA3A918D3A62600`, `0xB99BA0E3611EFFBB`, `0x7EC277E8679C958F`, `0xC9441974E6FA0BD7`).
- **Camera & View:** Ultra-Wide vertical FOV override (`45°–130°`) with verified `FocalLengthToFov` byte-patch + quick presets and clean restore on unload.
- **Vehicles, Car Handling Tuner, Vehicle Armor & Star Radio:**
  - Categorized spawner covering 361 GTA VI vehicles, Spawn Inside, Despawn Previous, Repair & Wash, Indestructible Vehicle, Auto-Repair, Seatbelt, Engine Power Boost, Instant Turbo Push, Flip Upright, and Delete Vehicle.
  - **Car Handling Tuner:** Live per-vehicle Weight/Mass, Surface Grip (`Ice/Drift`, `Wet Street`, `Sport`, `Track Slicks`, `Super Glue`), Drift Slip (`reduceGrip`), Brakes & Handbrake, Steering Angle, Drive Power, Top Speed Boost, Suspension/Ride Height, Gears Offset, plus ready-made **Drift**, **Grip / Track**, **Heavy / Rammer**, **Super / Arcade**, and **Stock** presets with automatic per-model stock backup and restore.
  - **Vehicle Armor:** Bulletproof shatter-immune windows, bulletproof tires, reinforced frame/axles/lights, and fireproof engine & fuel tank.
  - **Star Radio (Custom Station):** Drop `.mp3`, `.wav`, `.m4a`, `.wma`, `.aac`, or `.flac` files into `mods\Star\radio\`; supports **In Vehicle** (auto-play on entry, auto-pause on exit, auto-mute in-game car radio) and **Everywhere** modes, volume, shuffle, repeat, and track browsing on a non-blocking audio worker thread.
- **Weapons, Equipment, Saved Weapons Wheel, Silent Aim & Bullet Modifiers:**
  - Categorized Weapons Armory (130 weapons) and Equipment & Gear (60 items).
  - **Saved Weapons Wheel:** 5 persistent custom weapon-wheel loadout slots (`mods\Star\star_loadouts.ini`) — capture your live wheel, toggle individual weapons from the armory, load built-in templates (`Heist Loadout`, `Stealth Ops`, `Heavy Assault`, `Street Crew`), and apply any preset to your character on demand.
  - **Silent Aim:** Bullet / Direct Hit modes, Head / Chest / Arms / Legs hitboxes, adjustable FOV cone, max distance, damage, LOS check, and live FOV/lock HUD reticles.
  - **Expanded Bullet Modifiers (11 modes):** Off, Explosive, Incendiary, Fire Pool, Shock / EMP, Ragdoll Launch, One-Shot Kill, Heal Shot, Teleport Gun, Delete Gun, and Force Gun, plus Refill Ammo and Infinite Clip.
- **Teleport:** Map Waypoint teleport with ground probe, Undo Last Teleport, Saved Spots (up to 24 persistent bookmarks), and 1,414 Leonida landmarks organized by region and district.
- **World, Sandbox Powers, Minimap Blips & Heist Utilities:**
  - **Sandbox Powers:** Tornado Spawner (with adjustable strength), Black Hole (with Shockwave Detonation), Vehicle Gun (9 fun vehicle models in an 8-car ring buffer), Super Punch, Meteor Shower (Light / Heavy / Apocalypse), and Telekinesis (grab, levitate, adjust distance, and throw vehicles or peds).
  - **Minimap Blips:** Toggleable POI blips for Fight Clubs, Banks & Vaults, Airports & Helipads, Gun & Gear Shops, and Beaches & Vice Landmarks (cleanly capped at 64 total handles).
  - **Open Nearest Vault:** Removes lock/key restrictions and opens the closest vault or locked door within 25 m.
  - Clock control & time presets, Pause Clock, 16 GTA VI weather presets, Time Scale (slow motion), and Clear Nearby Area.
- **UI & Themes:** Keyboard (`F4`, Arrow keys, `Enter`, `Backspace`) and Controller (`RB + D-Pad Left`, D-Pad, `A`, `B`) support, **7 live themes** (including the **Kerosene Amber** tribute theme), animated startup intro, compact active-feature status pill, and top-right notifications.

## Installation (Vodka / Larp / ViceHook Launchers)

1. Build `Star.asi` (see below) or copy a prebuilt `Star.asi` into your launcher's `mods\` folder (e.g., `Vodka\mods\Star.asi` or `Larp\mods\Star.asi`).
2. Copy the `data\` folder contents (`equipment.txt`, `locations.txt`, `vehicles.txt`, `weapons.txt`, and `themes\`) into `mods\Star\`.
3. Optional: place `.mp3`, `.wav`, `.m4a`, `.wma`, or `.flac` audio files into `mods\Star\radio\` for **Star Radio**.
4. Ensure `ViceHook.dll` is installed in `mods\`.
5. Launch GTA VI. Once scripts start, press **`F4`** (or **`RB + D-Pad Left`** on controller) to open Star.

## Building from Source

Requires **Windows 11 x64** and **Visual Studio 2022** with the Desktop Development with C++ workload (MSVC x64).

```cmd
:: Build Star.asi (outputs build\Star.asi)
build_asi.cmd

:: Run offline UI, catalog, and pure-math unit tests
tests\run.cmd
```

## The Fight Club MMA extension requires the [Fight Club VI for GTA 6 Mod](https://libertycity.net/files/gta-6/250131-fight-club-vi.html)

## Credits & Third-Party Licences

See [THIRD-PARTY.txt](THIRD-PARTY.txt) for full attributions and licences (ViceHook MIT, Kerosene MIT, ScriptHook VI NativeDB CC BY 4.0, GTA VI Landmarks Data CC BY 4.0, ViceViewerVI / OpenVI-CE MIT).
This project is constantly being updated and maintained with new features and bug fixes so feel free to open an issue with any bugs you encounter, as this project is still heavily in development.
