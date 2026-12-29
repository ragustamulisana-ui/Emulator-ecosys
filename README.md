# MyRom Engine (Android Native C++20 + Kotlin)

Base Runtime Engine ARM64 (`minSdk 26` / Android 8.0+, `targetSdk 34`) untuk menjalankan paket game eksternal `.myrom` (`MYROM1`) maupun folder mentah **Dev Mode**, dioptimalkan untuk perangkat entry-level **Helio P35 / PowerVR GE8320**.

---

## Arsitektur & Integrasi Vendor

- **Package Runtime**: `com.vendor.myapp`
- **Single Bridge**: `app/src/main/java/com/vendor/myapp/EngineBridge.kt`
- **Isolated Player**: `app/src/main/java/com/vendor/myapp/GamePlayerActivity.kt`

Aplikasi Launcher/Store/File Picker vendor Anda cukup meluncurkan:

```kotlin
val intent = GamePlayerActivity.createIntent(
    context = this,
    romPath = "/path/to/game.myrom", // atau path folder Dev Mode
    isDevMode = false
)
startActivity(intent)
```

---

## Strategi Build GitHub Actions (Manual & Cepat)

Semua workflow diset **`workflow_dispatch` (manual)** agar tidak otomatis memakan menit CI di setiap push.

### Langkah 1 — Build Library Berat Sekali Saja
Jalankan manual workflow **`1 - Build Heavy Native Deps (Run Once)`** di tab **Actions** GitHub:
- Mengunduh `cgltf.h`, `miniaudio.h`, `stb_image.h`, `lz4.h`, `lz4.c`.
- Cross-compile **LuaJIT 2.1 GC64** (`libluajit.a`, `BUILDMODE=static`, API 26 `arm64-v8a`).
- Mengunggah bundle `native-deps-arm64-v8a.tar.gz` ke **GitHub Releases** (default tag: `deps-v1`).

> Cukup jalankan ulang Langkah 1 jika Anda ingin meng-update versi LuaJIT atau library pihak ketiga.

### Langkah 2 — Build APK Cepat (Sehari-hari)
Jalankan manual workflow **`2 - Build Fast Base Engine APK (Manual)`**:
- Memakai `actions/cache@v4` untuk Gradle.
- Mengunduh `native-deps-arm64-v8a.tar.gz` dari Release `deps-v1` dalam hitungan detik (tanpa compile ulang LuaJIT).
- Menjalankan `./gradlew assembleDebug -PenableNativeBuild=true` (atau `release`).
- Memverifikasi `lib/arm64-v8a/libmyengine.so` sudah masuk ke dalam APK, lalu mengunggah artifact APK.

---

## Dokumentasi Terkait

- [`ROM_BUILD.md`](ROM_BUILD.md) — Format biner `MYROM1`, Dev Mode, `rom.json`, script packer Python, dan API LuaJIT 2.1 + FFI.
- [`app/src/main/cpp/THIRD_PARTY_SETUP.md`](app/src/main/cpp/THIRD_PARTY_SETUP.md) — Struktur folder `third_party/` untuk build lokal/CI manual.
