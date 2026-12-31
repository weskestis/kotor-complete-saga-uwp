# KOTOR I PC → Xbox UWP x64

This branch's native build is under `native/`. It runs an initial port of the GOG PC character rules and a free-camera geometry test in the first area. There is no campaign, simulation or save support yet. The new app has its own identity and does not start the legacy runtime.

Source and private test data are separate. Keep installed game files and generated K1PC.k1pack out of Git. Windows build entry points are `test_windows.ps1` and `uwp/build.ps1`.

Based on [swkotor1-reconstruction](https://github.com/mattlgroff/swkotor1-reconstruction/tree/ac462c8c2cabd937fe97f918df8a4d317668b6fe), modern GOG track by mattlgroff, with attribution in NOTICE-reconstruction.txt. This project retains its GPL-3.0 license. Original game materials belong to their respective owners.
