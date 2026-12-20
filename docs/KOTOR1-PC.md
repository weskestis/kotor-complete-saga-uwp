# KOTOR I • 0.2.7.0

## Updating from the private 0.2.1.0 package

Back up `LocalState/KOTOR1_PC/saves`. If you are installing the smaller runtime update, finish the original package’s first import and reach the main menu **before** updating. Install over the existing app using Device Portal. Keep LocalState. Uninstalling can delete the imported game and saves. A clean install of the smaller runtime alone requires your game files.

## Install in Dev Mode

1. Allow about 10 GB of free space for installation, temporary storage and saves. Back up any existing saves before updating.
2. On your phone open the Xbox Device Portal and add the x64 MSIX under My games & apps. Select Microsoft.VCLibs.x64.14.00.appx as the dependency if necessary. The public certificate is separate from that dependency.
3. **Private bundle with game data** — Launch KOTOR I and leave it open during the first import. A progress screen shows the current file. You can resume after an interruption. Existing complete installations are reused.
4. **Runtime-only build** — Put a prepared KOTOR1.k1pack or all numbered KOTOR1_01.k1pack, KOTOR1_02.k1pack and subsequent files together in LocalState, then launch. An existing extracted English GOG 1.03 installation in LocalState/KOTOR1_PC also works. To prepare private game packs, see the [build notes](DX11.md).
5. Select New Game with the right stick and A. Random Name lets you proceed without a keyboard. This build uses the original PC interface.

## Controller

| Input | Game action |
| --- | --- |
| Left stick | Move forward, back and turn. Aim in the Ebon Hawk turret |
| Right stick | Point at menus, doors, characters or actions |
| A or RT | Left click |
| Hold LT and move right stick | Right mouse drag |
| X | Default action on the selected target |
| Y | Switch party leader |
| LB or RB | Cycle targets or menu tabs |
| D-pad left, up, right | Action or conversation choice 1, 2, 3 |
| D-pad down | Medical item or fifth choice |
| Click right stick | Toggle stealth if available |
| Menu | Pause or resume, fire the turret or shift gears in a swoop race |
| B or View | Escape, back or pause a minigame |
| Hold left stick button and press right stick | Toggle Classic and Remastered graphics |
| Hold left stick button and press View | Quicksave |
| Hold left stick button and press Menu | Quickload during gameplay |
| Hold left stick button and move right stick | Fine pointer movement. Use RT for a precise click |
| Hold left stick button and press LB or RB | Scroll up or down |
| Hold left stick button and press A or B | Enter or Backspace |
| Hold left stick button and press X or Y | Cancel combat or toggle solo mode |
| Hold left stick button and press up, down, left or right | Inventory, equipment, journal or map |

In the Ebon Hawk turret, aim with either stick and tap Menu or RT to fire. Both sticks and physical WASD use pointer movement there. Click the left stick and hold to slow the pointer. The game switches back to walking controls when another area loads.

Release the left stick button before pressing Menu to pause. Holding it while pressing Menu loads your quicksave. For Pazaak, use the right stick to point, then double-click or hold RT while moving a card. Use the pointer for additional dialogue choices and other PC interface controls. The default guest resolution is 1024 × 768. The renderer preserves its 4:3 proportions on a larger display.

## Naming a manual save with the controller

Open Options → Save Game → New Slot → Save. In the empty name field, the D-pad types **1** with left, **2** with up, **3** with right and **5** with down. Hold the left stick button and press B to erase a character. Point to OK and press RT. Use a keyboard for unrestricted text.

## Storage and diagnostics

In Device Portal go to File Explorer → LocalAppData → KOTOR I → LocalState. The package identity starts with KotorSaga.CP1D.PlatformProbe. Keep the saves directory when updating.

| Path | Contents |
| --- | --- |
| KOTOR1_PC/saves | Original PC saved games |
| K1-SaveBackups | Previous complete quicksave and autosave when available |
| KOTOR1_PC/swkotor.ini | Original PC game settings |
| KOTOR1_PC/Override/hasserum.ncs | Local copy of the original serum check for the infected outcasts |
| KOTOR1_PC/Override/k_pend_cut2_1.ncs and k_pend_cut2_2.ncs | Two local copies for the Endar Spire boarding scene |
| KOTOR1_PC/movies/5_9.bik | Local copy of the original 05_9.bik for a travel sequence |
| K1-graphics.txt | Remastered or Classic. Put Classic on the first line to disable the graphics pass before launch. |
| K1-boot.log | Game import and initial checks |
| K1-session.log | Runtime and graphics diagnostics |

The first-person prologue checkpoints are separate from the original game's saves. If an installation stops, check K1-boot.log and retain the files already written. If the graphics pass cannot initialize, it falls back to Classic. If performance is low, switch back to Classic manually.

## Startup and movement

The movie player keeps focus during the opening logos even when a delayed request arrives for the covered game window. Controller movement resumes after a focus change if the same connected controller still reports a held stick. Action buttons are never replayed. The game sees 60 Hz and the host limits gameplay presentation to 60 FPS, including on 120 Hz output.

The host checks the original executable and uses a smaller maximum time step for the local movement calculation in translated code. It leaves the executable on disk and the game clocks unchanged. Below 10 FPS movement slows. If you already saved outside a room, load the preceding save.

## Restoring a save after an interruption

Before replacing an existing quicksave or autosave, the host tries to copy the previous complete slot into `K1-SaveBackups/QUICKSAVE.zip` or `K1-SaveBackups/AUTOSAVE.zip`. It keeps one previous version of each. A first save, low storage, an incomplete slot or a save above 256 MiB can leave you without a fresh backup. Keep separate manual saves.

If an overwrite was interrupted, start the app normally first. The launcher can fill in missing quicksave and autosave files when every surviving file matches a validated backup and enough data remains to identify the slot. It preserves the originals and keeps a copy under `K1-SaveBackups` with `-interrupted-` in the folder name. Check `K1-boot.log` for a recovery entry. It skips deleted slots, mixed generations, modified files and thumbnail-only loss. It cannot reconstruct progress from a save that has already been overwritten with reset values.

To restore a slot manually, close the game and copy your current saves somewhere safe. Download the corresponding ZIP from LocalState, extract it on your phone and replace only the matching numbered folder in `KOTOR1_PC/saves`. Check that the five files are directly in that numbered folder. Launch the game and choose Load Game.

## Endar Spire boarding scene

Two shots after the second fight could wait indefinitely for scripted actors to fall. The update queues the removal of one actor’s protection before the scheduled attack. In each shot the script checks the intended actor after three seconds of game time and finishes the scripted hit only if the actor is still present and alive. The original death event advances the dialogue. The launcher verifies the GOG 1.03 archives and both resulting scripts. It preserves existing custom overrides. If an earlier version stalled here, load a save from before the door.

## Taris infected outcasts

After initially refusing to help, the original game can omit the cure reply even when you have the serum. At launch the host checks the English GOG 1.03 file hashes and creates a local alias for the original inventory check. It skips existing Override folders and custom MOD files. The game still controls the inventory, journal and dialogue. The original archives and existing saves stay untouched. Check K1-boot.log for the result.

## Travel movie

A galaxy map sequence requests the second movie as `5_9`, but the installed name is `05_9.bik`. When the original scripts and movie match the verified English game, the launcher adds a local 5.8 MB copy with the requested name. It preserves both the original movie and any pre-existing file under the short name. A failed copy does not prevent startup.

## Quest corrections in 0.2.7.0

The launcher's quest check recognizes the three existing runtime scripts and exact English GOG 1.03 assets. It prepares small local replacements under the installed game's Override folder. It checks the source archives and each generated file by SHA-256. A custom folder, extra module or conflicting file prevents installation. The original archives and existing saves are left alone. An interrupted install can resume. Start a save from before a broken conversation. This update cannot reconstruct choices already lost in an earlier save.

* Bolook now reads his numeric mistake counter. After two warnings, the player gets the existing last chance. After a successful appeal, another mistake reaches the existing terminal response. Four failed exits now close the investigation in the journal at stage 99.
* Janice reads the same flag that her shop conversation sets.
* Two absent global variables made the game forget Deesra's Great Hunt discussion and the Vulkar mechanic's request. Each character now remembers their own conversation in local plot flag 9. Affirmative checks handle the game's bit mask.
* Dayso's conversation in Anchorhead retains the fade, the timed continuation and the original dialogue outcome. It skips the hidden walk that could leave the screen black while the character tried to reach a waypoint.

For private regression testing, compile tests/k1_quest_test.cpp with K1_QUEST_OPENSSL and link libcrypto. With no arguments it runs synthetic tests. Pass an English 1.03 game directory to check a scratch copy against the actual archives. The test does not launch the game or use the saves.


## Specific recovery and camera checks in 0.2.7.0

An autosave uses pifo.ifo to hold the player list. When this file alone is missing, the host now checks the other four files against the verified backup before restoring it. A quicksave uses Screen.tga in the fifth slot instead. Missing quicksave thumbnails are left alone.

At very low frame rates the camera can overshoot the character after a conversation. The guarded camera correction limits the pitch update interval to 100 milliseconds. It applies only at the matching English GOG gameplay camera call site. It leaves shorter intervals, character movement and the main game clock alone. It does not raise the frame rate.

## Quest rewards

In an unmodified installation, the launcher corrects the hilt that Chuundar offers and the hilt consumed when assembling the ceremonial sword. It adds local item aliases for Jon's gauntlets and the Republic diplomat's rifle. These map to the original templates and retain their normal tags. This leaves the other Manaan scripts with the same name alone. There is no template for g_i_upgrade010 in the supplied game. This release does not substitute an unrelated upgrade.

Load a save made before collecting the reward. These changes do not add items to earlier saves retroactively.

## Ebon Hawk turret

Repeated turret visits can give the ship a local ID that does not identify a world object. The game then discards the scheduled explosions and defeat screen after fading out. The local hit script now asks the existing scene object named Invisible to run the sequence. This preserves the original effects, fade and four-second delay. The training simulation keeps its separate return to the Ebon Hawk. The script checks for surviving fighters before declaring a loss and applies the existing protection to every surviving fighter, including the first one. It leaves normal damage, weapon behavior and enemy health unchanged until defeat.
