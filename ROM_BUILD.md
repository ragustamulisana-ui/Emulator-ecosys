# Panduan Build ROM (`MYROM1` & Dev Mode)

Dokumen ini menjelaskan spesifikasi target hardware, format biner arsip `.myrom` (`MYROM1`), struktur folder **Dev Mode**, konfigurasi `rom.json`, aturan cover/logo launcher, serta API LuaJIT 2.1 + FFI yang tersedia di **MyRom Engine**.

---

## 0. Target Hardware & Optimasi Runtime (Profil Perangkat Utama)

Engine dan pedoman ROM ini dikalibrasi khusus agar berjalan mulus 60 FPS di perangkat target berikut:

| Komponen | Spesifikasi Target | Implikasi Build ROM & Engine |
|---|---|---|
| **CPU & ABI** | 64-bit **ARMv8-A**, 8 Core (`400 – 2301 MHz`), **ASIMD / NEON** | APK hanya mengemas **`arm64-v8a`**; gunakan LuaJIT FFI buffer untuk batch/instancing |
| **GPU** | **PowerVR Rogue GE8320** (Imagination Technologies, arsitektur *Tile-Based Deferred Rendering*) | Hindari *overdraw* berat & banyak pass full-screen; aktifkan `gfx.set_frustum_culling(true)` |
| **Driver GL** | **OpenGL ES 3.2** (`build 1.9@4971894`) | Shader memakai `#version 300 es`; prioritaskan `precision mediump float;` di fragment shader |
| **Layar** | **720 × 1520** IPS LCD @ **60 Hz** | Resolusi internal default **`960×540`** (atau **`854×480`** untuk adegan 3D berat) |
| **Tekstur GPU** | **ASTC LDR** (`GL_KHR_texture_compression_astc_ldr`), **ETC2 / ETC1**, PVRTC/PVRTC2 | Gunakan `.ktx` terkompresi **ETC2** atau **ASTC LDR** + mipmap daripada PNG berukuran raksasa |
| **Ekstensi Kunci** | `GL_OES_depth24`, `GL_OES_depth_texture`, `GL_EXT_discard_framebuffer`, `GL_IMG_multisampled_render_to_texture`, `GL_OES_get_program_binary`, `GL_EXT_texture_filter_anisotropic` | Shadow map pakai ukuran hemat **`512×512`** (`gfx.enable_shadows(true, 512, 28.0)`) |

---

## 1. Struktur Folder Proyek (Dev Mode)

Saat pengembangan, Anda **tidak perlu** mem-pack file ke `.myrom`. Muat folder proyek mentah lewat menu **⋮ → Mode Dev → Muat Folder** (atau `EXTRA_ROM_PATH` + `EXTRA_IS_DEV_MODE = true`):

```text
my_game/
├── rom.json          # Manifest judul, cover, resolusi internal, post-process, & virtual gamepad
├── cover.png         # Cover / logo ROM untuk kartu launcher (opsional: .png / .jpg / .webp)
├── main.lua          # Entry point LuaJIT 2.1 (on_init, on_update, on_draw, on_draw_glow)
├── scripts/          # Modul tambahan via require("scripts.player")
├── models/           # File .glb / .gltf (dibaca lewat cgltf.h)
├── textures/         # File .ktx (ETC2 / ASTC LDR) atau .png / .jpg (stb_image.h)
├── audio/            # File .ogg / .wav (BGM disimpan tanpa kompresi untuk streaming offset)
└── shaders/          # Optional custom vertex/fragment GLES 3.00 shader
```

---

## 2. Konfigurasi `rom.json`

```json
{
  "rom_id": "grassfield_demo",
  "title": "Instanced Grass Demo",
  "cover": "cover.png",
  "entry": "main.lua",
  "internal_width": 960,
  "internal_height": 540,
  "target_fps": 60,
  "enable_bloom": true,
  "enable_cas": true,
  "cas_sharpness": 0.55,
  "lut": "textures/lut_warm.png",
  "controls": {
    "show_dpad": false,
    "show_analog_stick": true,
    "show_right_stick": true,
    "right_stick_mode": "trackpad",
    "right_stick_x": 0.72,
    "right_stick_y": 0.72,
    "right_stick_size": 116,
    "show_face_buttons": true,
    "show_start_select": true,
    "auto_hide_on_gamepad": true,
    "opacity": 0.80,
    "labels": {
      "A": "JUMP",
      "B": "DASH",
      "X": "GLOW",
      "Y": "SAVE"
    },
    "layout": {
      "left_stick": { "x": 0.14, "y": 0.76, "size": 124, "visible": true },
      "A": { "x": 0.86, "y": 0.82, "size": 58, "label": "JUMP", "visible": true },
      "START": { "x": 0.56, "y": 0.90, "size": 76, "visible": true }
    },
    "custom_buttons": [
      { "id": "FIRE", "label": "FIRE", "x": 0.84, "y": 0.56, "size": 58, "color": "#F43F5E", "mask": 256 },
      { "id": "SKILL", "label": "ULT", "x": 0.72, "y": 0.72, "size": 52, "color": "#38BDF8", "mask": 512 }
    ]
  },
  "overlay": {
    "show_stats": true,
    "stats_corner": "top_left",
    "safe_area_padding": true
  }
}
```

> **Tip Performa (PowerVR GE8320 / 720p @ 60 Hz):** gunakan `internal_width: 960, internal_height: 540` (atau `854x480` untuk game 3D berat). Light FBO otomatis memakai 1/4 resolusi internal, lalu Screen Pass melakukan upscale + CAS ringan + Color LUT.

### Cover & Logo ROM di Launcher
Launcher membaca gambar cover/logo langsung dari folder Dev atau dari TOC file `.myrom` tanpa memuat seluruh arsip ke RAM:
1. **Via `rom.json`:** isi `"cover": "cover.png"` (juga mendukung key `"icon"` atau `"logo"`, mis. `"textures/cover.png"`).
2. **Deteksi Otomatis (tanpa menulis di `rom.json`):** jika field tidak diisi, launcher otomatis mencari file `cover.png`, `cover.jpg`, `cover.webp`, `icon.png`, `icon.jpg`, `logo.png` (di root arsip, `assets/`, atau `textures/`, *case-insensitive*).
3. **Syarat Arsip `.myrom`:** simpan file gambar cover/ikon dengan **`compression = 0` (`RAW`)** dan ukuran **`≤ 4 MB`** (disarankan `480×300` rasio `16:10` agar tampil tajam & ringan). File `rom.json` juga wajib `RAW` agar terbaca instan saat impor.

---

## 3. Spesifikasi Biner `MYROM1` (Little-Endian)

Format ini dibaca langsung dari disk memakai `pread()` / `mmap()` tanpa memuat seluruh file ke RAM (`app/src/main/cpp/core/myrom_vfs.cpp` & `MyRomInspector.kt`).

### Header — Tepat `64` Byte
| Offset | Ukuran | Tipe | Keterangan |
|-------:|-------:|------|------------|
| 0 | 6 | `char[6]` | Magic signature `"MYROM1"` |
| 6 | 2 | `uint16` | Versi format (`1`) |
| 8 | 4 | `uint32` | Flags (`bit0 = 1` little-endian) |
| 12 | 4 | `uint32` | `entry_count` (jumlah aset) |
| 16 | 8 | `uint64` | `toc_offset` (umumnya `64`) |
| 24 | 8 | `uint64` | `toc_size` (byte) |
| 32 | 8 | `uint64` | `data_offset` (awal payload aset) |
| 40 | 8 | `uint64` | `rom_size` (total ukuran file `.myrom`) |
| 48 | 4 | `uint32` | `rom_id_crc32` |
| 52 | 4 | `uint32` | `header_crc32` (CRC32 byte `0..51`) |
| 56 | 8 | `uint8[8]` | Reserved (`0`) |

### TOC Entry (`36 + path_len` Byte per Aset)
| Field | Tipe | Keterangan |
|-------|------|------------|
| `hash64` | `uint64` | FNV-1a 64-bit dari path relatif ternormalisasi (`/`) |
| `offset` | `uint64` | Offset absolut payload dari awal file `.myrom` |
| `compressed_size` | `uint64` | Ukuran byte tersimpan di disk |
| `raw_size` | `uint64` | Ukuran asli setelah dekompresi |
| `compression` | `uint8` | `0 = RAW`, `1 = LZ4 block` |
| `asset_type` | `uint8` | `1=LUA`, `2=JSON`, `3=GLB`, `4=KTX`, `5=IMG`, `6=AUDIO`, `7=SHDR` |
| `path_len` | `uint16` | Panjang string UTF-8 `path` |
| `path` | `uint8[path_len]` | Path relatif, mis. `"models/blade.glb"` |

> **Wajib untuk BGM streaming:** simpan file audio BGM (`.ogg`/`.wav`) dengan `compression = 0` (`RAW`) agar `miniaudio` bisa streaming langsung dari `fd + offset` lewat `pread()`.

---

## 4. Contoh Script Packer Python (`pack_myrom.py`)

```python
import os, struct, sys, zlib
from pathlib import Path

def fnv1a64(s: str) -> int:
    h = 0xcbf29ce484222325
    for b in s.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001b3) & 0xffffffffffffffff
    return h

def asset_type(rel: str) -> int:
    ext = Path(rel).suffix.lower()
    return {
        ".lua": 1, ".json": 2, ".glb": 3, ".gltf": 3,
        ".ktx": 4, ".png": 5, ".jpg": 5, ".jpeg": 5,
        ".ogg": 6, ".wav": 6, ".mp3": 6,
        ".vert": 7, ".frag": 7, ".glsl": 7,
    }.get(ext, 0)

def pack(src_dir: str, out_file: str, rom_id: str):
    src = Path(src_dir)
    files = sorted([p for p in src.rglob("*") if p.is_file()])
    entries, payloads = [], []
    toc_size = 0
    for f in files:
        rel = f.relative_to(src).as_posix()
        data = f.read_bytes()
        entries.append((rel, data))
        payloads.append(data)
        toc_size += 36 + len(rel.encode("utf-8"))

    data_offset = 64 + toc_size
    cur = data_offset
    toc = bytearray()
    for rel, data in entries:
        pb = rel.encode("utf-8")
        toc += struct.pack("<QQQQBBH", fnv1a64(rel), cur, len(data), len(data), 0, asset_type(rel), len(pb))
        toc += pb
        cur += len(data)

    hdr52 = struct.pack("<6sHIIQQQQI", b"MYROM1", 1, 1, len(entries), 64, len(toc), data_offset, cur, zlib.crc32(rom_id.encode()) & 0xffffffff)
    hdr_crc = zlib.crc32(hdr52) & 0xffffffff
    header = hdr52 + struct.pack("<I8s", hdr_crc, b"\x00" * 8)

    with open(out_file, "wb") as out:
        out.write(header)
        out.write(toc)
        for d in payloads:
            out.write(d)
    print(f"Packed {len(entries)} assets -> {out_file} ({cur} bytes)")

if __name__ == "__main__":
    pack(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else Path(sys.argv[1]).name)
```

---

## 5. Referensi Cepat API LuaJIT 2.1 + FFI

### Lifecycle Hook di `main.lua`
- `on_init()` — dipanggil sekali saat surface EGL siap atau tombol Reload Dev Mode ditekan.
- `on_update(dt)` — update logika & buffer instance setiap frame.
- `on_draw_shadow()` — *(opsional)* render caster bayangan kustom jika `gfx.enable_shadows(true)` aktif. Jika fungsi ini tidak didefinisikan di `main.lua`, engine otomatis me-replay semua mesh dari `on_draw()`.
- `on_draw()` — **Pass 1** (Main FBO resolusi internal).
- `on_draw_glow()` — **Pass 2** (Light FBO 1/4 resolusi, additive blending).
- `on_pause()` / `on_resume()` — dipanggil saat aplikasi masuk background / kembali aktif.
- `on_resize(w, h)` — dipanggil saat ukuran surface layar berubah.
- `on_key(keycode, down)` — event tombol fisik Android (`keycode` integer, `down` boolean).

### Modul Built-in (Signature Persis Sesuai C++ Binding)

#### 1. `gfx` — Kamera, Shader, Tekstur, Mesh Instancing, Sprite & Teks

- **`gfx.set_view_proj_3d(...)`** — mendukung **3 overload**:
  1. `gfx.set_view_proj_3d(vp_mat4)` — 1 tabel Lua isi **16 float** (`1..16`, *column-major*, `proj * view`).
  2. `gfx.set_view_proj_3d(view_mat4, proj_mat4)` — 2 tabel Lua isi **16 float** masing-masing (engine otomatis mengalikan `proj * view`).
  3. `gfx.set_view_proj_3d(cx, cy, cz, tx, ty, tz, fov_deg [, near, far, aspect])` — kamera *lookAt + perspective* langsung dari angka (`near` default `0.1`, `far` default `250.0`, `aspect` default `internal_w / internal_h`).
- **`gfx.load_texture(path [, linear=true]) -> tex_id | (nil, err)`**
  - Mendukung `.ktx` (ETC2 RGB8 `0x9274` / RGBA8 `0x9278` + mipmap, auto-detect magic byte) maupun `.png` / `.jpg` (`stb_image.h`).
- **`gfx.destroy_texture(tex_id)`** — membebaskan tekstur GPU dari VRAM.
- **`gfx.draw_sprite(tex_id, x, y, w, h [, r=1, g=1, b=1, a=1])`**
  - Koordinat layar dalam resolusi internal `rom.json` (default `960x540`, origin kiri-atas). `tex_id = 0` menggambar quad putih solid. Render 2D otomatis menonaktifkan depth test & face culling sehingga tampil bersih di atas adegan 3D.
- **`gfx.load_font(ttf_path [, pixel_height=24.0]) -> font_id | (nil, err)`**
  - Memuat font `.ttf` ke atlas bitmap. Jika `font_id = 0` dipakai pada `draw_text` / `measure_text`, engine otomatis memakai **font ASCII 5x7 built-in fallback**.
- **`gfx.draw_text(font_id, text, x, y [, scale=1, r=1, g=1, b=1, a=1])`**
- **`gfx.measure_text(font_id, text [, scale=1]) -> width_px`**
- **`gfx.create_instanced_mesh(glb_path [, max_instances=1024]) -> mesh_id | (nil, err)`**
  - Otomatis membaca vertex attribute `POSITION`, `NORMAL`, `TEXCOORD_0`, dan **`COLOR_0`** (`vec3`/`vec4`, fallback putih jika tidak ada).
- **`gfx.destroy_mesh(mesh_id)`** — membebaskan VAO/VBO/EBO GPU.
- **`gfx.set_mesh_material(mesh_id, double_sided [, alpha_cutout=0.0])`** — atur backface culling & alpha test (`discard` bila `alpha < alpha_cutout`, cocok untuk daun/rumput).
- **`gfx.update_instance_buffer(mesh_id, ptr_or_table, instance_count [, float_count]) -> boolean`**
  - Perhatikan urutan argumen: **`instance_count` di argumen ke-3**, `float_count` opsional di argumen ke-4 (default `instance_count * 20`).
  - Layout per instance = **20 float (80 byte)**: `16 float` matriks `mat4 model` (*column-major*) + `4 float` tint `RGBA`.
- **`gfx.draw_instanced(mesh_id [, tex_id=0, shader_id=0, count=0])`**
  - Jika `count = 0`, memakai `instance_count` terakhir dari `update_instance_buffer`.
- **`gfx.draw_mesh(mesh_id, model_mat4 [, tex_id=0, shader_id=0, r=1, g=1, b=1, a=1])`**
  - Menggambar 1 mesh menggunakan matriks `model_mat4` (tabel 16 float *column-major*, indeks `1..16`).
- **`gfx.draw_billboard(tex_id, wx, wy, wz, w, h [, r=1, g=1, b=1, a=1])`**
  - Menggambar quad 3D yang selalu menghadap kamera (partikel, nama NPC, penanda quest).
- **`gfx.set_fog(r, g, b, start_dist, end_dist)`**
  - Fog linear (nonaktif bila `end_dist <= start_dist`).
- **`gfx.set_light_dir(x, y, z)`** — mengatur arah matahari global (`uLightDir`, otomatis dinormalisasi).
- **`gfx.set_sky_gradient(top_r, top_g, top_b, horizon_r, horizon_g, horizon_b [, bot_r, bot_g, bot_b])`** & **`gfx.clear_sky_gradient()`** — menggambar latar langit gradien 3-warna sebelum objek 3D.
- **`gfx.enable_shadows(enabled [, map_size=512, extent=28.0]) -> bool`** — mengaktifkan *directional sun shadow map* (default `512x512` ramah PowerVR GE8320, PCF 4-tap halus). Otomatis me-replay mesh dari `on_draw()`, atau gunakan hook `on_draw_shadow()`.
- **`gfx.set_shadow_focus(x, y, z [, extent])`** — memusatkan area ortho shadow map mengikuti posisi pemain/kamera.
- **`gfx.set_frustum_culling(enabled)`** — melewati objek `gfx.draw_mesh()` yang seluruh *bounding sphere*-nya di luar kamera (*off-screen*).
- **`gfx.load_model_parts(glb_path [, max_instances=1]) -> parts_table | (nil, err)`** — memuat setiap *primitive* & material secara terpisah dari 1 `.glb`. Tiap elemen tabel berisi `{ mesh_id, tex_id, name, double_sided, alpha_cutout, color = {r,g,b,a} }` (sudah termasuk tekstur `baseColor` tertanam bila ada).
- **`gfx.create_shader(vs_src, fs_src) -> shader_id | (nil, err)`**
- **`gfx.set_uniform_1f(shader_id, name, value)`**
- **`gfx.set_uniform_4f(shader_id, name, x, y, z, w)`**
  - Urutan argumen **selalu diawali `shader_id`**, lalu nama uniform `string`, lalu nilainya.
- **`gfx.create_fbo(width, height [, with_depth=true]) -> fbo_id`**
- **`gfx.bind_fbo(fbo_id)`** — `fbo_id = 0` kembali ke Main FBO.
- **`gfx.set_lut(tex_id) -> boolean`** — 2D strip Color LUT `256x16` (`tex_id = 0` untuk menonaktifkan).

#### Kontrak GLSL `#version 300 es` untuk `gfx.create_shader(vs, fs)`
Vertex attribute yang di-bind VAO engine (`draw_instanced` maupun `draw_mesh`):
```glsl
// Per-vertex
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 8) in vec4 aColor;  // COLOR_0 vertex color (default 1,1,1,1)

// Per-instance (divisor = 1, stride = 20 float / 80 byte)
layout(location = 3) in vec4 iRow0;   // kolom 0 dari mat4 model
layout(location = 4) in vec4 iRow1;   // kolom 1 dari mat4 model
layout(location = 5) in vec4 iRow2;   // kolom 2 dari mat4 model
layout(location = 6) in vec4 iRow3;   // kolom 3 dari mat4 model
layout(location = 7) in vec4 iColor;  // RGBA tint
// mat4 model = mat4(iRow0, iRow1, iRow2, iRow3);
```
Uniform bawaan yang **otomatis di-bind engine** saat `draw_instanced` / `draw_mesh` (bila dideklarasikan di shader):
- `uniform mat4 uViewProj;` (dari `gfx.set_view_proj_3d`)
- `uniform vec3 uLightDir;` (dari `gfx.set_light_dir`, default `(0.35, 0.85, 0.42)`)
- `uniform vec3 uFogColor;` & `uniform vec2 uFogRange;` (dari `gfx.set_fog`)
- `uniform float uAlphaCutout;` (dari `gfx.set_mesh_material`)
- `uniform sampler2D uTex;` (texture unit `0`)

#### 2. `phys` — Helper Kolisi Cepat (2D/3D)
- `phys.aabb_overlap(ax0, ay0, az0, ax1, ay1, az1, bx0, by0, bz0, bx1, by1, bz1) -> bool`
- `phys.sphere_overlap(x1, y1, z1, r1, x2, y2, z2, r2) -> bool`
- `phys.ray_aabb(ox, oy, oz, dx, dy, dz, minx, miny, minz, maxx, maxy, maxz) -> hit [, dist]`

#### 3. `input`, `vfs`, `audio`, `sys`, `net`
- **`input`**:
  - `input.is_button_down(mask) -> bool` (`A=1, B=2, X=4, Y=8, UP=16, DOWN=32, LEFT=64, RIGHT=128, L1=256, R1=512, START=1024, SELECT=2048`)
  - `input.is_button_pressed(mask) -> bool` (*just pressed* pada frame ini)
  - `input.is_button_released(mask) -> bool` (*just released* pada frame ini)
  - `input.get_left_stick() -> lx, ly` (`-1.0 .. 1.0`)
  - `input.get_right_stick() -> rx, ry` (`-1.0 .. 1.0`, dari virtual right stick/trackpad atau stik kanan hardware)
  - `input.get_touch_count() -> integer` (jumlah sentuhan aktif di area layar bebas)
  - `input.get_touch(idx) -> down [, x, y, id]` (`idx = 0..9`, **`x, y` ternormalisasi `0.0 .. 1.0`**, dikalikan `internal_w/h` untuk posisi piksel)
  - `input.get_camera_drag() -> dx, dy` (delta geser 1 jari pada area layar bebas per frame, ternormalisasi `0.0 .. 1.0`)
  - `input.get_pinch_zoom() -> dz` (delta jarak cubit 2 jari pada area layar bebas per frame, ternormalisasi)
- **`vfs`**:
  - `vfs.exists(path) -> bool`
  - `vfs.read_text(path) -> string | (nil, err)`
  - `vfs.read_bytes(path) -> binary_string | (nil, err)`
- **`audio`**:
  - `audio.play_bgm(path [, loop=true, vol=0.8]) -> bool`
  - `audio.crossfade_bgm(path, duration_sec [, loop=true, vol=0.8]) -> bool` — transisi volume halus antara BGM lama dan BGM baru.
  - `audio.stop_bgm()`
  - `audio.pause_bgm()`
  - `audio.resume_bgm()`
  - `audio.set_bgm_volume(vol)` (`0.0 .. 1.0`)
  - `audio.load_sfx(path) -> sfx_id`
  - `audio.play_sfx(sfx_id [, vol=1.0])`
- **`ui`** *(Native Jetpack Compose Overlay — dirender tajam di resolusi asli layar HP)*:
  - `ui.set_hud(tbl)` — tampilkan HUD native (mendukung field standar `energy`, `max_energy`, `hp`, `max_hp`, `gold`, `day`, `season`, `time`, `tool`, `weather`, `location`, serta field tambahan bebas). Aman dipanggil tiap frame (otomatis di-deduplikasi jika isi sama).
  - `ui.clear_hud()` — sembunyikan HUD native.
  - `ui.toast(message [, duration_sec=2.5])` — notifikasi pil mengambang otomatis hilang.
  - `ui.prompt(text_or_nil)` / `ui.clear_prompt()` — chip aksi di atas kontrol bawah, mis. `ui.prompt("[B] Perah Susu Momo")`.
  - `ui.show_dialog({ speaker="Sari", text="Halo!", portrait="textures/sari.png", hint="Tekan A" })` *(atau `ui.show_dialog(speaker, text [, portrait])`)* — kartu dialog RPG dengan foto potret otomatis dimuat dari VFS `.myrom`/Dev.
  - `ui.hide_dialog()` — tutup kartu dialog.
- **`sys`**:
  - `sys.save_json(key, json_str) -> bool`
  - `sys.load_json(key) -> string | nil`
  - `sys.vibrate([ms=30])`
  - `sys.get_fps() -> number`
  - `sys.get_memory_kb() -> integer`
  - `print(...)` — mencetak pesan ke **Engine Console** di layar player (ikon Terminal di bar atas) serta Android Logcat.
- **`net`**:
  - `net.http_get(url, callback) -> req_id` (`callback(status_code, body, err_or_nil)`)
  - `net.http_post(url, body, callback) -> req_id`

### Jalur Cepat Hardware Instancing (LuaJIT FFI)
```lua
local ffi = require("ffi")
ffi.cdef[[
  int  myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t count);
  void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count);
]]
```
Setiap instance berukuran `20 float` (`80 byte`): `16 float` matriks `mat4 model` + `4 float` warna `RGBA tint`.
