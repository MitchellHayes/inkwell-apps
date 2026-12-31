# Broadside

Sink the other fleet, on two Kindles over Wi-Fi or against the Kindle. See the [screenshots and instructions](https://github.com/MitchellHayes/inkwell-apps/tree/9d1973b4105899baacf6e11f9ff2ba845f290bde/apps/broadside).

It's tested on a computer, but not yet on a Kindle.

## Build and provenance

- Source: [MitchellHayes/inkwell-apps@9d1973b](https://github.com/MitchellHayes/inkwell-apps/tree/9d1973b4105899baacf6e11f9ff2ba845f290bde), MIT licensed.
- It compiles against unmodified Inkwell headers and stb_truetype at 7a5adec5e076bedd1cb4b16a011cd8d01ca54109. No patches.
- Toolchain: Zig 0.16.0. The result is one static ARM hard-float program.

```sh
git clone https://github.com/MitchellHayes/inkwell-apps
cd inkwell-apps
git checkout 9d1973b4105899baacf6e11f9ff2ba845f290bde
pip install ziglang==0.16.0
./build.sh broadside
./test.sh broadside   # Linux only
```

| File | SHA-256 |
|---|---|
| `broadside` | `e057c0409fb8ccd7266dc318eb82a7364942508a86db0c88ff45e7d55c295d62` |
| `LICENSES.txt` | `fa6a705ed2e37ab3417f51700cb801c72f5949c087ebd574da1a54eb5a801ee0` |

Removing the app keeps the saved games in `/mnt/us/broadside`.
