# Free Books

Browse, search and download Project Gutenberg's books. The catalog is kept on the Kindle, so only downloads need Wi-Fi. See the [screenshots and instructions](https://github.com/MitchellHayes/inkwell-apps/tree/db7e205ba051cfd61382960a629a983437eaebd2/apps/free-books). Not affiliated with Project Gutenberg.

## Build and provenance

- Source: [MitchellHayes/inkwell-apps@db7e205](https://github.com/MitchellHayes/inkwell-apps/tree/db7e205ba051cfd61382960a629a983437eaebd2), MIT licensed.
- It compiles against unmodified Inkwell headers and stb_truetype at 7a5adec5e076bedd1cb4b16a011cd8d01ca54109. No patches.
- Toolchain: Zig 0.16.0. The result is one static ARM hard-float program.

```sh
git clone https://github.com/MitchellHayes/inkwell-apps
cd inkwell-apps
git checkout db7e205ba051cfd61382960a629a983437eaebd2
pip install ziglang==0.16.0
./build.sh free-books
./test.sh free-books   # Linux only
```

| File | SHA-256 |
|---|---|
| `freebooks` | `c9b34aca42854b5dcecffb6088c2387aae30dff355a6f2e398d1435869f2733c` |
| `LICENSES.txt` | `60d129953c83da891ef475c944075a943e6d434403344a8c64a115af2aaa20d9` |

Removing the app keeps `/mnt/us/free-books` and every downloaded book.

## Tests

On a computer:

- The catalog engine and the whole app on a pretend screen, with a small part of Project Gutenberg's catalog and 4,000 random taps.
- Inkwell's `inkwell-apps` installed this entry, updated it from 0.5.1 and removed it in a scratch root. The app's folder and downloaded books survived.

The PW3 and the common edition are untested, and the manifest leaves them out.
