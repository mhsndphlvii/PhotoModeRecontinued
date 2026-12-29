#!/usr/bin/env bash
# Builds the Windows plugin with clang (llvm-mingw, for example the one that comes with Windhawk)
# and tests it against the real game executable. It does not start the game. From Git Bash:
#   GAME=/d/path/game_scarlett_master.exe VISE=/path/to/VISE ./build-tequila.sh
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-/c/Program Files/Windhawk/Compiler/bin/clang++.exe}
: "${GAME:?Set GAME to game_scarlett_master.exe}" "${VISE:?Set VISE to a VISE source checkout}"
out=native-build/clang; rm -rf "$out"; mkdir -p "$out" native-package/plugins
flags=(--target=x86_64-w64-mingw32 -std=c++20 -O2 -D_WIN32_WINNT=0x0A00 -static -I"$VISE/sdk/include" -Wall -Wno-unknown-pragmas -Wno-missing-braces -Wno-format-security -Wno-unused-function)
test=(-O3 -march=x86-64-v3)                                       # the pretend game draws on the processor
libs=(-lwindowsapp -ld3d11 -ldwmapi -lgdiplus -lshell32 -luuid -lole32 -loleaut32 -luser32 -lgdi32 -lwinmm)
asi=PhotoModeExtended.asi
"$CXX" "${flags[@]}" -shared -s native_photo.cpp -o "$out/$asi" "${libs[@]}" & a=$!
"$CXX" "${flags[@]}" "${test[@]}" native-test.cpp -o "$out/native-test.exe" -Wl,--image-base=0x300000000 "${libs[@]}" & b=$!
"$CXX" "${flags[@]}" "${test[@]}" hires-test.cpp -o "$out/hires-test.exe" "${libs[@]}" & c=$!
wait $a; wait $b; wait $c
# Each part is a process of its own, with its own plugin copy, settings and photos. Two rounds:
# the photo parts keep the processor busy, and the others measure degrees per second.
pids=(); names=(); bad=0
run() { # name, arguments
  local d="$out/$1"; shift; mkdir -p "$d/native-build"; cp "$out/$asi" "$d/"
  ( cd "$d" && ../native-test.exe "$GAME" "$(cygpath -m "$PWD")/$asi" "$@" >out.txt 2>&1 ) & pids+=($!); names+=("$d/out.txt")
}
finish() {
  for i in "${!pids[@]}"; do
    if wait "${pids[$i]}"; then echo "ok      ${names[$i]}"; else echo "FAILED  ${names[$i]}"; tail -n 25 "${names[$i]}"; bad=1; fi
  done
  pids=(); names=()
}
run main; run main-first runner-first; run main-last runner-last; run menu menu runner-first; finish
run photo2 photo2 runner-first; run photo4 photo4 runner-last
"$out/hires-test.exe" >"$out/hires.txt" 2>&1 & pids+=($!); names+=("$out/hires.txt"); finish
[ $bad = 0 ] || exit 1
cp "$out/$asi" native-package/plugins/
echo "Built and tested: native-package/plugins/$asi"
