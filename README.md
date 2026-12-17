# KOTOR: The Complete Saga — Xbox UWP

A non-commercial experimental native Xbox Series X Developer Mode host for *Star Wars: Knights of the Old Republic* and *Knights of the Old Republic II*.

## CP1E · Texture viewer · 0.1.4.1

[Install on Xbox and try the controls](docs/CP1E-XBOX.md)

This native x64 UWP build reads 2D textures from user-supplied PC ERF packs and loose TPC or TGA files. View a texture flat or mapped to a rotating Direct3D 11 mesh. Launch once to create **LocalState/KOTOR1** and **LocalState/KOTOR2**. The built-in chart exercises the parser without game data. The optional CP1E_Test.erf in the build artifact lets you test the Device Portal transfer and browsing controls.

Press **LB/RB** to change folders, **A** to rescan, **D-pad** to browse, **X** to change the view and **Y** for the original CP1D graphics test. **Menu** opens graphics settings. Start at 1080p and 60 FPS.

The [first CP1E package](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49859355990) passed Windows compilation, development signing and packaging. The 0.1.4.0 Xbox test reached the moving preview but the entire screen was unreadable. Version 0.1.4.1 requests an explicit 1920×1080 output buffer on startup and validates the actual texture dimensions. The revised output, performance and original game files still need hardware testing. The viewer has no game engine or playable campaigns.

## Goals

1. Verify native UWP x64 host compilation in GitHub Actions and install the development-signed package on an Xbox Series X in Developer Mode.
2. Integrate a legitimate resource loader and executable KOTOR scene via the open-source [reone](https://github.com/modawan/reone) engine.
3. Build two separated campaign modes: Complete Saga and Expanded Galaxy, sharing a common engine and resources.
4. Add graphics presets and selectable resolution / frame caps up to 4K / 120 FPS **when supported**.

## CI

The [UWP x64 build workflow](.github/workflows/uwp-x64.yml) compiles, development-signs and verifies an Xbox UWP x64 package, then uploads build artifacts. Follow [GitHub Actions runs](https://github.com/weskestis/kotor-complete-saga-uwp/actions) for the current status. The Linux workflow independently validates the portable code. A successful build is not proof the package boots on an Xbox.

## Copyright and licensing

KOTOR 1 and 2 game assets are proprietary and must be supplied separately by players who own the games. Engine code derived from reone must retain its GPL-3.0-compatible terms and required attributions. No redistributable game assets, installers, credentials, or private signing keys belong in this repository.
