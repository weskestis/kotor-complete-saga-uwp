# CP1E texture viewer · Xbox Series X Developer Mode

The x64 package is a resource and rendering test. You can check it with the built-in chart before moving any PC files. Campaigns, character models, rooms, audio, saves and the reone engine remain future work.

## From a phone

1. Put the Xbox in Developer Mode. Connect your phone to the same network and open the Device Portal address shown in Dev Home.
2. Install the signed KotorSagaUWP 0.1.4.1 MSIX with its x64 Microsoft.VCLibs APPX dependency. Use the matching public development certificate only if prompted. Each CI build creates its own signer. The package keeps CP1D's identity. Back up LocalState before considering any uninstall.
3. Launch once at 1080p and 60 FPS. You should see a rotating cube with a green alignment chart. Press **X** for a flat view. Check the white arrow points up and the small red, green and blue bars appear in the top left. This is a synthetic texture in an ERF archive generated in memory.
4. In Device Portal's file explorer, open the app's **LocalState** directory. Look for **KOTOR1** and **KOTOR2**. The package identity still includes CP1D. If the folders are missing after launch, check **diagnostics.log**.
5. Upload one loose PC .tpc or .tga file, or one PC texture .erf archive from your own installation, into the matching game folder. You can use an existing Override or TexturePacks subfolder inside it. Keep the file intact and wait for upload completion. No installer, executable, full game directory or ZIP is needed.
6. Select the folder with **LB** or **RB** and press **A** to rescan. Confirm that the screen shows a filename, resource count and dimensions. Check **X** again. The built-in test label should be gone.

| Xbox | Keyboard | Action in viewer |
| --- | --- | --- |
| LB or RB | Tab | Switch between KOTOR1 and KOTOR2, then scan |
| A | Enter | Rescan from the first entry |
| D-pad left or right | Left or right | Previous or next texture |
| D-pad up or down | Up or down | Skip back or forward 25 entries |
| X | X | Toggle flat image and rotating 3D mesh |
| Y | Y | Switch between the viewer and the CP1D graphics test |
| Menu | F1 | Open or close settings |
| B | Esc | Close settings |

The top right shows the actual presentation buffer size. At the default settings it should read **OUTPUT 1920 x 1080**. The test image is 1024 × 1024. Press **Y** to compare the output buffer and the internal scene size. The app requests an explicit Full HD buffer at launch and tries a matching larger buffer for the higher resolution targets. If allocation fails, it retries at 1080p and then 720p. Internal scale changes affect only the scene. Check the header again after suspending and returning to the app.

With settings open, use the D-pad to select and adjust. A increases or toggles the selected setting. The viewer uses the chosen internal size. A 4K target or 120 FPS cap cannot establish Xbox output mode or performance. Adaptive resolution remains a placeholder.

## Optional transfer test without a game installation

Upload **CP1E_Test.erf** into an empty KOTOR1 folder, then press **A**. The D-pad should cycle through three generated textures. Look for cyan horizontal bands, amber vertical bands and a violet checkerboard. The first two have a white diagonal running from upper left to lower right. **LB** or **RB** should show the built-in alignment chart if KOTOR2 is empty. Remove only the test file after the check, then rescan.

## What to report

Check for the chart, a successful upload, game folder separation, graphics settings and suspend/resume. On failure, keep a screenshot and the app's **LocalState/diagnostics.log**. A warning or a chart after upload can mean the file was incomplete, unsupported or in the wrong directory. Rescan after replacing any file. Please keep game data out of the public repository.

## Reader scope

- ERF V1.0 textures are indexed by resource ID. Only the selected payload is read. The library scans loose files first and lists packs separately, without resolving game override priority.
- The preview decodes base-level 2D PC TPC (grayscale, RGB, RGBA, DXT1, DXT5) and TGA (gray, BGR, BGRA, raw or RLE). RGB is displayed opaque because alpha can carry material information. Cube maps, palette TGAs, TXI effects and animation are outside this test.
- Preview limits are 4096 pixels per axis, 96 MiB per encoded entry, 65,536 resources per archive, 8,192 visited filesystem entries and 131,072 indexed textures per game. The loader tries up to eight entries per selection to skip unsupported content. Use the D-pad to continue.
- Portability tests run against synthetic input. Real game files and hardware results require separate validation. Format references include [reone](https://github.com/modawan/reone) and [xoreos](https://github.com/xoreos/xoreos).
