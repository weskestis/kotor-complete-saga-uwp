# KOTOR: The Complete Saga — Xbox UWP

A non-commercial experimental native Xbox Series X Developer Mode host for *Star Wars: Knights of the Old Republic* and *Knights of the Old Republic II*.

## CP1F · First-person room explorer · 0.1.5.0

[Install on Xbox, try the controls and import a room](docs/CP1F-XBOX.md)

The app opens on Meridian, an original observation deck. Walk around the holographic navigation table, look out the front window, then turn around and approach the sliding hatch to reach the engine gallery. The deck runs without game files.

**Left stick** moves, **right stick** looks, **RT** sprints, **Y** shows help and **X** resets your position. Press **Menu** for graphics settings or **View** for the [CP1E texture viewer](docs/CP1E-XBOX.md). The explicit 1080p startup buffer from 0.1.4.1 is retained.

For a room from your PC copy, put matching binary MDL, MDX and WOK files into **LocalState/KOTOR1/Rooms** or **LocalState/KOTOR2/Rooms**. Press **LB** for the first game or **RB** for the second. The importer also reads KEY/BIF archives. This checkpoint handles static geometry and walkable surfaces. Campaigns and game data are outside the package.

The [Windows x64 build](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49955361998) compiled and signed the MSIX and rendered the deck with Direct3D 11 WARP. The [portable tests](https://github.com/weskestis/kotor-complete-saga-uwp/actions/runs/49955361952) exercise movement, collision and synthetic resource files for both games. Xbox hardware and retail room imports still need testing.

## Goals

1. Verify native UWP x64 host compilation in GitHub Actions and install the development-signed package on an Xbox Series X in Developer Mode.
2. Integrate a legitimate resource loader and executable KOTOR scene via the open-source [reone](https://github.com/modawan/reone) engine.
3. Build two separated campaign modes: Complete Saga and Expanded Galaxy, sharing a common engine and resources.
4. Add graphics presets and selectable resolution / frame caps up to 4K / 120 FPS **when supported**.

## CI

The [UWP x64 build workflow](.github/workflows/uwp-x64.yml) compiles, development-signs and verifies an Xbox UWP x64 package, then uploads build artifacts. Follow [GitHub Actions runs](https://github.com/weskestis/kotor-complete-saga-uwp/actions) for the current status. The Linux workflow independently validates the portable code. A successful build is not proof the package boots on an Xbox.

## Copyright and licensing

KOTOR 1 and 2 game assets are proprietary and must be supplied separately by players who own the games. Engine code derived from reone must retain its GPL-3.0-compatible terms and required attributions. No redistributable game assets, installers, credentials, or private signing keys belong in this repository.
