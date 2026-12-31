#!/bin/sh
# Tests the puzzle engine, then plays the whole app against a pretend screen.
# Run from the top as ./test.sh sudoku [a folder for pictures]
set -eu
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
$CC $CFLAGS test/engine.c -o "$W/engine"
"$W/engine" 100
$CC $CFLAGS $UI test/play.c -lm -o "$W/play"
"$W/play" "$@"
