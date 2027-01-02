# K1 Native for Xbox Developer Mode

This branch adapts subsystems of the PC reconstruction for a native x64 UWP AppContainer. The campaign reads the player's English GOG 1.03 installation. The app does not launch the PC executable, require a Win32 desktop companion or use Boxedwine.

## Series X build 0.6.0.2

The resource reader keeps up to 4 MiB of frequently used global script records per installation. It checks archive size and modification time and gives module and loose overrides priority. Relaunch after changing an installation, especially if the archive timestamps were preserved.

The 60 and 120 FPS targets use a high-resolution waitable timer when available. A standard wait remains available if timer creation or scheduling fails. Windows tests time both wait paths separately from rendering. A paused or disconnected controller can reuse the scene, and drawing the pause menu no longer queries the selected save file on every frame. Loading and overwriting still check the installation directly. The movie clock continues through a silent tail if the audio queue ends before the last frame.

With the frame counter enabled, applying Options arms a single five-second gameplay sample in LocalState/K1Startup.txt. The measurement uses consecutive successful Present calls. Entering a menu, movie, conversation, fade, area change or interruption restarts an incomplete sample. The line contains display settings, the application frame rate, the 95th percentile and longest frame intervals in microseconds, and the measured refresh rate when available. It stays on the device. Hardware measurements are still needed.

A continuous controller regression created a new character and reached the light-side ending and the end of the credits. It never read a save. The test used the native simulation with the tomb and combat fixes, started on Normal, then selected Easy on Taris. It advanced dialogue, logged movie requests and skipped video and audio. Additional changes to pursuit, equipment, response timing and performance have separate regression tests. This is a desktop test of one story route.

During scripted pauses in a conversation, choices now appear when the controls accept a reply. A successful equipment change clears an earlier equip warning. Scripted inventory transfers leave creature hides and natural weapons in their original slots. This preserves Canderous’s built-in regeneration through the Leviathan locker sequence.

The renderer clips the masked columns in Classic mode while retaining the full shadow map. Both aspect ratios reuse the 3D image while a menu is paused. The UI continues to redraw at native resolution, and the room resumes when the menu closes. If there is insufficient memory for the extra texture, the normal render path stays active. Movies upload each new decoded frame once. Repeated NPC scripts can reuse a bounded cache of validated bytecode when the entire program matches.

The stock Korriban tombs reference two rockfall scripts that are absent from the supplied PC installation. For those specific one-shot traps, the engine plays the installed roof-collapse sound and uses the activation clip from the trap model. A custom handler or an installed script still takes precedence. The fallback adds no guessed damage. Other missing trap scripts still produce diagnostics.

Returning to a previously visited area now ends a cached enemy pursuit when the party reappears beyond both sight and hearing. Nearby threats, long-range scouts and fights between NPCs remain active. Combat notices now show how many hit points the target actually lost after hardness, protection and minimum health limits.

Import checks both RIM files for all 117 English PC 1.03 modules. An opening-only folder or a missing later pair no longer hides a usable game archive or a complete recovery installation. Opening dialogue can resolve its shared script even if the next area is stored at the top level. Nonempty files in a manual installation are checked for presence, while the archive importer verifies file checksums during extraction.

The title screen supports X to continue the most recent readable save. Existing saves retain their native format. A damaged primary file no longer makes its older backup outrank a newer manual slot. Occupied slots require a second press of A.

During a controller test with movies and spoken dialogue enabled, the app reached Taris from character creation, finished the apartment raid and reopened the save from the title screen. The test used the PC data and a simulated mixer. Defeated enemies with no items to take can no longer steal focus from the security locker. Device recreation now releases the old swap chain and flushes the context before attaching a replacement.

Press RB in Options at the title screen or while paused. Choose 16:9 Widescreen (default) or 4:3 Classic and adjust the UI safe area to 100%, 95% or 90%. Check the corner marks before pressing B to apply. Render targets include 720p, 1080p, 1440p and 2160p. The frame counter measures app frames and shows refresh timing separately when the swap chain supplies it. The console and display determine the output signal.

Widescreen uses a full-width perspective. Classic masks the sides of the same vertical field of view. A single transform scales the interface uniformly around the center. Movies fit inside the selected aspect and keep their proportions. Camera projection compensates for the UI transform to keep turret markers on target. Earlier profiles retain their resolution, settings and movie unlocks when upgraded. The native campaign save format is unchanged.

The character creation screen keeps the rotation hint above the model and leaves space for boots. Menus now fit long labels within their columns, indicate which part of a long list is visible and separate notifications from selections. The map legend can scroll through every visible note. The galaxy preview follows the highlighted destination even when the list excludes locked planets. The Windows graphics tests draw pause and display screens using DirectWrite and Direct2D on WARP, then check pixel locations for all 24 display combinations.

The Undercity cleanup script now keeps its raw object tags off the HUD. This build also updates campaign truces, NPC door checks, reflected damage, dialogue eye contact, voice selection, camera fallback and audio recovery after suspension. The renderer batches compatible opaque sections, builds missing mip levels, respects cutout shadows and loads the swoop dashboard prompt from the GUI texture pack.

**Development status**  
The current target supports character creation, scripted area changes, containers, party management, turn-based combat, equipment, level advancement, conversations, cinematics, journal, maps, stores, workbenches, Pazaak, swoop racing and turret sequences. These systems are still under test. The long controller regression plays the Endar Spire, crosses the bridge, uses the security terminal, takes the escape pod, enters the apartment complex on Taris and verifies the post-raid save. It skips movie playback and advances voice lines on a timer. Media and renderer tests run separately.

Earlier private controller tests reached both endings using successive saves across development builds. The dark-side route used Easy difficulty from the Leviathan and the light-side route used Normal. Both characters reached level 18. The app logic also replayed the final sequences from campaign saves with voice, video and a simulated output device, then returned to the title screen. Longer controller runs used accelerated dialogue and skipped movie playback. The command center tests cover a droid leading the party into the area, both party branches and the lightning scene.

Compatibility tests loaded 629 development checkpoints across the first three save versions. The five early layouts that shared the version 1 header must match a single complete, validated structure. Saving a recovered slot writes the current format and preserves the previous valid file as a backup.

These results cover the native simulation on a development host. A full console playthrough, script coverage outside the tested paths, battle balance, NPC behavior, cutscene timing, visual fidelity and Xbox performance still need verification. The gamepad interface uses custom layouts and original resource icons. Save compatibility can change during development.

## Install

Follow [XBOX.txt](XBOX.txt), also included in the build artifact. Install the MSIX and its one x64 VCLibs dependency. Supply your own game data to this package's LocalState. The imported files stay local. Keep a copy of your original game and save slots outside the app.

| Source in LocalState | Use |
|---|---|
| KOTOR1-0.2.1.0.7z.001 through .005 | Five original parts with a stored MSIX, uploaded directly from a phone |
| KOTOR1_PC.zip | Standard single ZIP under 4 GiB containing the installation, Store or Deflate |
| KOTOR1*.msix | Earlier data-bearing package with stored K1PACK01 volumes |
| KOTOR1.k1pack or KOTOR1_01.k1pack and remaining parts | Complete data bundle |
| KOTOR1 or KOTOR1_PC directory | Extracted PC game with chitin.key and dialog.tlk at its root |
| K1PC.k1pack | Legacy 51-file room preview only |

The importer checks the catalog, streaming lengths and CRCs, and resumes interrupted imports. It excludes desktop code and private saves. The five-part reader finds the stored MSIX in place and reads across file boundaries. General 7z decompression, RAR, disc images, encrypted ZIPs and ZIP64 are unsupported. Game archives are private inputs. Never commit them or place them in a public build job.

## Engineering references

The source reference is the [modern reconstruction](https://github.com/mattlgroff/swkotor1-reconstruction/tree/ac462c8c2cabd937fe97f918df8a4d317668b6fe) by mattlgroff and contributors. See NOTICE-reconstruction.txt. The port preserves byte-sized values and file offsets while replacing stored pointers and x86 calling conventions with typed C++ data. It does not rebuild or execute the complete 32-bit desktop target.

| Native code | Upstream reference | Scope |
|---|---|---|
| core/catalog.cpp | class-choice, rules-input, 0054F2C0, 00550590 | Read class, skill, feat-slot, attack and saving throw tables |
| core/level.cpp | 0819-m15b-stats, 0820-m15b-rules-leaves | Skill costs, limits, modifiers, saves, attack counts, recommendations and two-class progression |
| core/module.cpp | 0866, 0890, 0891, 0901, 0904, 0939, 0959 | Read-only RIM and GFF interpretation, starting transform and creature template resolution |
| core/resources.cpp | Native PC resource reader | KEY, BIFF, 2DA V2.b, TLK V3.0, loose overrides |
| core/geometry.cpp, core/walk.cpp, core/animation.cpp | Earlier project room and floor code at 85cb0bb, PC model data | MDL/MDX, skinning, room and character motions, LYT and WOK |
| core/ncs.cpp, core/script_host.cpp, core/tasks.cpp | PC script command signatures and module events | Typed NCS interpreter, continuations, effects and story state |
| core/combat.cpp, core/inventory.cpp | Party update 0877, equipment and attack helpers 1021–1024, 1049–1052 | Party recovery, proficiency, attack bonuses and equipment effects |
| core/session.cpp, core/control.cpp | Native simulation and controller integration | Campaign, party, map, inventory, merchants, upgrades and minigames |
| uwp, media | Direct3D 11, Direct2D, XAudio2 and offline FFmpeg | UWP lifecycle, input, lighting, video, voice and sound |

## Build and tests

Use the K1 Native Lab x64 workflow on this branch. It pins zlib and FFmpeg, builds the offline media libraries, runs the CPU and D3D11 WARP checks, compiles with Visual Studio 2022 and SDK 10.0.22621.0, signs an x64 development MSIX, verifies its payload and checks the packaged shaders. The ephemeral private key stays on the runner. The public artifact excludes game files. See [workflow](../.github/workflows/native-k1.yml) for the full dependency setup. Source and license details are in [NOTICE-media.txt](NOTICE-media.txt) and [NOTICE-reconstruction.txt](NOTICE-reconstruction.txt).

On Linux use GCC with C++20, zlib and Python 3. Run `bash native/test.sh` for the synthetic tests, including mixed stored and compressed ZIPs, path validation, interrupted imports and CRC failures. To run the optional private campaign tests and reconstruction comparison, supply the full install, the 51-file preview and the reference checkout. Omit the variable for a run without the differential tests. Set SANITIZE=1 for address and undefined-behavior checks.

```sh
python3 native/tools/pack_pc.py /path/to/game /tmp/K1PC.k1pack
K1_REFERENCE=/path/to/reconstruction bash native/test.sh /path/to/game /tmp/K1PC.k1pack --story
```

Append `--areas` after `--story` to exercise the entry scripts and camera of each installed PC module in a fresh world. Each fixture runs up to ten seconds of simulated controller input. It stops at a movie or area transition and checks save and restore where permitted. The separate inventory tests exercise 16 Korriban rockfall placements across four tomb areas and verify their audio cues, animation timing and cleanup. This sweep does not reproduce a consecutive campaign.

The optional story test uses controller input for the opening ship, a native save round trip and the first apartment raid. Separate level-20 encounter fixtures initialize the final area with gear, supplies and either prior story choice. These replay the fight and require all eight recovery phases, both ending routes, movie dispatch, credits and the return-to-title command. The test consumes movie events without rendering them. It does not test the intervening campaign or real hardware.

The differential harness selects hash-checked function bodies into a temporary file and adapts pointer access for the reference fixture only. It compares the typed port against the reconstruction across 10,000 generated level and skill sequences using the PC tables. This does not establish equivalence to a complete retail playthrough. Xbox deployment, controller behavior and real hardware performance still require console testing.

This repository retains its GPL-3.0 license. Game materials belong to their respective rights holders.
