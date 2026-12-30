# Building Photo Mode Recontinued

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

1. `.\set-version.ps1 1.0.0-beta.2` changes `version.h` and starts a section in `CHANGELOG.md`. Fill that in.
2. `.\release.ps1 -Check` builds, tests and packages both systems into `native-build\candidate`. Try the plugin in the game.
3. Commit, then run `.\release.ps1`. It builds and tests again, writes the packages and `SHA256SUMS.txt` to `dist\1.0.0-beta.2`, and adds the git tag `v1.0.0-beta.2`. It pushes nothing.

A release needs a clean `main` branch and never overwrites an existing version. Set `VISE` and `GAME` as above. The Linux build runs in WSL with g++ 13 and zlib1g-dev; `-SkipLinux` leaves it out.

Version numbers: raise the last one for fixes, the middle one for new features.

## Source

The mod is `native_photo.cpp`, with `hires.h` and `window_shot.h` for high-res photos, `progress.h` for their progress card and `sting.h` for the sound at the end. `photo.cpp`, `build.cmd` and `build-vise.cmd` belong to older editions and are not needed.
