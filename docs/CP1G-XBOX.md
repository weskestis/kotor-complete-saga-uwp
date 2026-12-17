# KOTOR Saga CP1G · 0.1.6.0

## Xbox Developer Mode

Install the x64 MSIX as an update. Keep the existing Microsoft.VCLibs.140.00 x64 framework. The app creates its internal folders on the first launch. The prologue works without USB or a PC once the pack is prepared.

1. Use Device Portal on your phone. Open File Explorer, then LocalAppData, KOTOR Saga and LocalState. The package identity starts with KotorSaga.CP1D.PlatformProbe.
2. Upload the intact KOTOR1_Prologue.zip to the KOTOR1 folder. You can keep the earlier room pack. Both share the same ship files.
3. Press LB on Meridian. If you reopen the app with the standard ZIP name and Internal selected, the game menu loads automatically. If a pack is missing you can still open Meridian and explore loose rooms.
4. Choose New game, then Soldier, Scout or Scoundrel. The Soldier starts with more health and receives a blaster rifle from the footlocker.

For optional removable storage, extract the pack to a drive with KOTOR1 at its root. Choose USB for the first game from the graphics menu and press LB on Meridian. The USB reader expects loose files. Keep the Data, Rooms and TexturePacks subfolders and movie files together. Xbox hardware access to USB needs a physical test.

## Controller

| Button | Action |
| --- | --- |
| A | Interact, choose a response or start repeated attacks |
| B | Cancel attacks or back out of a menu |
| A or B in a movie | Skip the sequence |
| D-pad | Select responses and menu entries |
| Left and right sticks | Walk and look |
| Hold LT | Follow the route to the current objective |
| Hold RT | Sprint |
| Y or View | Pause, inspect equipment, read the journal or reload |
| X | Use a medpac |
| LB during battle | Change target |
| RB during battle | Throw a frag grenade |
| Menu | Video and storage settings |

Take the gear from the footlocker and use the override to leave. A starts combat. Keep moving toward enemies or hold LT if they are around a corner. The pause menu lets you queue a power attack. Level up at the bridge exit. In the transport bay, use the panel to overload the conduit, repair the droid and enable patrol, or open the middle hatch and fight. In the escape bay, talk to Carth and then interact with the pod. A conversation in the Taris apartment ends with a new objective at the exit.

A checkpoint is written between objectives. Choose Save here in the pause menu outside combat for an additional save. Reloading an encounter starts it over. Continue uses K1.checkpoint with K1.previous as a fallback. These saves are private to this app and differ from PC save files. An incomplete save fails validation before replacing the previous one.

## Scope

The first-person prologue uses game data from the English PC release. It includes the Endar Spire and the first Taris apartment. The build ends at the apartment door. The controller, HUD, combat rules, leveling, loot, triggers and saves are adapted. Several cinematic events and tutorials are simplified. Trask follows and assists with attacks. Character creation offers three classes. The PC scripting engine, original party AI, later quests, broader item systems and campaign after the hideout remain incomplete. KOTOR II retains the earlier explorer.

## Optional local preparation

The supplied private pack is already prepared. For developers rebuilding it from their own trusted, installed English GOG PC copy, use Python 3.10 or newer with NumPy and FFmpeg including ffprobe. Start in the repository root. The destination must be a new ZIP outside the repository and game directory.

```sh
python3 -B tools/prologue/prepare.py /path/to/installed/game /path/to/private/KOTOR1_Prologue.zip
```

The exporter reads KEY, BIF, TLK, RIM, GFF, texture, character, sound and movie data. It writes a stored ZIP with a small chapter-specific index. Never commit game files or prepared packs. The Windows workflow uses synthetic resources only.

To replay the opening locally, build the portable tests and pass the private KOTOR1 directory containing the ZIP. This optional test sends controller inputs to the same simulation and walker as the console app. It does not require graphics or the Windows SDK.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/StoryGameTests /path/to/private/KOTOR1
```
