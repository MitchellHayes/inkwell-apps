#!/bin/sh
# Tests the catalog engine, then plays the whole app on a pretend screen.
# Run from the top as ./test.sh free-books [CATALOG.csv] [a folder for pictures]
# It uses test/sample.csv, a small part of the catalog, unless given all of
# https://www.gutenberg.org/cache/epub/feeds/pg_catalog.csv
set -eu
CATALOG=${1:-test/sample.csv}
CATALOG=$(cd "$(dirname "$CATALOG")" && pwd)/$(basename "$CATALOG"); export CATALOG
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
$CC $CFLAGS test/catalog.c -o "$W/catalog"
"$W/catalog" "$CATALOG"
$CC $CFLAGS $UI test/play.c -lm -o "$W/play"
"$W/play" "$PWD/test" ${2:+"$2"}
