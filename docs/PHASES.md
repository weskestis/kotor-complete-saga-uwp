# Ordered project phases (Xbox first)

- [x] CP1A: Independent graphics settings model + parser + validation + portable tests.
- [x] CP1B: Native UWP x64 host SOURCE with D3D11 clear and gamepad-navigable diagnostics.
- [x] CP1C: GPU offscreen render target SOURCE with independent internal resolution + CI dev-signing pipeline, and portable tests.
- [x] CP1D Windows compilation and development signing passed.
- [ ] CP1D Xbox check. Use Y in CP1E for the original probe and verify the backbuffer, controls and settings on hardware.
- [x] CP1E reader and viewer. Index ERF, decode TPC/TGA, display a rotating mesh and flat preview.
- [ ] CP1E hardware check. Load an owned PC texture on Xbox using the [test guide](CP1E-XBOX.md).
- [x] CP1F 0.1.5.0. [Explore Meridian](CP1F-XBOX.md) with first-person movement, floor and wall collision, a sliding hatch, and frame rate logging. Load static room models and walkmeshes. Windows rendering and synthetic file tests passed.
- [x] CP1F 0.1.5.1. Separate internal and read-only USB source options per game for rooms and textures.
- [x] CP1F 0.1.5.2. Read stored ZIP packs in place and combine loose rooms on one layout. Locally verified connected KOTOR I rooms, collision and textures using privately supplied data.
- [ ] Optional CP1F physical USB test when hardware is available.
- [ ] CP1F Xbox check. Verify both sections of Meridian and inspect the frame rate log. Import one owned retail room from each game and check texture coverage, spawn and collision.
- [ ] CP2: Reone game/scene mechanics, KOTOR 1 dialogs/combat/saves, first campaign testing.
- [ ] CP3: KOTOR 2 content and rules, campaign select and separate save slots.
- [ ] CP4: Complete Saga storyline handoff; Expanded Galaxy alternate mode; no wholesale copyright asset redistribution.
- [ ] CP5: Optional progression-safe randomized mode and New Game+.

Every checkpoint: build validation, logs, rollback, a recoverable source archive and eventually signed MSIX. Do not represent project as playable before Xbox hardware confirmation.
