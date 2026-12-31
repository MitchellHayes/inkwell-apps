#!/bin/sh
# Tests the catalog engine, then plays the whole app on a pretend screen.
# Needs Linux and gcc or clang. Usage: ./test.sh CATALOG.csv [a folder for pictures]
# CATALOG.csv is https://www.gutenberg.org/cache/epub/feeds/pg_catalog.csv
set -eu
cd "$(dirname "$0")"
CATALOG=$(realpath "$1"); export CATALOG
I=$PWD/build/inkwell
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT HUP INT TERM
F="-std=gnu11 -O1 -g -Wno-unused-function -Wno-unused-variable -Wno-format-truncation -fsanitize=address,undefined"
${CC:-cc} $F test/catalog.c -o "$W/catalog"
"$W/catalog" "$CATALOG"
${CC:-cc} $F -DFONT_DIR="\"$I/fonts/\"" -I"$I/src/ui" -I"$I/third_party/stb" test/play.c -lm -o "$W/play"
"$W/play" "$PWD/test" ${2:-}
