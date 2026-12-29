# Third-Party Native Dependencies Setup (CI/CD)

To compile `libmyengine.so` for `arm64-v8a` (`minSdk 26`, Android 8.0+), place the
following upstream libraries under `app/src/main/cpp/third_party/`:

```
app/src/main/cpp/third_party/
├── luajit/
│   ├── include/          # lua.h, luajit.h, lauxlib.h, lualib.h, luaconf.h
│   └── arm64-v8a/
│       └── libluajit.a   # LuaJIT 2.1 GC64 static library for aarch64-linux-android26
├── cgltf/
│   └── cgltf.h           # https://github.com/jkuhlmann/cgltf
├── miniaudio/
│   └── miniaudio.h       # https://github.com/mackron/miniaudio
├── stb/
│   └── stb_image.h       # https://github.com/nothings/stb
└── lz4/
    ├── lz4.h             # https://github.com/lz4/lz4
    └── lz4.c
```

## Building LuaJIT 2.1 for Android `arm64-v8a`

```bash
export NDK=/path/to/android-ndk-r26d
export TOOLCHAIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
export API=26

git clone https://github.com/LuaJIT/LuaJIT.git && cd LuaJIT
make -j$(nproc) \
  HOST_CC="gcc -m64" \
  CROSS=$TOOLCHAIN/aarch64-linux-android- \
  STATIC_CC=$TOOLCHAIN/aarch64-linux-android${API}-clang \
  DYNAMIC_CC="$TOOLCHAIN/aarch64-linux-android${API}-clang -fPIC" \
  TARGET_LD=$TOOLCHAIN/aarch64-linux-android${API}-clang \
  TARGET_AR="$TOOLCHAIN/llvm-ar rcus" \
  TARGET_STRIP=$TOOLCHAIN/llvm-strip \
  TARGET_FLAGS="-DLUAJIT_ENABLE_GC64" \
  amalg

mkdir -p ../app/src/main/cpp/third_party/luajit/arm64-v8a
mkdir -p ../app/src/main/cpp/third_party/luajit/include
cp src/libluajit.a ../app/src/main/cpp/third_party/luajit/arm64-v8a/
cp src/{lua.h,luajit.h,lauxlib.h,lualib.h,luaconf.h} ../app/src/main/cpp/third_party/luajit/include/
```

## Triggering Native Build in Gradle

```bash
./gradlew assembleDebug -PenableNativeBuild=true
```

When `libluajit.a`, NDK, and CMake 3.22.1 are installed, `app/build.gradle.kts`
automatically enables `externalNativeBuild` for `libmyengine.so`.
Note: In `third_party/luajit`, compile with `-DLUAJIT_ENABLE_GC64` and keep
`-Wl,--export-dynamic` enabled in `CMakeLists.txt` so LuaJIT FFI `ffi.C` calls
can access exported engine fast-path functions (such as `myengine_submit_instances`).
