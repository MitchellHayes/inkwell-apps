# Broadside

Sink the other fleet, on two Kindles over Wi-Fi or against the Kindle. See the [screenshots and instructions](https://github.com/MitchellHayes/inkwell-apps/tree/fe0002ae0817cd8e7f0c5e82ad594c39f9ba8d3a/apps/broadside).

## Build and provenance

- Source: [MitchellHayes/inkwell-apps@fe0002a](https://github.com/MitchellHayes/inkwell-apps/tree/fe0002ae0817cd8e7f0c5e82ad594c39f9ba8d3a), MIT licensed.
- It compiles against unmodified Inkwell headers and stb_truetype at 7a5adec5e076bedd1cb4b16a011cd8d01ca54109. No patches.
- Toolchain: Zig 0.16.0. The result is one static ARM hard-float program.

```sh
git clone https://github.com/MitchellHayes/inkwell-apps
cd inkwell-apps
git checkout fe0002ae0817cd8e7f0c5e82ad594c39f9ba8d3a
pip install ziglang==0.16.0
./build.sh broadside
./test.sh broadside   # Linux only
```

| File | SHA-256 |
|---|---|
| `broadside` | `e057c0409fb8ccd7266dc318eb82a7364942508a86db0c88ff45e7d55c295d62` |
| `LICENSES.txt` | `fa6a705ed2e37ab3417f51700cb801c72f5949c087ebd574da1a54eb5a801ee0` |

Removing the app keeps the saved games in `/mnt/us/broadside`.

## Tests

On two Paperwhite 4s over Wi-Fi, one on firmware 5.18.1 with Inkwell 1.9.0 PW4 edition:

- Joining picked up the host by name, and a whole match played without ghosting.
- Either Kindle slept mid-game and rejoined after waking. A shot fired at a sleeping one landed when it woke.
- Quitting mid-game, then Continue.
- After leaving the app, the firewall rule for port 2135 was gone.

On a computer:

- Two copies played 15 matches of 10 rounds over real sockets, with links cut and apps restarted at random. Both sides agreed on every shot.
- 4,000 games of the Kindle's own player, and 60 rounds played by random taps on a pretend screen, with damaged save files.
- Inkwell's `inkwell-apps` installed, updated and removed this entry in a scratch root. Saved games survived.

The PW3 and the common edition are untested, and the manifest leaves them out.
