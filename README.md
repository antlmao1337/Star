<img width="1548" height="846" alt="star-intro" src="https://github.com/user-attachments/assets/77c338c4-835b-454d-aecc-e5251da75b48" />

# Star — GTA VI Mod Menu (ViceHook ASI)

**Star** is a native C++20 in-process mod menu (`Star.asi`) built for GTA VI (`1.0.2.1`, build `1794606036`) using [ViceHook](https://github.com/0x000NULL/vicehook) on Vodka / Larp.

## Features

- **Player:** God Mode, NoClip (free-fly on foot or in vehicle with adjustable speed), No Ragdoll, Infinite Stamina, Unlimited Focus, Run Speed multiplier, Never Wanted / Wanted Star selector, Invisibility, Heal & Clean.
- **Fight Club MMA:** Directional grappling, clinches, double-leg/rear takedowns, ground-and-pound, choke submissions with opponent counter-resistance, verified brawling styles (`bs_bjj`, `bs_lucia`, `bs_counter`), difficulty presets, opponent AI grapples, ring anti-stuck recovery, and instant Fight Club venue teleports.
- **Stats & Criminal Profile (Jason & Lucia):** Target Both, Jason, or Lucia to set Criminal Profile (`Professional`, `Hardened`, `Violent`, `Psycho`, `Irredeemable`, or fine-tune score with Auto-Hold) and max or edit Health, Stamina, Endurance, Focus, Strength, Body Muscle, Grit, and Body Weight via verified GTA VI 1.0.2.1 script natives (`0x4FA3A918D3A62600`, `0xB99BA0E3611EFFBB`, `0x7EC277E8679C958F`, `0xC9441974E6FA0BD7`).
- **Camera & View:** Ultra-Wide vertical FOV override (`45°–130°`) with verified `FocalLengthToFov` byte-patch + quick presets and clean restore on unload.
- **Vehicles:** Categorized spawner covering 361 GTA VI vehicles, Spawn Inside, Despawn Previous, Repair & Wash, Indestructible Vehicle, Auto-Repair, Seatbelt, Engine Power Boost, Instant Turbo Push, Flip Upright, and Delete Vehicle.
- **Weapons, Equipment & Silent Aim:** Categorized Weapons Armory (130 weapons), Equipment & Gear (60 items), Silent Aim (Bullet / Direct Hit modes, Head / Chest / Arms / Legs hitboxes, adjustable FOV cone, max distance, damage, LOS check, and live FOV/lock HUD reticles), Refill Ammo, Infinite Clip, and Special Impact Guns (Explosive, Incendiary, Teleport, Delete, Force).
- **Teleport:** Map Waypoint teleport with ground probe, Undo Last Teleport, Saved Spots (up to 24 persistent bookmarks), and 1,414 Leonida landmarks organized by region and district.
- **World:** Clock control & time presets, Pause Clock, 16 GTA VI weather presets, Time Scale (slow motion), and Clear Nearby Area.
- **UI & Themes:** Keyboard (`F4`, Arrow keys, `Enter`, `Backspace`) and Controller (`RB + D-Pad Left`, D-Pad, `A`, `B`) support, 6 live themes, animated startup intro, compact active-feature status pill, and top-right notifications.

## Installation (Vodka / Larp)

1. Build `Star.asi` (see below) or copy a prebuilt `Star.asi` into your launcher's `mods\` folder (e.g., `Vodka\mods\Star.asi`).
2. Copy the `data\` folder contents (`equipment.txt`, `locations.txt`, `vehicles.txt`, `weapons.txt`, and `themes\`) into `mods\Star\`.
3. Ensure `ViceHook.dll` is installed in `mods\`.
4. Launch GTA VI. Once scripts start, press **`F4`** (or **`RB + D-Pad Left`** on controller) to open Star.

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
