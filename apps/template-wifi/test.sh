#!/bin/sh
# Run from the top as ./test.sh template-wifi [a folder for pictures]
set -eu
PICTURES=${1:+$(cd "$1" && pwd)}
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
$CC $CFLAGS $UI test/play.c -lm -o "$W/play"
cd "$W" && ./play ${PICTURES:+"$PICTURES"}
