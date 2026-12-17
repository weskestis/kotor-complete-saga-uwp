# CP1F · Xbox room explorer · 0.1.5.0

## Install from a phone

1. Connect the phone to the same network as the Xbox. In Developer Mode, open the Device Portal address shown by Dev Home.
2. Install **KotorSagaUWP_0.1.5.0_x64.msix** over the previous version. CP1E uses the same x64 Microsoft.VCLibs dependency. Add **Microsoft.VCLibs.x64.14.00.appx** if it is missing. Use this build’s public certificate only if prompted. Each build uses a new development signer. Keep the installed app and its LocalState data if the update fails, and record the deployment error.
3. Launch once. You should be facing a blue hologram and the window beyond it. The original Meridian deck is built into the app. No uploads are needed to walk around.

## First walk

Move forward until the table stops you. Step sideways, pass between the table and a console and walk up to the window. Turn around, go back past the table and approach the central hatch. It slides open into a gallery with five illuminated columns. Press **X** to return to your starting position.

| Xbox controller | In the room |
| --- | --- |
| Left stick | Walk and strafe |
| Right stick | Turn and look up or down |
| Hold RT | Sprint |
| X | Reset position and camera |
| Y | Toggle controls |
| Menu | Open or close graphics settings |
| View | Switch between room and texture viewer |
| LB / RB | Scan KOTOR I / KOTOR II and open the first loadable room |
| A | Rescan the selected game from the beginning |
| D-pad left / right | Previous / next room |
| D-pad up / down | Back / forward 25 entries |
| B | Return to Meridian, or close graphics settings |

## Optional PC room import

Launch once before uploading. In the Device Portal file explorer, find the app under **LocalAppData**. Its package identity still includes **CP1D**. Open **LocalState** and select **KOTOR1** or **KOTOR2**. Keep each game's files separate. Choose either of these ways to supply your own data.

- **One room.** In **Rooms**, upload the matching binary `.mdl`, `.mdx` and `.wok` files with the same base name. Add the area’s `.lyt` file if available to align the model and walkmesh. Without it the loader tries to infer the translation.
- **PC archives.** Put `chitin.key` in the selected game folder, one level above **Rooms**. Include the matching BIF archives containing the models, walkmeshes and layouts, typically `models.bif` and `layouts.bif`. BIF files can be in the game folder or its **data** subfolder. Keep the original filenames.

For textures, add the matching texture pack `.erf` files to the game folder or its **TexturePacks** subfolder. Loose `.tpc` and `.tga` textures also work. Missing textures leave plain shaded surfaces. Extract ZIP files before uploading. Keep private game data off GitHub.

After all transfers finish, press **LB** or **RB** in room mode. Use the D-pad to browse. The importer tries up to eight candidates per request to skip incomplete or unsupported rooms. Press **A** after replacing files. Press **B** to return to the deck.

## Test scope and troubleshooting

The importer loads one static room at a time. It does not run campaign scripts, spawn characters, play dialogue or load adjacent rooms through exits. The automatic hatch belongs to Meridian. Check alignment against the visible floor, especially if the layout file is missing.

Start at 1080p and 60 FPS. The graphics menu offers higher targets. Actual performance depends on the device. **LocalState/diagnostics.log** records the requested resolution, actual buffers, loop rate approximately every ten seconds, imported room counts and load failures. If a room looks wrong, keep the room name, screenshot and log. Use **View** to check the [texture viewer](CP1E-XBOX.md) independently.

Windows software rendering and synthetic KOTOR I and II file tests passed. This build still needs Xbox hardware and retail data checks.
