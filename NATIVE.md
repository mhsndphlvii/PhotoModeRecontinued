# mhsndphlvi native photomode — native Photo Mode

Changes the game's own Photo Mode instead of adding a separate camera or menu.

* The Photo Mode camera no longer collides with walls and objects.
* **Share** (View on Xbox, V on the keyboard) switches between the normal orbit camera and a free camera. It is the only button that does.
* A panel at the top right shows the controls for the camera in use, as buttons or keys, whichever were used last. It stays while Photo Mode is open. **L3 + R3** together (**Alt + H** on the keyboard) hides it and brings it back. It is drawn over the game, so hide it before taking a screenshot; the mod's own high-res photo leaves it out by itself.

* **Options + R1** opens an extra tab. Circle, Options or the same two again close it (**T** on the keyboard).
* **Options + D-pad up / down** (hold) zooms in or out by changing the field of view. This moves the same setting as the game's own menu; past the end of the game's range the mod adds the rest. A change made in the stock menu afterwards counts instead.
* **Options + D-pad left / right** (hold) tilts the camera (roll). It stops when it reaches level; press again to go past. This too is the game's own roll setting, extended past its range.

## The extra tab

It is drawn over the game, not part of the stock tab strip. Neither the stock menu nor the free camera's own buttons react while it is open; the sticks and triggers still move the camera. D-pad up/down picks a row, left/right changes it, and both go on when held. L1, R1, L3, R3 and Share do nothing there. A button still held when the tab opens or closes does nothing until it is let go.

| Row | What it does |
| --- | --- |
| Light preset | Five slots. Square (X) saves the lights placed in Photo Mode, Triangle (Y, or F on a keyboard) loads them. They are placed around the player, turned to match the direction the player faces. Loaded lights light up at once, but the game's Lighting list does not know them yet: open **Lighting** and choose an **Empty Slot** once per light. The slot then takes over a loaded light instead of making a new one, and edits or deletes that one. |
| Look sensitivity | 10% to 200% of the right stick. Above 100% full speed is reached sooner, not exceeded. |
| Fly speed | Free camera, 0.25 to 40 m/s. |
| Render photo | Original (the size the game runs at), 2X or 4X. When playing at 1920 x 1080 that is 1920 x 1080, 3840 x 2160 or 7680 x 4320. Cross (A) takes it. |
| Time of day | In half hours. Test version. |
| Weather | The kinds this game has, such as Clear, Fog or Rain. Test version. |
| Wet ground and puddles | Coming soon. It cannot be chosen yet. |
| Moving world, frozen player | Coming soon. It cannot be chosen yet. |

### Render photo

1. Set up the shot, open the extra tab, choose **Render photo** and press Cross.
2. Hide the game's menu with **Y / Triangle** during the countdown. Anything still on screen ends up in the photo.
3. In the original size the photo is there right away: exactly the picture on the screen, without the steps below. For 2X and 4X the view jumps around zoomed in, about 15 seconds for 2X and 30 for 4X (the first photo takes a little longer: it tries out the lens). Buttons do nothing meanwhile, except Circle, which cancels. A card in the middle shows how far it is; it is a small window of its own and does not get into the photo. **Rendering done** and a short guitar sound mark the end.
4. The photo is saved as PNG in `Pictures\Photo Mode Recontinued`. The game's own Save Photo still saves at most 1920 x 1080.

For 2X and 4X the mod photographs zoomed-in parts of the frozen view and joins them, so the detail is real, not stretched. Colours, vignette and lens blur follow a normal photo taken first. The parts are taken with the lens blur turned down, because zooming in makes it stronger. What is clearly blurred on the screen stays blurred; what is only slightly soft comes out sharp. For a photo that is sharp everywhere, set the highest f-number first. If the parts do not fit, the normal photo is saved instead. Turn off film grain, grid lines and picture borders for the best result.

Shutter speed and running time (0.8.0 to 0.8.2) are gone: letting the world move inside Photo Mode hangs or crashes the game.

Presets, sensitivity and fly speed are kept in `PhotoModeExtended.dat` beside the plugin.

In free camera the D-pad zooms and rolls, L1/R1 change the fly speed, L3 flies three times as fast and R3 undoes zoom and roll, both when let go. The game's menu does not see these buttons. Share brings the orbit camera and the game's menu back; the effects set there stay on in free camera. Triangle, Circle and Cross still belong to the game there; Square, which is Restore Default or Delete Light in the game's menu, does nothing.

Keyboard: W A S D, Space / Ctrl, Shift (fast), arrow keys (look), Z / C (zoom), Q / E (roll), X (reset), 1 / 2 (fly speed), V (free camera), T (extra tab: arrow keys, Enter to load or take a photo, X to save lights). The keys are read directly while the game is the active window. Runners such as Tequila also turn keys into controller buttons (R is Circle, Q is R1); in free camera the mod hides those that come with one of its own keys. Other keys, such as F for hiding the menu, still do what the runner makes of them.

The pictures of the buttons follow the device touched last: any key or mouse button means the keyboard, and a controller is taken for a PlayStation one when a Sony controller is plugged in and Windows' Xbox interface sees nothing move. A PlayStation controller turned into an Xbox one by Steam Input or DS4Windows therefore shows Xbox buttons.

In free camera the left stick flies (forward goes where you look), the right stick looks around, **R2 rises and L2 sinks**. The game's own bar still says Zoom. Field of view, roll and the other Photo Mode settings are still the game's own. Share returns to the orbit view with its previous pan and distance. Photo Mode always opens in orbit.

Requires game build 1.0.2.1, offline story mode, and a Windows x64 VISE runner with ABI 1.6 or later.

1. Close the game. Put `PhotoModeExtended.asi` in the runner's `plugins` folder. It replaces the older plugin of the same name, so the separate **Photo Mode Extended** pause row disappears.
2. Open the normal **Photo Mode** from the pause menu and move the camera into a wall.

Collision has no toggle. Remove the file and restart to get collision back. Gameplay cameras keep their collision. The game's own limits on distance and panning still apply to the orbit camera. Free camera also works in the first-person view.

## Checking vise.log

* `native Photo Mode hooks installed`: loaded correctly.
* `stock photo camera active, collision off`: the Photo Mode camera has run with collision off.
* `Share pressed`: the button was received while Photo Mode was open.
* `free camera on` / `free camera off, ended N m from where it started`: the switch worked, how far the camera flew, and whether a stick, a trigger or a key was seen.
* `player's place took N ms`: how long the game took to say where the player is, for light presets. `Photo Mode opened, the player's place is N s old`: when it was last asked.
* `runner ...`: the launcher's program the game runs in.
* `the runner has its own controller function`: the launcher put its own function into the game's controller table. The mod works on top of it.
* `the game function at ... could not be used`: why the mod did not start.
* `N of M loaded lights kept after a second`: whether the game left a loaded preset alone.
* `pause state: ...`: how Photo Mode holds the world still, for a future safe way to run time.
* `field of view ... is the game's own setting now`: our buttons and the game's setting agree. `the menu has our ...`: the menu script uses our number. `... changed in the menu`: the stock menu took over.
* `the menu took loaded light N` / `light N is in the menu`: a slot of the Lighting list now holds a loaded light.
* `controller found`: the plugin sees the controller the game is using. `controller found, read by the runner`: the same, and the runner (such as the native version of Tequila) reads it in place of the game.
* `this game build is not supported, nothing changed`: a different game version.

## Build

`build-native.cmd` needs Visual Studio C++ tools, `VISE` set to a VISE source checkout and `GAME` set to the 1.0.2.1 executable. The test maps the executable and runs the game's own camera update with physics results simulated. It does not start the game.
* `saving:` / `loading:` / `a second after loading:`: what happened to a light preset. `values held against the game's script` means the game tried to put its old values back.
* `lens ... detail`: how much sharper the picture got with another lens setting; `lens for the parts` is the one used. `photo part ... used`: how much of each part went into the photo, the rest comes from the normal photo.
