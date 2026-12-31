# Changelog

## 1.0.0-beta.2 - 2026-12-31

- Fixed 2X and 4X photos with lens blur: wide, hard-edged outlines around trees, poles and people, most of all in the evening. They came when the game made the zoomed-in parts much brighter or darker than the photo.
- Fixed dark and bright rims around lamps, neon signs and lit windows in 2X and 4X photos at night. Lights keep the colour and glow they have on the screen.
- README: the launchers' native versions need VISE 1.0.0 or newer, and what to do when `vise.log` keeps waiting for the game.

## 1.0.0-beta.1 - 2026-12-30

- **Render photo** can also save the original size: exactly the picture on the screen, right away.
- Made ready for other launchers with VISE (VODKA, Vodka Continued, Larp More Better and more). A launcher that puts its own function into the game's controller table no longer stops the mod: both work. Tested offline; only Tequila has been played with this version.
- `vise.log` names the launcher's program, and the game function when the mod cannot start.
- The mod no longer touches the game's text function, which was only there to look up names.
- First version under the name Photo Mode Recontinued, with its own logo.
- The controls panel, the extra tab and the messages look like the game's own Photo Mode menu: dark blue, see-through at the right, with a white row for the choice and flat white buttons.
- Only Share / View / V switches the camera. Options / Menu / Esc no longer does, nor hands the buttons to the game's menu.
- The panel and a message explain what each set of controls does. Field of view and roll are no longer listed for the orbit camera.
- **More settings** has time of day and weather (test version), and a small white icon beside every row. Rain, drizzle and storms bring their rain along. They go back to the game's own when Photo Mode closes. Wet ground with puddles and a moving world with a frozen player are shown as coming soon.
- Buttons no longer do two things at once. In More settings L1 / R1 no longer close it, Share does not switch the camera behind it, and Options closes only the tab. In free camera Square / X no longer resets a row of the game's hidden menu. A button still held when the tab or the camera changes does nothing until let go.
- In More settings holding the D-pad up or down goes on, and a slightly slanted press no longer changes a value.
- **Render photo** is the last row of More settings, in pink, and the only one that uses A / Cross / Enter. Light presets load with Y / Triangle / F.
- Photos are saved in `Pictures\Photo Mode Recontinued`. Older ones stay where they are.
- High-res photos show a progress bar while they are made, then "Rendering done" with a short guitar flourish (made by the mod itself, in `sting.h`).
- Fixed black blots between leaves and faint lines in the sky of high-res photos.
- The extra tab is headed More settings + photo render up to 4K, without shoulder buttons.

## 0.9.3-tequila.5 - 2026-12-29

- The controls have a rounded glass panel of their own at the top right. It no longer fades; L3 + R3 or Alt + H hides and shows it.
- The extra tab has the same look.
- L3 and R3 act when let go, so that pressing both does nothing else.

## 0.9.3-tequila.4 - 2026-12-29

- Fewer hitches: the player's place, which only light presets need, is asked for when Menu / Options / Esc is pressed and otherwise every ten seconds, no longer all the time, and not by itself in the first 30 seconds. The controls are unchanged.

## 0.9.3-tequila.3 - 2026-12-29

- The button guide and the extra tab draw the buttons as pictures, and change by themselves to the keyboard, an Xbox controller or a PlayStation controller, whichever was touched last.

## 0.9.3-tequila.2 - 2026-12-29

- Free camera works with the keyboard: W A S D, Space / Ctrl, Shift, arrow keys, Z / C, Q / E, X, 1 / 2, V and T.
- Free camera needs no button combinations: D-pad zooms and rolls, LB / RB change the speed, L3 is fast, R3 resets. Menu / Options hands the buttons to the game's menu and back without leaving the spot. It no longer ends free camera; View / Share does.
- The button guide shows keys or buttons, whichever were used last.
- The player's place is asked for less often when the game answers slowly, against hitches of about 20 ms. `vise.log` says how long it took.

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
