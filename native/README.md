# K1 Native Lab 0.3.0.0

The native target starts porting the English GOG 1.03 PC game to a separate x64 Xbox UWP AppContainer. All code in the executable is compiled for x64. The MSIX contains the test application, four compiled shaders, app resources and notices. It has no full-trust helper, Boxedwine, embedded PC executable or game data. Install it alongside the older app.

## What you can test

- Cycle through the six starting class and gender choices. Allocate, refund and recommend skill ranks using the PC rules. Ability scores currently come from each class's recommended package.
- Inspect the first Endar Spire area. The 15 room models use their original vertex positions and an untextured inspection shader. The walking camera follows the WOK floor and slides along static walls. A free camera can pass through geometry.
- The importer reads the original module, including creature placement records. There are no active NPCs, animated doors or props in this build. The campaign, scripts, conversations, combat simulation, materials, audio, movies and saves are pending.

## Setup

1. Install the x64 MSIX in Xbox Developer Mode. Include the matching Microsoft.VCLibs.x64.14.00.appx dependency where required. The CER is the public development certificate. Every CI build creates a new signing key and removes it after use.
2. Launch K1 Native Lab once. In Xbox Device Portal, open the new app's LocalState folder in File explorer. Upload your private K1PC.k1pack. The app checks for this exact filename. It does not read another app's private storage.
3. Press A to retry or restart the application. A valid import opens the character rules test. The app verifies the length and CRC of each entry and unpacks only the fixed filenames into a fresh temporary directory. It never launches the original game executable. Keep the pack in LocalState for subsequent launches.

| Control | Character rules | Area inspection |
|---|---|---|
| Menu | Open Endar Spire | Return to character |
| LB / RB | Cycle starting choices and reset ranks | |
| D-pad | Up/down select. Left/right refund or buy | |
| A / B | Buy or refund one rank | A toggles walk/free. B goes back |
| X / Y | Reset ranks or apply recommended skills | X hides overlay. Y resets view |
| Sticks | | Move and look |
| Triggers | | Lower or raise free camera |

For a fresh private pack, run `python native/tools/pack_pc.py GAME_DIR K1PC.k1pack` using an installed PC copy. The pack contains only the 51 original resources needed for this test including room and walk geometry. Do not publish it. Alternatively, put the installed game under LocalState/KOTOR1. A pack takes precedence. Configuration, saves, launcher executables and signing keys are excluded from the pack.

## Port and evidence

The source reference is the [modern reconstruction](https://github.com/mattlgroff/swkotor1-reconstruction/tree/ac462c8c2cabd937fe97f918df8a4d317668b6fe) by mattlgroff and contributors. See NOTICE-reconstruction.txt. The port preserves byte-sized values and file offsets while replacing stored pointers and x86 calling conventions with typed C++ data. It does not rebuild or execute the complete 32-bit desktop target.

| Native code | Upstream reference | Scope |
|---|---|---|
| core/catalog.cpp | class-choice, rules-input, 0054F2C0, 00550590 | Read class, skill, feat-slot, attack and saving throw tables |
| core/level.cpp | 0819-m15b-stats, 0820-m15b-rules-leaves | Skill costs, limits, modifiers, saves, attack counts, recommendations and two-class progression |
| core/module.cpp | 0866, 0890, 0891, 0901, 0904, 0939, 0959 | Read-only RIM and GFF interpretation, starting transform and creature template resolution |
| core/resources.cpp | Native PC resource reader | KEY, BIFF, 2DA V2.b, TLK V3.0, loose overrides |
| core/geometry.cpp, core/walk.cpp | Earlier project room and floor code at 85cb0bb | MDL and MDX static transforms, LYT placement, WOK walking |
| uwp | New Direct3D 11 host | CoreWindow, gamepad input, DirectWrite, normal/depth lighting and inspection camera |

## Build and tests

Use the K1 Native Lab x64 workflow or Visual Studio 2022 with UWP C++ tools, SDK 10.0.22621.0 and an x64 developer shell. Run `./native/test_windows.ps1` followed by `./native/uwp/build.ps1`. Build output is in native/uwp/dist. CI uses synthetic inputs. The renderer check runs the packaged shaders against a synthetic mesh with D3D11 WARP.

On Linux with GCC and Python 3, run `bash native/test.sh` for synthetic and corruption tests. For private verification use the command below. Set K1_REFERENCE to an unmodified checkout at the linked commit. Omit the variable to skip comparisons. Set SANITIZE=1 to enable address and undefined-behavior checks.

```sh
K1_REFERENCE=/path/to/reconstruction bash native/test.sh /path/to/game /path/to/K1PC.k1pack
```

The differential harness selects hash-checked function bodies into a temporary file and adapts pointer access for the reference fixture only. It compares the typed port against the reconstruction across 10,000 generated level and skill sequences using the PC tables. This does not establish equivalence to a complete retail playthrough. Xbox deployment, controller behavior and real hardware performance still require console testing.

This repository retains its GPL-3.0 license. Game materials belong to their respective rights holders.
