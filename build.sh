#!/bin/sh
# Builds apps for the Kindle, each one static ARM program in out/.
# Usage: ./build.sh APP...    ./build.sh all    ./build.sh headers
# Needs git and Zig 0.16.0 (pip install ziglang==0.16.0, or zig on the PATH).
# INKWELL can point at a checkout of Inkwell to use instead of the pinned one.
set -eu
cd "$(dirname "$0")"
[ $# -gt 0 ] || { echo "usage: ./build.sh APP... (one of: $(ls apps | tr '\n' ' '))" >&2; exit 2; }
PIN=7a5adec5e076bedd1cb4b16a011cd8d01ca54109
I=${INKWELL:-build/inkwell}
if [ ! -d "$I" ]; then
    git init -q "$I"
    git -C "$I" fetch -q --depth 1 https://github.com/pragyaangaur/inkwell "$PIN"
    git -C "$I" checkout -q FETCH_HEAD
fi
[ "$1" != headers ] || exit 0
[ "$1" != all ] || set -- $(ls apps)
if [ -z "${ZIG:-}" ]; then
    if command -v zig >/dev/null; then ZIG=zig; else ZIG="python3 -m ziglang"; fi
fi
v=$($ZIG version)
[ "$v" = 0.16.0 ] || echo "note: Zig $v, so files may differ from the releases (0.16.0)" >&2
mkdir -p out
for app; do
    app=$(basename "$app")
    src=$(ls "apps/$app/src/"*.c) # one .c file, which names the program
    out=out/$(basename "$src" .c)
    $ZIG cc -target arm-linux-musleabihf -mcpu=generic+v7a+vfp3d16 -std=gnu11 -O2 -static -s \
        -fstack-protector-strong -Wno-unused-function -Wno-unused-variable \
        -I"$I/src/ui" -I"$I/third_party/stb" -Ishared "$src" -lm -o "$out"
    if command -v sha256sum >/dev/null; then sha256sum "$out"; else shasum -a 256 "$out"; fi
done
