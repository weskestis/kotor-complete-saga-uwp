# KOTOR I PC · 0.2.0.0

This Xbox Developer Mode package uses Boxedwine and Wine to run the original 32-bit PC game inside an x64 UWP app. It starts `swkotor.exe` and uses the game's own menus, party, combat, scripts, movies and saves. There is no custom end point. The launcher checks the executable and audio and video DLLs against the English GOG 1.03 release.

## Install from a phone

1. Close the old app. In Xbox Device Portal, install `KotorSagaUWP_0.2.0.0_x64.msix` as an update. It uses the existing `KotorSaga.CP1D.PlatformProbe` identity. The one dependency is `Microsoft.VCLibs.x64.14.00.appx`. The package is development signed.
2. In File explorer, open that app's **LocalState** folder. Upload `KOTOR1_PC_01.zip` through `KOTOR1_PC_08.zip` there, one at a time. Stay in **LocalState** for all eight. The archives are independent and contain different files under one shared folder. Allow about 3.7 GB for the extracted game, plus space for the runtime, saves and temporary files.
3. Check for `LocalState/KOTOR1_PC/swkotor.exe`, `chitin.key`, `data`, `modules`, `movies` and `TexturePacks`. If only ZIP files appear, extraction has not occurred. All eight archives must be expanded into the same directory. The game reads extracted files. The old room pack and prologue can stay where they are.
4. Open **KOTOR I PC**. Startup goes directly to the PC game. Select **New Game** with the right stick and A. **Random Name** works without a keyboard. The old LB launch shortcut and prologue checkpoints do not apply.

## Controller

| Input | Game action |
| --- | --- |
| Left stick | Move forward, back and turn |
| Right stick | Point at menus, doors, characters or actions |
| A or RT | Left click |
| Hold LT and move right stick | Right mouse drag |
| X | Default action on the selected target |
| Y | Switch party leader |
| LB or RB | Cycle targets |
| D-pad left, up, right | Action or conversation choice 1, 2, 3 |
| D-pad down | PC shortcut 5 |
| Menu | Pause or resume |
| B or View | Escape or back |
| Hold left stick button and press View | Quicksave |
| Hold left stick button and press Menu | Quickload during gameplay |
| Hold left stick button and move right stick | Fine pointer movement |
| Hold left stick button and press LB or RB | Scroll up or down |
| Hold left stick button and press A or B | Enter or Backspace |
| Hold left stick button and press up, down, left or right | PC shortcuts I, U, L or M |

Use the pointer for additional dialogue choices and other PC interface controls. The default guest resolution is 1024 × 768. The renderer preserves its 4:3 proportions on a larger display.

## Storage and diagnostics

The game uses internal storage. Preserve `LocalState/KOTOR1_PC/saves` and `swkotor.ini` when moving or backing up the installation. The guest profile is in `LocalState/K1Runtime`. The launcher writes startup and missing-file details to `LocalState/K1-boot.log`. The compatibility runtime writes `LocalState/K1-session.log`.

To prepare new private archives from a matching installed game on a computer, run the following command with a new output directory. The script excludes saves and settings. Keep archives, saves and binaries private.

```sh
python3 pc/portal.py /path/to/installed/game /path/to/private/output
```

## Build and verification

The [build workflow](../.github/workflows/pc-wine.yml) pins [Boxedwine UWP](https://github.com/worleydl/Boxedwine-uwp/tree/5514667573e8a9f370fbe9c542ab5c682c5f5200). It builds the guest OpenGL library, assembles the Wine filesystem, applies the code under [pc](../pc), and builds the signed x64 app on Windows. The host uses the SDL CoreWindow for both 3D rendering and movie playback. No retail game files go to the build server. The GitHub Actions artifact is called `KOTOR1-PC-internal`.

Synthetic tests cover controller events, storage detection, incomplete uploads and preservation of settings. A private Linux harness exercised the real PC executable through character creation, conversations, equipment, the first Endar Spire fight, saving and loading. It also captured stereo PCM and exercised the controller mapping with simulated SDL events. These tests used a Linux host with software rendering. They leave physical Xbox execution, controller behavior, sustained performance and the rest of the campaign unverified.
