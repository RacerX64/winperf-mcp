# yyjson (vendored)

- Upstream: https://github.com/ibireme/yyjson
- Version: 0.13.0 (tag `0.13.0`, commit `6447536015f3d600f3d65323b10976103b337ca7`)
- Licence: MIT (`LICENSE` in this folder)
- Files: `yyjson.c`, `yyjson.h`, copied unmodified from `src/`.

Compiled as its own static library at warning level 3 without `/WX`, and included as a
system header so its inline functions do not trip our `/W4 /WX` (see `CMakeLists.txt`).

To update: replace both files from a new tag, update the version and commit here, rebuild,
run all presets.
