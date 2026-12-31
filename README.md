<p align="center"><img src="assets/logo.png" alt="Photo Mode Recontinued" width="620"><br><sub>by mhsndphlvii &nbsp; 1.0.0 beta 2</sub></p>

# Photo Mode Recontinued

Makes GTA VI's own Photo Mode better: fly the camera anywhere, zoom further, change the time and weather, and save photos in 2X or 4X your screen's resolution.

**[Download beta 2](https://github.com/mhsndphlvii/PhotoModeRecontinued/releases)** &nbsp;|&nbsp; [How to install](#how-to-install) &nbsp;|&nbsp; [Controls](#controls) &nbsp;|&nbsp; [It does not work](#it-does-not-work)

<p align="center"><img src="assets/screenshots/more-settings.jpg" alt="The More settings menu with weather, time of day and Render photo, and the controls panel at the top right" width="100%"><br><sub>More settings, with the controls panel at the top right</sub></p>

## What you need

Check these four things before you install:

- [ ] **Windows 10 or 11**, 64-bit
- [ ] **Game version 1.0.2.1**, story mode, offline. The mod does nothing on other versions
- [ ] **A launcher that works with VISE**, see [the list](#which-launchers-work). Start the game with it once, without mods, to be sure it runs
- [ ] **[VISE](https://github.com/letilav0/VISE/releases/latest)**, the free program that loads this mod. Step 1 below shows how to install it

A controller (Xbox or PlayStation) is best. The free camera also works with a keyboard.

## How to install

**First close the game and the launcher.**

### Step 1: install VISE

Already have the latest VISE? Go to step 2.

1. Open the [VISE download page](https://github.com/letilav0/VISE/releases/latest). Under **Assets**, download the file named `VISE-Runner-Bundle-...-windows-x64.zip`.
2. Right-click the zip and choose **Extract All**.
3. In the extracted folder, double-click `Install-VISE.cmd`.
4. If it asks for a folder, choose your **launcher's folder**: the one with `tequila.exe`, `vodka.exe` or similar in it. Not the game's folder.

### Step 2: install this mod

1. Download `PhotoModeExtended-Native-1.0.0-beta.2.zip` from [this mod's download page](https://github.com/mhsndphlvii/PhotoModeRecontinued/releases). Do not use the green **Code** button: that is only the source code.
2. Right-click the zip and choose **Extract All**.
3. Copy the file `PhotoModeExtended.asi` into the **`plugins`** folder inside your launcher's folder. Replace the old file if Windows asks.

It should look like this:

```
your launcher's folder\
  tequila.exe            <- or vodka.exe, larp.exe ...
  xinput1_4.dll          <- from VISE
  vise_core.dll          <- from VISE
  plugins\
    PhotoModeExtended.asi   <- this mod
```

### Step 3: play

1. Start the game from your launcher, as always.
2. Open the pause menu and choose **Photo Mode**.
3. A blue panel with the controls appears at the top right. That means it works.
4. Press **Share** (PlayStation), **View** (Xbox) or **V** (keyboard) to fly.

**Update:** close the game and replace `PhotoModeExtended.asi`. **Remove:** delete that file.

## Which launchers work

| Launcher | Beta 2 |
| --- | --- |
| Tequila, also its native version | Played and works. The native version needs VISE 1.0.0 or newer |
| VODKA, Vodka Continued | Should work, not played yet |
| Larp More Better (LMB) | Should work, not played yet. Use the latest VISE |
| LarpCity, Aura, CNF-Larp, DILIH, Jaxe, Sousa, MiniXS, LARPSLOP, ReVIctory, VIctory, Vesper, AmericasLauncher, Ignition | Should work, not played yet |
| Kelvaroq | Not tested. Needs [its own VISE package](https://github.com/letilav0/VISE/blob/main/docs/kelvaroq.md) |
| Coroq | Not tested. Cannot load this mod by itself |
| Linux (PengVIn) | Not in beta 2. See [linux/README.md](linux/README.md) |

Tried it on another launcher? [Tell me](https://github.com/mhsndphlvii/PhotoModeRecontinued/issues/new), even if it just works.

## Features

<p align="center">
  <img src="assets/screenshots/photo-1.jpg" alt="Photo under dark clouds" width="49%">
  <img src="assets/screenshots/photo-2.jpg" alt="Photo in green fog" width="49%">
  <br><sub>Photos taken with the mod, made smaller for this page</sub>
</p>

* **Free camera:** fly anywhere, through walls too.
* **More zoom and roll** than the game allows.
* **Photos in original size, 2X or 4X**, saved as PNG in `Pictures\Photo Mode Recontinued`.
* **Time of day and weather** (test version). The game's own come back when you leave Photo Mode.
* **Light presets:** save your lights and use them somewhere else.
* Buttons on screen change by themselves for Xbox, PlayStation or keyboard.

## Controls

The panel at the top right shows the buttons for what you are using:

<p align="center">
  <img src="assets/screenshots/controls-xbox.jpg" alt="Controls panel with Xbox buttons" width="32%">
  <img src="assets/screenshots/controls-playstation.jpg" alt="Controls panel with PlayStation buttons" width="32%">
  <img src="assets/screenshots/controls-keyboard.jpg" alt="Controls panel with keyboard keys" width="32%">
  <br><sub>From left to right: Xbox, PlayStation, keyboard</sub>
</p>

<sub>The menu pictures on this page are previews: the mod's own menu drawn over a photo taken with it.</sub>

In free camera:

| Action | Xbox | PlayStation | Keyboard |
| --- | --- | --- | --- |
| Free camera on / off | View | Share | V |
| Fly | Left stick | Left stick | W A S D |
| Look | Right stick | Right stick | Arrow keys |
| Up / down | RT / LT | R2 / L2 | Space / Ctrl |
| Fast (3x) | Left stick click, on / off | L3, on / off | Shift, hold |
| Fly speed down / up | LB / RB | L1 / R1 | 1 / 2 |
| Zoom in / out | D-pad up / down | D-pad up / down | Z / C |
| Roll left / right | D-pad left / right | D-pad left / right | Q / E |
| Reset zoom and roll | Right stick click | R3 | X |
| Extra tab | Menu + RB | Options + R1 | T |
| Hide / show the controls panel | Both stick clicks | L3 + R3 | Alt + H |

In the normal orbit camera the buttons are the game's own. Only View / Share / V, the extra tab, and Menu / Options held with the D-pad (zoom and roll) are the mod's.

Only View / Share / V switches between the two. Set up filters and lights with the game's own controls first; they stay on in free camera.

<p align="center"><img src="assets/screenshots/menu.jpg" alt="The More settings menu with Render photo chosen" width="75%"><br><sub>The extra tab, More settings</sub></p>

The extra tab holds light presets, look sensitivity, fly speed, time of day, weather, and at the bottom Render photo. Wet ground with puddles and a moving world are shown as coming soon. Photos go to `Pictures\Photo Mode Recontinued`.

See [NATIVE.md](NATIVE.md) for the full manual.

## It does not work

Try this first:

| What happens | What to do |
| --- | --- |
| Photo Mode looks the same as before | Check that `PhotoModeExtended.asi` is in `plugins`, not in `mods` or `native`, and that its name still ends in `.asi` |
| There is no `vise.log` in the launcher's folder | VISE is not running. Do step 1 again and choose the launcher's folder |
| The last line of `vise.log` says `still waiting for a game image` | Your VISE is too old for your launcher. The first line of the file shows its version. Native versions of launchers need 1.0.0 or newer: do step 1 again with the latest VISE |
| `vise.log` says `this game build is not supported` | Your game is not version 1.0.2.1 |
| `vise.log` says `could not install hooks` | Another mod may be in the way. Take the other mods out of `plugins` and try again |

### Report a problem

Still not working? **[Open a report here](https://github.com/mhsndphlvii/PhotoModeRecontinued/issues/new)** (you need a free GitHub account) with these three things:

1. Your launcher's name and version.
2. What you did and what happened.
3. The file **`vise.log`** from your launcher's folder. Copy it **right after** the problem, before you start the game again. Drag the file into the text box of the report.

Reports are public, and the log can contain folder names from your PC. Have a look first, and remove your name if it is in there.

### Known limits

* The game's own button bar still says Zoom for L2/R2 in free camera.
* After loading a light preset, open **Lighting** and choose an **Empty Slot** once per light to edit it. This is new in 0.9.3 and has only been tested offline.
* Time cannot run inside Photo Mode. Earlier versions tried it, and it crashed the game.

## Future Plans

* Expand compatibility across all major GTA VI launchers and runners, including VODKA Continued. Tequila Native is already supported.
* Introduce an improved, more polished, and intuitive UI.
* Simplify camera controls for a smoother and more user-friendly experience.
* Further expand camera customization and photography features.
* Shutter speed: motion blur for fast cars, like in the photo modes of racing games. The car stays sharp and the background streaks with its speed. Only an idea so far, not started.

More improvements and features coming soon!

## For developers

How to build it: [BUILD.md](BUILD.md). All details: [NATIVE.md](NATIVE.md). Versions: [CHANGELOG.md](CHANGELOG.md).

## Credits

* A fork of [Photo Mode Extended](https://github.com/elmaleek03/photomodeextended) by elmaleek03
* [VISE](https://github.com/letilav0/VISE) by letilav0 (MIT)
* PengVIn mod interface ([licence](linux/PENGVIN-MOD-LICENSE)) and zlib ([licence](linux/ZLIB-LICENSE)), in the Linux version
* [ViceHook](https://github.com/0x000NULL/vicehook) by 0x000NULL (MIT) and the ScriptHook VI NativeDB (CC BY 4.0), in the older editions

Unofficial. Not affiliated with Rockstar Games or Take-Two. The game is not included.
