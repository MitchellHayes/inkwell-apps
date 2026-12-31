#!/bin/sh
# Builds out/freebooks for the Kindle: one static ARM program.
# Needs git and Zig 0.16.0 (pip install ziglang==0.16.0, or zig on the PATH).
# Usage: ./build.sh [a checkout of Inkwell]
set -eu
cd "$(dirname "$0")"
INKWELL=${1:-build/inkwell}
PIN=7a5adec5e076bedd1cb4b16a011cd8d01ca54109
if [ ! -d "$INKWELL" ]; then
    git init -q "$INKWELL"
    git -C "$INKWELL" fetch -q --depth 1 https://github.com/pragyaangaur/inkwell "$PIN"
    git -C "$INKWELL" checkout -q FETCH_HEAD
fi
if [ -z "${ZIG:-}" ]; then
    if command -v zig >/dev/null; then ZIG=zig; else ZIG="python3 -m ziglang"; fi
fi
v=$($ZIG version)
[ "$v" = 0.16.0 ] || echo "note: Zig $v, so the file may differ from the release (0.16.0)" >&2
mkdir -p out
$ZIG cc -target arm-linux-musleabihf -mcpu=generic+v7a+vfp3d16 -std=gnu11 -O2 -static -s \
    -fstack-protector-strong -Wno-unused-function -Wno-unused-variable \
    -I"$INKWELL/src/ui" -I"$INKWELL/third_party/stb" src/freebooks.c -lm -o out/freebooks
if command -v sha256sum >/dev/null; then sha256sum out/freebooks; else shasum -a 256 out/freebooks; fi
