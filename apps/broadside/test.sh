#!/bin/sh
# Tests the rules, plays the app against a pretend screen, then runs two whole
# apps against each other over real sockets while links are cut at random.
# Needs Python 3 too, and port 2135 free.
# Run from the top as ./test.sh broadside [a folder for pictures]
set -eu
HERE=$PWD
PICTURES=${1:+$(cd "$1" && pwd)}
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
$CC $CFLAGS test/rules.c -o "$W/rules"
"$W/rules"
$CC $CFLAGS $UI test/play.c -lm -o "$W/play"
cd "$W"
./play solo ${PICTURES:+"$PICTURES"}
./play net "$PICTURES" 10 chaos 2>/dev/null
python3 "$HERE/test/compare.py" .
