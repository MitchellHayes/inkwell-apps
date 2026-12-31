# Sudoku for Inkwell

Number puzzles for [Inkwell](https://github.com/pragyaangaur/inkwell), the Linux system for jailbroken Kindle Paperwhites. Every puzzle is made on the Kindle, so it works offline and never runs out.

| | | |
|---|---|---|
| ![The level page](docs/new-game.png) | ![A game with notes](docs/playing.png) | ![Check marks a mistake](docs/check.png) |

## Playing

Tap a square, then a digit. Clues are printed and your digits are handwritten, so you can tell them apart without colour.

- **Highlighting.** Tap a digit on the board to shade every other one like it, and mark it in your notes.
- **Notes** switches the digit keys to small pencil marks. Placing a digit rubs out that note in its row, column and box.
- **Check** strikes out wrong digits. Nothing is marked until you ask.
- **Undo** takes back up to 256 changes. It starts over when you leave the app.
- **Erase** clears a square. So does tapping the same digit again.

The game is saved after every move. The power button puts the Kindle to sleep and wakes it on the same page.

## Levels

A level is the hardest step you need to finish the puzzle, not the number of clues. No puzzle needs guessing.

| Level | What it takes |
|---|---|
| Easy | A digit with one place left in a box, row or column |
| Medium | Also squares with one digit left |
| Hard | Also locked candidates and pairs |
| Expert | Also triples, X-wings and Y-wings |

## Installing

It needs a Paperwhite 4 with Inkwell 1.9.0. In Inkwell's Terminal, or over SSH:

```sh
inkwell-apps catalogs add https://raw.githubusercontent.com/MitchellHayes/inkwell-sudoku/main/catalog
inkwell-apps show sudoku
inkwell-apps install sudoku --yes --unreviewed
```

`inkwell-apps remove sudoku` takes it off again. Your game stays in the `sudoku` folder on the Kindle's drive.

## Building

You need git and Zig 0.16.0 (`pip install ziglang==0.16.0`).

```sh
./build.sh   # makes out/sudoku
./test.sh    # Linux only
```

`build.sh` fetches Inkwell's UI headers at a fixed commit and prints the SHA-256, which matches the release. The tests check that puzzles have one solution and the right level. Then they play the app with thousands of random taps on a pretend e-ink screen that ghosts where the real one does.

- `src/engine.h` makes, solves and grades puzzles. It has no dependencies.
- `src/sudoku.c` is the app, on Inkwell's `ui.h`.

## Licence

MIT. `LICENSES.txt` has the notices for the code built into the program. This app was written with Claude, and tested on a Kindle by a person.
