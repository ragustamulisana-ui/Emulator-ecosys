# Third-Party Libraries (Provided at CI/CD Build Time)

Place upstream headers and static archives here before running:
`./gradlew assembleDebug -PenableNativeBuild=true`

- `luajit/include/{lua.h,luajit.h,lauxlib.h,lualib.h,luaconf.h}`
- `luajit/arm64-v8a/libluajit.a`
- `cgltf/cgltf.h`
- `miniaudio/miniaudio.h`
- `stb/stb_image.h`
- `lz4/lz4.h` and `lz4/lz4.c`

See `../THIRD_PARTY_SETUP.md` for exact cross-compile flags (`-DLUAJIT_ENABLE_GC64`).
