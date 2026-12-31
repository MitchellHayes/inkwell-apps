# Free Books

Browse, search and download Project Gutenberg's books. The catalog is kept on the Kindle, so only downloads need Wi-Fi. See the [screenshots and instructions](https://github.com/MitchellHayes/inkwell-apps/tree/6ba1d033782201589ab190a291ce0fbae62a7fb9/apps/free-books). Not affiliated with Project Gutenberg.

## Build and provenance

- Source: [MitchellHayes/inkwell-apps@6ba1d03](https://github.com/MitchellHayes/inkwell-apps/tree/6ba1d033782201589ab190a291ce0fbae62a7fb9), MIT licensed.
- It compiles against unmodified Inkwell headers and stb_truetype at 7a5adec5e076bedd1cb4b16a011cd8d01ca54109. No patches.
- Toolchain: Zig 0.16.0. The result is one static ARM hard-float program.

```sh
git clone https://github.com/MitchellHayes/inkwell-apps
cd inkwell-apps
git checkout 6ba1d033782201589ab190a291ce0fbae62a7fb9
pip install ziglang==0.16.0
./build.sh free-books
./test.sh free-books   # Linux only
```

| File | SHA-256 |
|---|---|
| `freebooks` | `8699a3340e3652386e83a59e1e68d62500d114070ca20a50181226e68fe3787d` |
| `LICENSES.txt` | `60d129953c83da891ef475c944075a943e6d434403344a8c64a115af2aaa20d9` |

Removing the app keeps `/mnt/us/free-books` and every downloaded book.
