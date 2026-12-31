#!/bin/sh
# Tests the puzzle engine, then plays the whole app against a pretend screen.
# Needs Linux and gcc or clang. Usage: ./test.sh [a checkout of Inkwell] [a folder for pictures]
set -eu
cd "$(dirname "$0")"
INKWELL=$(cd "${1:-build/inkwell}" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
CC=${CC:-cc}
FLAGS="-std=gnu11 -O1 -g -Wno-unused-function -Wno-unused-variable -fsanitize=address,undefined"
$CC $FLAGS test/engine.c -o "$W/engine"
"$W/engine" 100
$CC $FLAGS -DFONT_DIR="\"$INKWELL/fonts/\"" -I"$INKWELL/src/ui" -I"$INKWELL/third_party/stb" test/play.c -lm -o "$W/play"
"$W/play" ${2:-}
