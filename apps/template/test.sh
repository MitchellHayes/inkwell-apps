#!/bin/sh
# Run from the top as ./test.sh template [a folder for pictures]
set -eu
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
$CC $CFLAGS $UI test/play.c -lm -o "$W/play"
"$W/play" "$@"
