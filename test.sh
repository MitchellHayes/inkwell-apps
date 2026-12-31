#!/bin/sh
# Tests apps on a pretend screen. Needs Linux and gcc or clang.
# Usage: ./test.sh APP [what its own test.sh takes]    ./test.sh all
set -eu
cd "$(dirname "$0")"
[ $# -gt 0 ] || { echo "usage: ./test.sh APP (one of: $(ls apps | tr '\n' ' '))" >&2; exit 2; }
./build.sh headers
INKWELL=$(cd "${INKWELL:-build/inkwell}" && pwd)
SHARED=$PWD/shared
CC=${CC:-cc}
CFLAGS="-std=gnu11 -O1 -g -Wno-unused-function -Wno-unused-variable -Wno-format-truncation -fsanitize=address,undefined"
UI="-DFONT_DIR=\"$INKWELL/fonts/\" -I$INKWELL/src/ui -I$INKWELL/third_party/stb -I$SHARED"
export INKWELL SHARED CC CFLAGS UI
if [ "$1" = all ]; then
    for a in apps/*/; do echo "== $(basename "$a")"; (cd "$a" && ./test.sh); done
else
    app=$(basename "$1"); shift
    cd "apps/$app" && ./test.sh "$@"
fi
