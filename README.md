# mhsndphlvi native photomode

Adds a free camera, wider zoom, roll, light presets and high-resolution photos to the game's own Photo Mode.

A fork of Photo Mode Extended by elmaleek03 that adds support for the **native version of Tequila**. Original: [elmaleek03/photomodeextended](https://github.com/elmaleek03/photomodeextended).

For game build **1.0.2.1**, offline story mode only. On any other build it changes nothing. See [CHANGELOG.md](CHANGELOG.md) for versions.

## Features

* **Tequila Native support:** works with Tequila's native PC version, which the original mod does not.
* **No collision:** the Photo Mode camera passes through walls and objects.
* **Free camera:** fly anywhere instead of orbiting the character.
* **More zoom and roll:** goes past the limits of the stock menu.
* **Light presets:** save the lights you placed and load them somewhere else. Five slots.
* **High-res photos:** 2X or 4X your screen's resolution, saved as PNG.

## Requirements

* **Any Windows launcher with [VISE](https://github.com/letilav0/VISE) installed.** VISE needs plugin ABI 1.6 or later; the latest release is fine.
* Game build **1.0.2.1**, offline story mode
* Windows x64
* A controller

VISE lists these launchers and runners as supported, among others: VODKA, Aura, LarpCity, CNF-Larp, DILIH, Jaxe, Sousa, MiniXS, LARPSLOP, ReVIctory, VIctory, Vesper, AmericasLauncher and Ignition. This mod has not been tested on each of them.

* **Tequila** is supported, including its native version (**Experimental: Native PC renderer**). Put the plugin in the `plugins` folder beside `tequila.exe`, not in `native` or `mods`.
* **Kelvaroq** uses its own VISE package: follow [VISE's Kelvaroq guide](https://github.com/letilav0/VISE/blob/main/docs/kelvaroq.md).
* **Coroq** does not load `.asi` files itself, and this mod has not been tested there.
* **PengVIn (Linux)** has a separate version that does not need VISE: see [linux/README.md](linux/README.md).

## How To Install

### 1. Install VISE

Skip this if your launcher already has it.

1. Close the game and the launcher.
2. Download `VISE-Runner-Bundle-<version>-windows-x64.zip` from [VISE's releases](https://github.com/letilav0/VISE/releases/latest).
3. Extract the whole zip and run `Install-VISE.cmd`. If it does not find your launcher, select the folder that holds the runner's `.exe` (for example `vodka.exe`), not the game's folder.

That folder should now contain `xinput1_4.dll`, `vise_core.dll`, `vise.ini` and a `plugins` folder.

### 2. Install Photo Mode Extended

1. Extract `PhotoModeExtended-Native-<version>.zip`.
2. Copy `PhotoModeExtended.asi` into the `plugins` folder from step 1, replacing any older version:

   ```
   runner folder\
     vodka.exe              (or your runner's .exe)
     xinput1_4.dll
     vise_core.dll
     vise.ini
     plugins\
       PhotoModeExtended.asi
   ```

3. Start the game from your launcher and open **Photo Mode** from the pause menu. A button guide appears at the right edge of the screen.

Keep the `.asi` extension: VISE does not load a plugin renamed to `.dll`. In VODKA, use VISE's `plugins` folder, not `mods`.

If nothing changed, see [Troubleshooting](#troubleshooting).

**To update,** close the game and replace the `.asi`. **To uninstall,** delete it.

## Controls

| PlayStation | Xbox | Action |
| --- | --- | --- |
| Options or Share | Menu or View | Switch between orbit and free camera |
| Left stick / right stick | Left stick / right stick | Fly / look (free camera) |
| R2 / L2 | RT / LT | Rise / sink (free camera) |
| Options + D-pad up / down | Menu + D-pad up / down | Zoom in / out |
| Options + D-pad left / right | Menu + D-pad left / right | Roll |
| Options + R1 | Menu + RB | Open the extra tab |

The extra tab holds light presets, look sensitivity, fly speed and high-res photo. Photos go to `Pictures\PhotoModeExtended`.

See [NATIVE.md](NATIVE.md) for the full manual.

## Troubleshooting

Search `vise.log`, beside the runner's `.exe`, for `PhotoModeExtended`:

| Message | Meaning |
| --- | --- |
| `native Photo Mode hooks installed` | The mod loaded correctly |
| `this game build is not supported` | The game is not build 1.0.2.1 |
| `could not install hooks` | The mod could not start; another mod may use the same game functions |
| No lines at all | VISE is not running, or the file is not in `plugins` |

Known limits:

* The game's own button bar still says Zoom for L2/R2 in free camera.
* After loading a light preset, open **Lighting** and choose an **Empty Slot** once per light to edit it. This is new in 0.9.3 and has only been tested offline.
* Time cannot run inside Photo Mode. Earlier versions tried it, and it crashed the game.

## Build

You need the Visual Studio C++ tools (x64), a VISE source checkout and your own copy of the game executable, which the tests use. They do not start the game.

```bat
set VISE=C:\path\to\VISE
set GAME=C:\path\to\game_scarlett_master.exe
build-native.cmd
```

This tests the plugin and leaves it in `native-package\plugins`.

Without Visual Studio, from Git Bash with a clang for Windows (llvm-mingw; the one in Windhawk is found by itself):

```sh
GAME=/d/path/game_scarlett_master.exe VISE=/path/to/VISE ./build-tequila.sh
```

It also runs the tests with a stand-in for Tequila's controller function, installed before and after the plugin.

## Release

The version lives only in `version.h`. Release files go to `dist\<version>`, which git ignores.

1. `.\set-version.ps1 0.9.4` changes `version.h` and starts a section in `CHANGELOG.md`. Fill that in.
2. `.\release.ps1 -Check` builds, tests and packages both systems into `native-build\candidate`. Try the plugin in the game.
3. Commit, then run `.\release.ps1`. It builds and tests again, writes the packages and `SHA256SUMS.txt` to `dist\0.9.4`, and adds the git tag `v0.9.4`. It pushes nothing.

A release needs a clean `main` branch and never overwrites an existing version. Set `VISE` and `GAME` as above. The Linux build runs in WSL with g++ 13 and zlib1g-dev; `-SkipLinux` leaves it out.

Version numbers: raise the last one for fixes, the middle one for new features.

## Source

The mod is `native_photo.cpp`, with `hires.h` and `window_shot.h` for high-res photos. `photo.cpp`, `build.cmd` and `build-vise.cmd` belong to older editions and are not needed.

## Future Plans

* Expand compatibility across all major GTA VI launchers and runners, including VODKA Continued. Tequila Native is already supported.
* Introduce an improved, more polished, and intuitive UI.
* Simplify camera controls for a smoother and more user-friendly experience.
* Further expand camera customization and photography features.

More improvements and features coming soon!

## Credits

* [VISE](https://github.com/letilav0/VISE) by letilav0 (MIT)
* PengVIn mod interface ([licence](linux/PENGVIN-MOD-LICENSE)) and zlib ([licence](linux/ZLIB-LICENSE)), in the Linux version
* [ViceHook](https://github.com/0x000NULL/vicehook) by 0x000NULL (MIT) and the ScriptHook VI NativeDB (CC BY 4.0), in the older editions

Unofficial. Not affiliated with Rockstar Games or Take-Two. The game is not included.
