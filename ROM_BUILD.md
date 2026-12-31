# Panduan Build ROM (`MYROM1` & Dev Mode) — Engine v1.8.0 (API 8)

Dokumen ini adalah referensi resmi arsitektur runtime, target hardware terverifikasi, format biner `.myrom` (`MYROM1`), konfigurasi `rom.json`, **kepemilikan penuh UI/HUD/Controls oleh ROM**, serta API LuaJIT 2.1 + FFI pada **MyRom Engine v1.8.0 (API Level 8)**.

---

## 0. Profil Hardware Target & Hasil Uji Nyata

Engine dikalibrasi untuk **60 Hz** pada perangkat mid/low-end **ARM64** dan sudah terverifikasi langsung pada perangkat uji nyata:

| Komponen | Spesifikasi / Hasil Terverifikasi | Implikasi Build ROM & Engine |
|---|---|---|
| **CPU & ABI** | 64-bit **ARMv8-A**, 8 Core, **ASIMD / NEON** | APK hanya mengemas **`arm64-v8a`**; gunakan LuaJIT FFI untuk batch instancing cepat |
| **GPU** | **PowerVR Rogue GE8320** (*Tile-Based Deferred Rendering*) | Aktifkan `gfx.set_frustum_culling(true)`, `set_instance_cull_radius`, & `set_lod_chain` |
| **Driver GL** | **OpenGL ES 3.2** (`build 1.9@4971894`) | Shader `#version 300 es`; prioritaskan `precision mediump float;` & hindari `pow(0.0, ...)` |
| **Layar & Resolusi Adaptif** | Layar fisik **`1520×720`** (landscape) → internal adaptif **`1140×540`** | ROM meminta basis `960×540`; engine otomatis menyesuaikan lebar agar **100% fullscreen tanpa letterbox/stretch** |
| **Skinning / Bone Limit** | **`kMaxBones = 48`** (`uBones[48]`) | Menjaga total vertex uniform tetap aman di bawah batas GLES 3.0 (`256 vec4`) |
| **FBO Depth Fallback** | `DEPTH24_STENCIL8` → `DEPTH_COMPONENT24` → `DEPTH_COMPONENT16` | Menjamin shadow map & FBO tetap lengkap di berbagai driver PowerVR/Adreno/Mali |
| **Tekstur GPU** | **ASTC LDR** (`SupportsAstc() == true`), **ETC2 / ETC1**, PNG/JPG | Prioritaskan `.ktx` terkompresi **ASTC LDR** atau **ETC2** + mipmap |
| **Performa Terverifikasi** | **`28–39 FPS`**, RSS **`~154 MB`**, Lua **`~551 KB`**, VRAM FBO **`~5.9 MB`** | Gunakan shadow map **`512×512`** (`gfx.enable_shadows(true, 512, 28.0)`) & preset kualitas `low/balanced/high` |

> **Tentang resolusi internal vs resolusi layar:** Tidak masalah bila `Internal 1140×540` lebih kecil dari layar `1520×720`. Engine merender 3D ke resolusi internal yang hemat GPU namun dengan **rasio aspek persis sama**, lalu melakukan upscale fullscreen (dengan CAS + LUT opsional), sementara **seluruh UI/HUD Compose dirender tajam di resolusi asli `1520×720`**.

---

## 1. Struktur Folder Proyek (Dev Mode)

Saat pengembangan, Anda tidak perlu mem-pack `.myrom` setiap kali mengubah skrip. Muat folder proyek mentah lewat menu **⋮ → Mode Dev → Muat Folder**:

```text
my_game/
├── rom.json          # Manifest judul, cover, resolusi dasar, post-fx, controls & overlay
├── cover.png         # Cover / logo ROM untuk kartu launcher (.png / .jpg / .webp)
├── main.lua          # Entry point LuaJIT 2.1 (on_init, on_update, on_draw, ...)
├── scripts/          # Modul Lua tambahan via require("scripts.player")
├── models/           # File .glb / .gltf (statis & skinned, max 48 tulang)
├── textures/         # File .ktx (ASTC LDR / ETC2) atau .png / .jpg
├── audio/            # File .ogg / .wav (BGM wajib RAW tanpa kompresi untuk streaming)
└── shaders/          # Optional custom vertex/fragment GLES 3.00 shader
```

---

## 2. Konfigurasi `rom.json`

```json
{
  "rom_id": "myrom_tester_v8",
  "title": "MyROM Tester v8",
  "cover": "cover.png",
  "entry": "main.lua",
  "internal_width": 960,
  "internal_height": 540,
  "target_fps": 60,
  "enable_bloom": true,
  "enable_cas": true,
  "cas_sharpness": 0.50,
  "lut": "textures/lut_warm.png",
  "controls": {
    "show_dpad": false,
    "show_analog_stick": true,
    "show_right_stick": false,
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
      "X": "QUAL",
      "Y": "SAVE",
      "SELECT": "CHECK",
      "START": "MENU"
    },
    "layout": {
      "left_stick": { "x": 0.14, "y": 0.76, "size": 124, "visible": true },
      "A": { "x": 0.86, "y": 0.82, "size": 58, "label": "JUMP", "visible": true },
      "START": { "x": 0.56, "y": 0.90, "size": 76, "visible": true }
    },
    "custom_buttons": [
      { "id": "FIRE", "label": "FIRE", "x": 0.84, "y": 0.56, "size": 58, "color": "#FFF43F5E", "mask": 256 }
    ]
  },
  "overlay": {
    "show_stats": true,
    "stats_corner": "top_left",
    "safe_area_padding": true
  }
}
```

### Pilihan `overlay.stats_corner`
- `"top_left"` — pil `ROM · FPS · MB · WxH` di kiri atas.
- `"top_right"` — di kanan atas.
- `"hidden"` — sembunyikan pil statistik host sepenuhnya (dapat diubah kapan saja saat runtime lewat `sys.set_stats_visible(false/true)`).

### Cover & Logo ROM di Launcher
1. **Via `rom.json`:** isi `"cover": "cover.png"` (juga mendukung `"icon"` atau `"logo"`).
2. **Deteksi otomatis:** `cover.png/.jpg/.webp`, `icon.png/.jpg`, `logo.png` (di root, `assets/`, atau `textures/`).
3. **Syarat `.myrom`:** simpan `rom.json` dan gambar cover dengan **`compression = 0` (`RAW`)** dan ukuran cover **`≤ 4 MB`** (disarankan `480×300`, rasio `16:10`).

---

## 3. Spesifikasi Biner `MYROM1` (Little-Endian)

Format dibaca langsung dari disk memakai `pread()` / `mmap()` tanpa memuat seluruh arsip ke RAM (`myrom_vfs.cpp` & `MyRomInspector.kt`).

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

> **Wajib untuk BGM & ambience streaming:** simpan `.ogg`/`.wav` dengan `compression = 0` (`RAW`).

---

## 4. Script Packer Python (`pack_myrom.py`)

```python
import struct, sys, zlib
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

## 5. Kontrol Penuh UI, HUD, & Virtual Gamepad oleh ROM

ROM memiliki **kontrol hampir penuh** atas seluruh antarmuka layar — mulai dari HUD statistik, menu/pengaturan, dialog, toast, prompt, tombol virtual, hingga area sentuh kamera — dan semuanya dirender tajam menggunakan **Jetpack Compose asli** di resolusi layar HP (bukan di resolusi internal 3D).

### Batas Host (Hanya 3 Tombol Pengaman)
Satu-satunya elemen yang selalu dikelola oleh host Android demi keamanan pengguna:
1. Tombol **Kembali / Keluar** (`←`) di kiri atas.
2. Tombol **Engine Console** (`[>_]`) di kanan atas.
3. Tombol **Tampilkan / Sembunyikan Gamepad** di kanan atas.

Selain 3 ikon tersebut, ROM dapat menyembunyikan pil stats (`sys.set_stats_visible(false)` atau `"stats_corner": "hidden"`), menyembunyikan/mengatur seluruh virtual gamepad (`controls.*`), dan menggambar UI/HUD custom sepenuhnya.

### Multi-Touch Terpadu (Compose `pointerInput`)
Analog stick, tombol aksi, UI deklaratif, dan layer kamera layar bebas berjalan di sistem sentuh Compose terpadu sehingga pemain dapat **menahan analog sambil menggeser kamera, mencubit zoom, atau menekan tombol aksi secara bersamaan** tanpa saling memblokir.

### API Declarative UI (`ui.set_screen`, `ui.patch`, `ui.remove`, `ui.clear_all`, `ui.on_event`)
Kedalaman serialisasi JSON pohon UI telah ditingkatkan hingga **`depth = 24`** sehingga menu bersarang kompleks (`modal` → `scroll` → `card` → `row` → `button`) aman tidak terpotong.

**19 tipe node yang didukung:**
- **Layout:** `box`/`container`/`overlay`/`safe_area`, `row`, `column`/`col`, `scroll`, `card`, `modal`, `spacer`, `divider`
- **Display:** `text`, `image`, `progress`, `badge`
- **Interaktif:** `button`, `icon_button`, `toggle`, `slider`, `tab_bar`, `grid_list`, `input_text`

**Aturan & properti penting:**
- **Format warna wajib Android `#AARRGGBB`** (contoh `#F00B1220`, `#FF10B981`) atau `#RRGGBB` — *bukan* `#RRGGBBAA` ala CSS.
- **Margin arah:** mendukung `margin`, `margin_top`, `margin_bottom`, `margin_start` / `margin_left`, `margin_end` / `margin_right`.
- **Ukuran otomatis root:** container root otomatis memakai `fillMaxSize()` bila `width`/`height` tidak ditentukan.
- **Alignment:** `align` (`start`, `center`, `end`, `space_between`, ...), `valign` (`top`, `center`, `bottom`), `width = "fill"`, `width_fraction`.
- **`modal`:** otomatis memiliki `padding(start = 18.dp, top = 56.dp, end = 18.dp, bottom = 10.dp)` agar tidak tertutup bar atas di mode landscape; mendukung `dismissable`, `title`, `bg`, `border_color`, `scrim_alpha`, `radius`, dan memicu event `"close"`.
- **HUD `top_center` / `top_bar`:** pada layar landscape (`>= 600.dp`), `ui.set_hud` secara otomatis disematkan rapi ke dalam satu baris top runtime bar agar tidak bertabrakan dengan scene 3D.

**Contoh menu modal ringkas:**
```lua
ui.on_event(function(id, event, value)
  if id == "menu_modal" and event == "close" then
    menu_open = false
    ui.remove("menu_modal")
  elseif id == "btn_high" and event == "click" then
    gfx.set_quality_preset("high")
  elseif id == "scale_slider" and event == "change" then
    gfx.set_render_scale(tonumber(value) or 1.0)
  end
end)

ui.set_screen("main_menu", {
  type = "modal",
  id = "menu_modal",
  title = "Pengaturan",
  bg = "#F00B1220",
  border_color = "#FF1E293B",
  width_fraction = 0.62,
  dismissable = true,
  children = {
    {
      type = "scroll",
      children = {
        { type = "button", id = "btn_high", text = "HIGH", variant = "primary" },
        { type = "slider", id = "scale_slider", label = "Render Scale", min = 0.5, max = 1.0, value = 1.0 }
      }
    }
  }
})
```

---

## 6. Referensi API LuaJIT 2.1 + FFI (Sesuai `luajit_bridge.cpp` v1.8.0)

### Lifecycle Hook di `main.lua`
- `on_init()` — dipanggil sekali saat EGL siap atau saat Reload Dev Mode.
- `on_update(dt)` — update logika, fisika, input, dan buffer instance tiap frame.
- `on_draw_shadow()` — *(opsional)* render shadow caster kustom; bila tidak ada, engine otomatis me-replay mesh dari `on_draw()`.
- `on_draw()` — **Pass 1** (Main FBO resolusi internal adaptif).
- `on_draw_glow()` — **Pass 2** (Light FBO 1/4 resolusi, additive blending).
- `on_pause()` / `on_resume()` — lifecycle background/foreground Android.
- `on_resize(w, h)` — perubahan ukuran surface layar.
- `on_key(keycode, down)` — event tombol fisik / gamepad hardware.

### Modul `engine` (Capability Discovery)
- `engine.get_version() -> "1.8.0"`
- `engine.get_api_level() -> 8`
- `engine.has(cap_name) -> boolean`
- `engine.get_capabilities() -> table`
  - Daftar capability: `multitouch_isolated`, `gestures_basic`, `controls_runtime`, `ui_hud_flex`, `ui_declarative`, `shader_shadows`, `shader_full_uniforms`, `shadow_params`, `skinned_glb`, `point_lights`, `sun_disc_3d`, `gpu_particles`, `audio_3d`, `post_fx`, `ktx_etc2`, `astc_ktx`, `profiler_memory`, `hot_reload`, `instance_culling`, `lod_chain`, `phys_world`, `screen_to_ray`, `dynamic_render_scale`, `quality_presets`, `vfs_listing`, `multi_slot_save`.

### Modul `gfx`
- **Tekstur & Font:** `load_texture`, `destroy_texture`, `load_font`, `destroy_font`, `draw_sprite`, `draw_text`, `measure_text`, `set_lut`
- **Kamera & Raycast:** `set_view_proj_3d` (3 overload: `vp`, `view+proj`, atau `cx,cy,cz,tx,ty,tz,fov[,near,far,aspect]`), `set_camera_pos`, `screen_to_ray`
- **Mesh, Instancing & LOD:** `create_instanced_mesh`, `destroy_mesh`, `set_mesh_material`, `update_instance_buffer`, `draw_instanced`, `draw_mesh`, `draw_billboard`, `load_model_parts`, `set_frustum_culling`, `set_instance_cull_radius`, `set_lod_chain`, `set_material_state`
- **Animasi Skeletal (maks 48 tulang):** `load_animated_model`, `play_anim`, `set_anim_speed`, `get_anim_names`, `draw_animated_model`, `destroy_animated_model`
- **Pencahayaan, Langit & Shadow:** `set_fog`, `set_light_dir`, `set_sun_color`, `set_ambient_color`, `set_sky_gradient`, `clear_sky_gradient`, `set_sun_disc`, `set_point_lights`, `enable_shadows`, `set_shadow_params`, `set_shadow_focus`
- **Shader & FBO & Post-FX:** `create_shader`, `destroy_shader`, `set_uniform_1f`, `set_uniform_2f`, `set_uniform_3f`, `set_uniform_4f`, `set_uniform_1i`, `set_uniform_mat4`, `set_uniform_texture`, `create_fbo`, `bind_fbo`, `destroy_fbo`, `set_post_fx`
- **Kualitas & Memori:** `set_quality_preset` (`"low"` / `"balanced"` / `"high"`), `set_render_scale` (`0.5 .. 1.0`), `clear_unused_resources`

### Modul `fx` (Partikel 3D Native)
- `create_emitter`, `burst`, `set_emitter_pos`, `set_emitter_active`, `destroy_emitter`

### Modul `audio` (BGM, Ambience & SFX 3D)
- **BGM:** `play_bgm`, `crossfade_bgm`, `stop_bgm`, `pause_bgm`, `resume_bgm`, `set_bgm_volume`
- **Ambience:** `play_ambience`, `crossfade_ambience`, `stop_ambience`
- **SFX & 3D:** `load_sfx`, `play_sfx`, `play_sfx_3d`, `set_sfx_pitch`, `set_listener`
- **Mixer:** `set_channel_volume`, `get_channel_volume`, `stop_all`

### Modul `phys` (Kolisi & Spatial PhysWorld)
- **Statis:** `aabb_overlap`, `sphere_overlap`, `ray_aabb`
- **PhysWorld:** `create_world`, `clear_world`, `add_collider`, `remove_collider`, `move_and_slide`, `raycast`

### Modul `vfs` (Akses Aset `.myrom` / Dev Folder)
- `exists(path)`, `read_text(path)`, `read_bytes(path)`, `list_dir(path)`, `get_file_size(path)`

### Modul `ui` (Overlay & Declarative Compose Tree)
- **Overlay bawaan:** `set_hud`, `clear_hud`, `toast`, `prompt`, `clear_prompt`, `show_dialog`, `hide_dialog`
- **Declarative Tree:** `set_screen`, `patch`, `remove`, `clear_all`, `on_event`

### Modul `input`
- **Tombol:** `is_button_down(mask)`, `is_button_pressed(mask)`, `is_button_released(mask)` (`A=1, B=2, X=4, Y=8, UP=16, DOWN=32, LEFT=64, RIGHT=128, L1=256, R1=512, START=1024, SELECT=2048`)
- **Analog:** `get_left_stick() -> lx, ly`, `get_right_stick() -> rx, ry`
- **Multi-Touch & Gesture:**
  - `get_touch_count() -> integer`
  - `get_touch(idx) -> down, x, y, id, zone` (`zone` = `"free"` atau `"ui"`)
  - `get_camera_drag() -> dx, dy, free_pointer_count`
  - `get_pinch_zoom() -> dz`
  - `get_tap() -> hit, x, y`
  - `get_double_tap() -> hit, x, y`
  - `get_long_press() -> held, x, y`

### Modul `controls` (Kustomisasi Virtual Gamepad Runtime)
- `set_layout`, `set_visible`, `set_label`, `set_opacity`, `add_button`, `remove_button`, `set_touch_area`, `set_sensitivity`, `get_sensitivity`

### Modul `sys`
- **Save Multi-Slot:** `save_json(key, json_str)`, `load_json(key)`, `delete_save(key)`, `list_saves()`
- **Device & Perf:** `vibrate(ms)`, `vibrate_pattern(tbl)`, `get_fps()`, `get_memory_kb()`, `get_memory_stats()` (`rss_kb`, `tex_vram_kb`, `mesh_vram_kb`, `fbo_vram_kb`, `lua_heap_kb`, `draw_calls`, `instances`, `triangles`, `shadow_triangles`), `set_keep_screen_on(bool)`, `set_target_fps(fps)`, `get_platform_info()` (`abi`, `gpu`, `gl_vendor`, `gl_version`, `internal_w`, `internal_h`, `surface_w`, `surface_h`, `screen_w`, `screen_h`, `astc`), `set_stats_visible(bool)`
- **Console:** `print(...)` menulis ke Engine Console layar & Android Logcat.

### Modul `net`
- `net.http_get(url, callback) -> req_id`
- `net.http_post(url, body, callback) -> req_id`

### Jalur Cepat Hardware Instancing (LuaJIT FFI)
```lua
local ffi = require("ffi")
ffi.cdef[[
  int  myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t count);
  void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count);
]]
```
Setiap instance berukuran **`20 float` (`80 byte`)**: `16 float` matriks `mat4 model` (*column-major*) + `4 float` warna `RGBA tint`.

### Kontrak GLSL `#version 300 es` untuk `gfx.create_shader(vs, fs)`
```glsl
// Per-vertex
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 8) in vec4 aColor;

// Per-instance (divisor = 1, stride = 20 float / 80 byte)
layout(location = 3) in vec4 iRow0;
layout(location = 4) in vec4 iRow1;
layout(location = 5) in vec4 iRow2;
layout(location = 6) in vec4 iRow3;
layout(location = 7) in vec4 iColor;
```
Uniform bawaan otomatis: `uViewProj`, `uLightDir`, `uFogColor`, `uFogRange`, `uAlphaCutout`, `uTex` (unit `0`).
