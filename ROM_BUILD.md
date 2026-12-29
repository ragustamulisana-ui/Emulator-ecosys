# Panduan Build ROM (`MYROM1` & Dev Mode)

Dokumen ini menjelaskan format biner arsip `.myrom` (`MYROM1`), struktur folder **Dev Mode**, konfigurasi `rom.json`, serta API LuaJIT 2.1 + FFI yang tersedia di **MyRom Engine**.

---

## 1. Struktur Folder Proyek (Dev Mode)

Saat pengembangan, Anda **tidak perlu** mem-pack file ke `.myrom`. Arahkan `EXTRA_ROM_PATH` ke folder proyek mentah dan set `EXTRA_IS_DEV_MODE = true`:

```text
my_game/
├── rom.json          # Manifest resolusi internal, post-process, & virtual gamepad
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
    "show_face_buttons": true,
    "show_start_select": true,
    "opacity": 0.80,
    "labels": {
      "A": "JUMP",
      "B": "DASH",
      "X": "GLOW",
      "Y": "SAVE"
    },
    "custom_buttons": [
      { "id": "FIRE", "label": "FIRE", "x": 0.84, "y": 0.56, "size": 58, "color": "#F43F5E", "mask": 256 },
      { "id": "SKILL", "label": "ULT", "x": 0.72, "y": 0.72, "size": 52, "color": "#38BDF8", "mask": 512 }
    ]
  }
}
```

> **Tip Performa (Helio P35 / PowerVR GE8320):** gunakan `internal_width: 960, internal_height: 540` (atau `854x480` untuk game 3D berat). Light FBO otomatis memakai 1/4 resolusi internal, lalu Screen Pass melakukan upscale + CAS ringan + Color LUT.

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
- `on_draw()` — **Pass 1** (Main FBO resolusi internal).
- `on_draw_glow()` — **Pass 2** (Light FBO 1/4 resolusi, additive blending).

### Modul Built-in
- **`gfx`**: `load_texture(path, linear)`, `load_font(ttf_path, px)`, `draw_sprite(...)`, `draw_text(font_id, text, x, y, scale, r, g, b, a)`, `measure_text(font_id, text, scale)`, `create_instanced_mesh(glb_path, max_instances)`, `update_instance_buffer(mesh_id, ptr_or_table, count, float_count)`, `draw_instanced(mesh_id, tex_id, shader_id, count)`, `draw_mesh(mesh_id, model_mat4, tex_id, shader_id, r, g, b, a)`, `set_fog(r, g, b, start, end)`, `create_shader(vs, fs)`, `set_uniform_1f/4f`, `create_fbo`, `bind_fbo`, `set_lut`, `set_view_proj_3d`.
- **`phys`**: `aabb_overlap(ax0..az1, bx0..bz1)`, `sphere_overlap(x1,y1,z1,r1, x2,y2,z2,r2)`, `ray_aabb(ox,oy,oz, dx,dy,dz, minx..maxz)`.
- **`input`**: `is_button_down(mask)`, `get_left_stick()`, `get_touch(idx)`.
- **`audio`**: `play_bgm(path, loop, vol)`, `stop_bgm()`, `load_sfx(path)`, `play_sfx(id, vol)`.
- **`sys`**: `save_json(key, json)`, `load_json(key)`, `vibrate(ms)`, `get_fps()`, `get_memory_kb()`.
- **`net`**: `http_get(url, cb)`, `http_post(url, body, cb)` — async via JNI `OkHttp`.

### Jalur Cepat Hardware Instancing (LuaJIT FFI)
```lua
local ffi = require("ffi")
ffi.cdef[[
  int  myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t count);
  void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count);
]]
```
Setiap instance berukuran `20 float` (`80 byte`): `16 float` matriks `mat4 model` + `4 float` warna `RGBA tint`.
