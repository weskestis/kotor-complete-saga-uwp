# KOTOR I on Xbox Series X Developer Mode

## 0.2.6.0 • x64 UWP

This update covers turret defeat handling, the menu focus transition, movement and camera pitch on slow frames, controller reconnection and interrupted save recovery. It also corrects certain conversations and rewards on Taris, Dantooine, Tatooine, Kashyyyk and Manaan in a verified English GOG installation. See the player guide for what can be recovered and how to preserve your saves. Physical Xbox installation, audio, performance and suspend behavior still require device testing.

This branch runs the original English GOG 1.03 Windows executable under Boxedwine. The game handles character creation, dialogue, scripts, combat, movies and saves. The earlier first-person demo and its quest code are bypassed.

[Install and play](docs/KOTOR1-PC.md) · [Build and verification](docs/DX11.md) · [Runtime workflow](.github/workflows/pc-wine.yml)

This update fixes a startup race that left the menu drawing into a minimized window. It also restores held movement after controller focus changes. A local 100 ms movement step limit prevents the player from accelerating backwards through walls on long frames. At speeds below 10 FPS the player may move more slowly. The host now checks for interrupted saves and recovers missing parts from a verified matching backup.

The runtime fixes an exit crash and improves save replacement, interrupted installation recovery, audio device changes, controller reconnection and graphics state handling. It keeps a recovery copy of a previous complete quicksave and autosave when space allows. It also adds local validation for campaign data and movie and audio decoding. For an update over a private 0.2.1.0 bundle, let the game finish importing first. Back up saves and install over the existing package.

The turret now accepts either stick for aiming. On slow frames, the original keyboard-style steering could send invalid camera coordinates and leave a black screen. The graphics host also corrects the dark ending’s undersized credits window.

Two guarded local fixes address a possible stall in the Endar Spire boarding scene and a missing cure option on Taris. The launcher verifies the affected game files before creating local script copies. It preserves the original archives and existing custom overrides. A separate local copy restores a skipped galaxy map movie under the name requested by the original script.

The Direct3D 11 pass adds depth-aware contact shading, edge smoothing, local contrast and glow. Hold the left stick button and click the right stick to switch between **Classic** and **Remastered**. Classic skips both the filter and the frame transfers after the mode label fades. The setting persists.

A first-run importer reads private game packs from the app or LocalState, validates the files and expands them into the writable game directory. The public build contains the host alone. Keep game data out of Git, Actions and releases.

The Windows build, a Linux gameplay test and validation on a physical Xbox are separate checks. The hardware test and full campaign playthrough remain open.

## Archived builds

The following instructions apply only to old packages. Version 0.2.0.0 bypasses the room viewer, Meridian and the custom prologue.

### CP1G · KOTOR I prologue · 0.1.6.1

[Install, play and prepare a private pack](docs/CP1G-XBOX.md) · [Development MSIX](https://github.com/weskestis/kotor-complete-saga-uwp/raw/c55dbd0236b1690897084b431aec0ce91e49bea2/downloads/KotorSagaUWP_0.1.6.1_x64.msix) · [x64 VC framework](https://github.com/weskestis/kotor-complete-saga-uwp/raw/c55dbd0236b1690897084b431aec0ce91e49bea2/downloads/Microsoft.VCLibs.x64.14.00.appx)

This first-person adaptation uses a private ZIP prepared from an English PC installation. Choose a class and play through the Endar Spire, take the escape pod, then speak with Carth in the Taris hideout. The playable section ends at the apartment exit. Its own quest logic, combat, progression and checkpoints run locally. Full NWScript support, the rest of the campaign and KOTOR II gameplay are still in development.

With the ZIP under LocalState/KOTOR1, press LB from Meridian. If Device Portal shows a second KOTOR1 folder beside Rooms, keep it in place. LB reads the ZIP or extracted pack there too. The standard ZIP at LocalState/KOTOR1/KOTOR1_Prologue.zip also starts the prologue menu on launch. Hold LT to follow an objective. Use A to interact, Y for the pause menu, X for a medpac, RB for a grenade and LB to change combat targets. The Menu button still opens graphics settings.

The [Windows build](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49970239149) produced a signed x64 package and ran synthetic Direct3D, movie, storage and archive tests. The [portable tests](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49970239112) run without game data. Private controller replays separately reached the apartment exit with all three classes. Physical Xbox performance, sound and USB access remain unverified.

### CP1F · Earlier room explorer · 0.1.5.2

[Install on Xbox, try the controls and import a room](docs/CP1F-XBOX.md)

Without a prologue pack the app opens on Meridian, an original observation deck. Walk around the holographic navigation table, look out the front window, then turn around and approach the sliding hatch to reach the engine gallery. The deck runs without game files.

**Left stick** moves, **right stick** looks, **RT** sprints, **Y** shows help and **X** resets your position. Press **Menu** for graphics and storage settings or **View** for the [CP1E texture viewer](docs/CP1E-XBOX.md). The explicit 1080p startup buffer from 0.1.4.1 is retained.

**Storage** defaults to **Internal** for both games. Device Portal uploads work without connecting or scanning a drive. To read directly from a USB drive, place a **KOTOR1** or **KOTOR2** folder at its root and choose **USB** for that game. The room and texture viewers share these settings. On internal storage, upload a complete uncompressed room ZIP to **LocalState/KOTOR1** or **LocalState/KOTOR2**. The app reads it in place. Use extracted files for USB.

For a room from your PC copy on internal storage, put matching binary MDL, MDX and WOK files into **LocalState/KOTOR1/Rooms** or **LocalState/KOTOR2/Rooms**. Press **LB** for the first game or **RB** for the second. The importer also reads KEY/BIF archives. Rooms supplied as loose files or in a stored ZIP can share a layout. Walk through open doorways or use the D-pad to change starting rooms. Campaigns and game data are outside the package.

The [Windows x64 build](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49963338151) compiled and signed the MSIX and rendered the deck with Direct3D 11 WARP. A Windows storage test exercised the WinRT reader against simulated drives, including disconnects and rescans. The [portable tests](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49963338110) exercise movement, collision and synthetic resource files for both games. A separate local run verified a KOTOR I room pack with 17 reachable starting rooms. Physical USB access, the Xbox runtime and retail KOTOR II rooms still need testing.

## Copyright and licensing

KOTOR 1 and 2 game assets are proprietary and must be supplied separately by players who own the games. Engine code derived from reone must retain its GPL-3.0-compatible terms and required attributions. No redistributable game assets, installers, credentials, or private signing keys belong in this repository.
