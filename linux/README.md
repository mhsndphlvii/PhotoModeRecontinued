# Photo Mode Extended for PengVIn (Linux)

The same mod as the Windows version, as a native PengVIn mod. VISE is not needed. It changes the game's own Photo Mode instead of adding a separate camera or menu.

## Install

1. Close the game. Unpack the archive into PengVIn's mods folder, normally `~/.local/share/PengVIn/mods`:

       tar -xzf PhotoModeExtended-PengVIn-VERSION.tar.gz -C ~/.local/share/PengVIn/mods

2. In the PengVIn launcher, open **Mods** and switch **Photo Mode Extended** on. New mods start switched off.
3. Start the game and open **Photo Mode** from the pause menu.

Needs game build 1.0.2.1, offline story mode, a PengVIn with mod interface 1.6 or later (made for 0.3.2), glibc 2.38 or later, and a controller.

## Controls

| Buttons | What they do |
| --- | --- |
| Share (View) | Orbit camera / free camera |
| Left stick, R2, L2 in free camera | Fly, rise, sink |
| Options + D-pad up / down | Field of view |
| Options + D-pad left / right | Roll |
| Options + R1 | Extra tab: light presets, look and fly speed, high-res photo. Circle or Options closes it |

The Photo Mode camera also no longer collides with walls and objects.

* **Light presets:** Square (X) saves, Triangle (Y) loads. Loaded lights light up at once. To edit one, open **Lighting** and choose an **Empty Slot**: the slot takes over a loaded light.
* **Render photo:** the game's output resolution, or 2X or 4X that. Press Cross, hide the menu with Triangle (Y) during the countdown, then wait while the view jumps around. Circle cancels. The PNG goes to `PhotoModeExtended` in your pictures folder.

## Good to know

* For high-res photos, leave both **Third-Person FOV** rows (on Foot, in Vehicles) on **Title default** in PengVIn's own settings. PengVIn changes the camera after this mod, so with another value the parts may not fit together.
* PengVIn's own HUD and other mods' overlays are not in high-res photos. The game's menus are, unless hidden.
* With HDR on, the photo is saved in normal colours (SDR).
* Presets and speeds are kept in `.pengvin/data/photo-mode-extended/PhotoModeExtended.dat` in the mods folder. The file is the same as `PhotoModeExtended.dat` on Windows, so it can be copied over.

## If something is wrong

Look in `.pengvin/logs/photo-mode-extended.log` in the mods folder.

* `native Photo Mode hooks installed`: loaded correctly.
* `controller found`: the mod sees your controller.
* `this game build is not supported` or `only for game build 1.0.2.1`: another game version. Nothing was changed.
* `another mod holds it`: another mod uses the same game function. Switch that mod off.

## Build

`GAME=/path/game_scarlett_master.exe VISE=/path/to/VISE-source linux/build.sh`, with g++ 13 and zlib1g-dev. The tests run the game's own camera, menu and light code inside a stand-in for PengVIn. They do not start the game.
