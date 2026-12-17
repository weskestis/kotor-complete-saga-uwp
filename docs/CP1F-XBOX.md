# CP1F · Xbox room explorer · 0.1.5.2

## Install from a phone

1. Connect the phone to the same network as the Xbox. In Developer Mode, open the Device Portal address shown by Dev Home.
2. Install **KotorSagaUWP_0.1.5.2_x64.msix** over the previous version. CP1E uses the same x64 Microsoft.VCLibs dependency. Add **Microsoft.VCLibs.x64.14.00.appx** if it is missing. Use this build’s public certificate only if prompted. Each build uses a new development signer. Keep the installed app and its LocalState data if the update fails, and record the deployment error.
3. Launch once. You should be facing a blue hologram and the window beyond it. The original Meridian deck is built into the app. No uploads are needed to walk around.

## Load a stored room pack from a phone

1. Install the update, launch the app once and leave storage on **Internal**.
2. In Xbox Device Portal open **File explorer → LocalAppData → KOTOR Saga → LocalState**. The older package identity may include **CP1D**. Upload the complete room ZIP into **KOTOR1** or **KOTOR2**. Keep the ZIP intact.
3. Return to the observation deck. Press **LB** for the first game or **RB** for the second. Press **A** to rescan after replacing a file. If the viewer is showing a texture, press **View** first.
4. In a connected layout, move through open doorways with the left stick. The camera starts facing a nearby exit when one is available. The D-pad changes starting rooms. Press **X** to reset your position or **B** to return to the deck.

Room packs use classic unencrypted ZIP with the Store method. The reader accepts game files at the archive root or under the matching game folder, with optional **Rooms**, **TexturePacks**, **Override** or **data** subfolders. It reads entries in place and does not duplicate an archive on disk. Deflate, ZIP64, RAR volumes, Windows installers and disc images are unsupported. Use extracted game data on USB.

## First walk

Move forward until the table stops you. Step sideways, pass between the table and a console and walk up to the window. Turn around, go back past the table and approach the central hatch. It slides open into a gallery with five illuminated columns. Press **X** to return to your starting position.

| Xbox controller | In the room |
| --- | --- |
| Left stick | Walk and strafe |
| Right stick | Turn and look up or down |
| Hold RT | Sprint |
| X | Reset position and camera |
| Y | Toggle controls |
| Menu | Open or close graphics and storage settings |
| View | Switch between room and texture viewer |
| LB / RB | Scan KOTOR I / KOTOR II and open the first loadable room |
| A | Rescan the selected game from the beginning |
| D-pad left / right | Previous / next room |
| D-pad up / down | Back / forward 25 entries |
| B | Return to Meridian, or close settings |

## Choose storage for each game

**Internal** is the default for both games. Leave it selected for Device Portal uploads. You can launch the app and use all internal features without a USB drive. Startup opens Meridian and does not scan external devices.

For a USB drive, place **KOTOR1** or **KOTOR2** at the drive root. Use the same game folder layout as internal storage. Press **Menu**, then move up or down to the game's row in **Storage**. From the top of settings, **Up** once selects KOTOR II and **Up** twice selects KOTOR I. Change the source with **A** or left or right on the D-pad. The app saves each choice independently in LocalState. Close settings with **B**. In room mode, press **LB** for KOTOR I or **RB** for KOTOR II.

The USB reader uses the first connected drive with recognized files in the requested game directory. Keep all the resources for that game together. Both the room loader and the texture viewer use the selected source. The app reads the files directly and keeps settings and logs on the console. It never copies a game to internal storage or writes to the drive.

If a drive is missing, the current room stays on screen. Reconnect the drive and press **A** to scan again. To return to Device Portal files, choose **Internal**, close settings and press **LB** or **RB**. A source change does not replace the room until you load another one.

## Optional PC room import

For internal storage, launch once before uploading. In the Device Portal file explorer, find the app under **LocalAppData**. Its package identity still includes **CP1D**. Open **LocalState** and select **KOTOR1** or **KOTOR2**. Keep each game's files separate. For either storage source, choose one of these ways to supply your own data.

- **One room.** In **Rooms**, upload the matching binary `.mdl`, `.mdx` and `.wok` files with the same base name. Add the area’s `.lyt` file if available to align the model and walkmesh. Without it the loader tries to infer the translation.
- **PC archives.** Put `chitin.key` in the selected game folder, one level above **Rooms**. Include the matching BIF archives containing the models, walkmeshes and layouts, typically `models.bif` and `layouts.bif`. BIF files can be in the game folder or its **data** subfolder. Keep the original filenames.

For textures, add the matching texture pack `.erf` files to the game folder or its **TexturePacks** subfolder. Loose `.tpc` and `.tga` textures also work. Missing textures leave plain shaded surfaces. Use loose files for compressed archives. Keep private game data off GitHub.

After all transfers finish, press **LB** or **RB** in room mode. Use the D-pad to browse. The importer tries up to eight candidates per request to skip incomplete or unsupported rooms. Press **A** after replacing files. Press **B** to return to the deck.

## Test scope and troubleshooting

The importer joins loose rooms listed in the same layout and shares their floor geometry for walking. It can also place scenery without a walkmesh. The number of linked rooms depends on the geometry and memory limits. KEY/BIF imports still load one room at a time. It does not run campaign scripts, spawn characters, play dialogue or trigger transitions into other layouts. The automatic hatch belongs to Meridian. Check alignment against the visible floor, especially if the layout file is missing.

Start at 1080p and 60 FPS. The graphics menu offers higher targets. Actual performance depends on the device. **LocalState/diagnostics.log** records the requested resolution, actual buffers, loop rate approximately every ten seconds, imported room counts and load failures. If a room looks wrong, keep the room name, screenshot and log. Use **View** to check the [texture viewer](CP1E-XBOX.md) independently.

Windows software rendering and synthetic KOTOR I and II file tests passed. The Windows storage tests use temporary directories as simulated drives. A separate local run used privately supplied KOTOR I data. It verified all 17 starting positions and 16 traversable connections in a combined layout. Physical USB access and Xbox performance remain unverified.
