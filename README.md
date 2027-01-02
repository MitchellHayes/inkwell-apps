# Apps for Inkwell

Apps for [Inkwell](https://github.com/pragyaangaur/inkwell), the Linux system for jailbroken Kindle Paperwhites.

| App | What it does |
|---|---|
| [Broadside](apps/broadside) | Sink the other fleet, on two Kindles over Wi-Fi or against the Kindle |
| [Free Books](apps/free-books) | Browse, search and download Project Gutenberg's books |
| [Sudoku](apps/sudoku) | Number puzzles made on the Kindle, in four levels |

## Installing

They need a Paperwhite 4 with Inkwell 1.9.0. Add the catalog once, in Inkwell's Terminal or over SSH:

```sh
inkwell-apps catalogs add https://raw.githubusercontent.com/MitchellHayes/inkwell-apps/main/catalog
```

Then install from **Settings > Apps**. Inkwell runs every app as root and hasn't reviewed this catalog, so look before you install.

## Building

You need git and Zig 0.16.0 (`pip install ziglang==0.16.0`). The tests need Linux and gcc or clang.

```sh
./build.sh sudoku      # or several, or "all". Programs go in out/
./test.sh sudoku       # or "all"
```

`build.sh` fetches Inkwell's UI headers at a fixed commit and prints each program's SHA-256.

## Layout

- `apps/<name>/` has an app's `src`, `test`, `README.md` and `LICENSES.txt`. `src` holds one `.c` file, which names the program, and any headers.
- `apps/template/` is a small working app with a test, to copy.
- `apps/template-wifi/` is the same for an app on two Kindles: it hosts, joins, reconnects and carries on.
- `shared/link.h` is the Wi-Fi link between two Kindles. The top of the file says how to use it.
- `shared/testscreen.h` is the pretend Kindle screen for tests, and `shared/testwall.h` the pretend firewall.
- `catalog/` is what Inkwell's Apps screen reads.

## Starting an app

```sh
cp -r apps/template apps/minesweeper
mv apps/minesweeper/src/template.c apps/minesweeper/src/minesweeper.c
```

For two Kindles, copy `apps/template-wifi` instead, and give the app its own `LINK_GAME`, `LINK_PORT` and `SAVE_DIR`. Ports in use: 2135 Broadside, 2136 the template.

Change the `#include` in `test/play.c` to match, then `./test.sh minesweeper`. Work on a branch such as `minesweeper/first-version` and merge it when it works.

## Releasing one

1. Merge the app, tag that commit `<app>-v<version>` and push the tag.
2. Put the program and its `LICENSES.txt` in a GitHub release for the tag.
3. In a later commit, set the version, commit, addresses and SHA-256 hashes in `catalog/<app>/manifest`, and list a new app in `catalog/index`. Push that last, once the files can be downloaded.

## License

MIT. Each app's `LICENSES.txt` has the notices for the code built into it. These apps are written with Claude.
