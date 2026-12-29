# Changelog

## 0.9.3-tequila.1 - 2026-12-29

- This fork is called mhsndphlvi native photomode. The file is still `PhotoModeExtended.asi`.
- Works with the native version of Tequila (Experimental: Native PC renderer). Tequila puts its own function in place of the game's controller update and checks its first bytes before that. The mod now replaces the entry in the pad's function table and leaves the function alone, so both work, whichever loads first.
- High-res photos no longer pick an overlay window, such as VISE's menu, that lies over the game.
- `build-tequila.sh` builds and tests with clang, without Visual Studio.
- The PengVIn (Linux) version is unchanged.

## 0.9.3 - 2026-12-23

- Zoom and roll buttons change the stock menu's own settings, so both stay in step.
- Loaded lights can be taken over by an Empty Slot in the stock Lighting list.
- First PengVIn (Linux) build, 2026-12-25.

## 0.9.2 - 2026-12-23

- High-res photos: much less unwanted blur.

## 0.9.1 - 2026-12-23

- Light presets: fixed the direction they are turned to when loaded, and hold loaded values.

## 0.9.0 - 2026-12-23

- Added high-res photos (2X and 4X) and roll on Options + D-pad left / right.
- Removed the focus buttons from 0.8.5.

## 0.8.5 - 2026-12-22

- Added a focus guide and focus distance buttons.

## 0.8.4 - 2026-12-22

- Light presets work while Photo Mode is open.

## 0.8.3 - 2026-12-22

- Removed running time and shutter blur: they hung or crashed the game.

## 0.8.0 to 0.8.2 - 2026-12-22

- Added the extra tab, light presets, look and fly speed, and zoom on Options + D-pad.
- Added running time and shutter blur. Do not use these versions; see 0.8.3.

## 0.7.0 and 0.7.1 - 2026-12-22

- Added rise and sink on R2 / L2, and the button guide.

## 0.6.0 to 0.6.3 - 2026-12-22

- Added the free camera.

## 0.5.0 - 2026-12-22

- First version inside the game's own Photo Mode: camera collision off.
- Versions before this used a separate camera and panel.
