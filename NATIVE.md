# mhsndphlvi native photomode — native Photo Mode

Changes the game's own Photo Mode instead of adding a separate camera or menu.

* The Photo Mode camera no longer collides with walls and objects.
* **Options or Share** (Menu or View on Xbox) switches between the normal orbit camera and a free camera.
* A button guide at the right edge shows the switch, and Ascend/Descend for RT/LT in free camera. It appears when Photo Mode opens and after each switch, then fades after 7 seconds.

* **Options + R1** opens an extra tab. L1, R1 or Circle closes it.
* **Options + D-pad up / down** (hold) zooms in or out by changing the field of view. This moves the same setting as the game's own menu; past the end of the game's range the mod adds the rest. A change made in the stock menu afterwards counts instead.
* **Options + D-pad left / right** (hold) tilts the camera (roll). It stops when it reaches level; press again to go past. This too is the game's own roll setting, extended past its range.

## The extra tab

It is drawn over the game, not part of the stock tab strip. The stock menu gets no button presses while it is open. D-pad up/down picks a row, left/right changes it.

| Row | What it does |
| --- | --- |
| Light preset | Five slots. Square (X) saves the lights placed in Photo Mode, Cross (A) loads them. They are placed around the player, turned to match the direction the player faces. Loaded lights light up at once, but the game's Lighting list does not know them yet: open **Lighting** and choose an **Empty Slot** once per light. The slot then takes over a loaded light instead of making a new one, and edits or deletes that one. |
| Look sensitivity | 10% to 200% of the right stick. Above 100% full speed is reached sooner, not exceeded. |
| Fly speed | Free camera, 0.25 to 40 m/s. |
| High-res photo | 2X or 4X the screen's resolution: 3840 x 2160 or 7680 x 4320 when playing at 1920 x 1080. Cross (A) takes it. |

### High-res photo

1. Set up the shot, open the extra tab, choose **High-res photo** and press Cross.
2. Hide the game's menu with **Y / Triangle** during the countdown. Anything still on screen ends up in the photo.
3. The view jumps around zoomed in, about 15 seconds for 2X and 30 for 4X (the first photo takes a little longer: it tries out the lens). Buttons do nothing meanwhile, except Circle, which cancels.
4. The photo is saved as PNG in `Pictures\PhotoModeExtended`. The game's own Save Photo still saves at most 1920 x 1080.

The mod photographs zoomed-in parts of the frozen view and joins them, so the detail is real, not stretched. Colours, vignette and lens blur follow a normal photo taken first. The parts are taken with the lens blur turned down, because zooming in makes it stronger. What is clearly blurred on the screen stays blurred; what is only slightly soft comes out sharp. For a photo that is sharp everywhere, set the highest f-number first. If the parts do not fit, the normal photo is saved instead. Turn off film grain, grid lines and picture borders for the best result.

Shutter speed and running time (0.8.0 to 0.8.2) are gone: letting the world move inside Photo Mode hangs or crashes the game.

Presets, sensitivity and fly speed are kept in `PhotoModeExtended.dat` beside the plugin.

In free camera the left stick flies (forward goes where you look), the right stick looks around, **R2 rises and L2 sinks**. The game's own bar still says Zoom. Field of view, roll and the other Photo Mode settings are still the game's own. The same button returns to the orbit view with its previous pan and distance. Photo Mode always opens in orbit.

Requires game build 1.0.2.1, offline story mode, and a Windows x64 VISE runner with ABI 1.6 or later.

1. Close the game. Put `PhotoModeExtended.asi` in the runner's `plugins` folder. It replaces the older plugin of the same name, so the separate **Photo Mode Extended** pause row disappears.
2. Open the normal **Photo Mode** from the pause menu and move the camera into a wall.

Collision has no toggle. Remove the file and restart to get collision back. Gameplay cameras keep their collision. The game's own limits on distance and panning still apply to the orbit camera. Free camera also works in the first-person view.

## Checking vise.log

* `native Photo Mode hooks installed`: loaded correctly.
* `stock photo camera active, collision off`: the Photo Mode camera has run with collision off.
* `Options pressed` / `Share pressed`: the button was received while Photo Mode was open.
* `free camera on` / `free camera off, ended N m from where it started`: the switch worked, and how far the camera flew.
* `label "..." key ...`: names and text keys of Photo Mode's own labels, for finding the stock ones.
* `N of M loaded lights kept after a second`: whether the game left a loaded preset alone.
* `pause state: ...`: how Photo Mode holds the world still, for a future safe way to run time.
* `field of view ... is the game's own setting now`: our buttons and the game's setting agree. `the menu has our ...`: the menu script uses our number. `... changed in the menu`: the stock menu took over.
* `the menu took loaded light N` / `light N is in the menu`: a slot of the Lighting list now holds a loaded light.
* `controller found`: the plugin sees the controller the game is using. `controller found, read by the runner`: the same, and the runner (the native version of Tequila) reads it in place of the game.
* `this game build is not supported, nothing changed`: a different game version.

## Build

`build-native.cmd` needs Visual Studio C++ tools, `VISE` set to a VISE source checkout and `GAME` set to the 1.0.2.1 executable. The test maps the executable and runs the game's own camera update with physics results simulated. It does not start the game.
* `saving:` / `loading:` / `a second after loading:`: what happened to a light preset. `values held against the game's script` means the game tried to put its old values back.
* `lens ... detail`: how much sharper the picture got with another lens setting; `lens for the parts` is the one used. `photo part ... used`: how much of each part went into the photo, the rest comes from the normal photo.
