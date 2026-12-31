# MyROM Tester v8 (Standalone Source ROM)

Folder ini **tidak dibundel ke dalam APK** — khusus di source GitHub agar bisa diunduh langsung untuk menguji engine native **MyROM v8 (Tahap C)** di HP **Helio P35 / PowerVR GE8320**.

## File yang Diunduh
- **`rom_tester_v8.myrom`** (di root repo) — arsip siap impor langsung lewat tombol **+** di launcher MyROM.
- **`rom_tester_v8/`** — folder source mentah (bisa dimuat lewat **⋮ → Mode Dev → Muat Folder** atau di-pack ulang dengan `python3 rom_tester_v8/pack_myrom.py rom_tester_v8 rom_tester_v8.myrom myrom_tester_v8`).

## Kontrol
- **Analog Kiri**: Jalan relatif ke arah kamera (uji kolisi kapsul + *step-up* tangga).
- **Geser layar bebas**: Orbit kamera 3D; **cubit 2 jari**: zoom kamera.
- **Tap layar bebas**: `gfx.screen_to_ray` → `phys.raycast` + beacon & burst partikel 3D.
- **A**: Lompat | **B**: Dash + FX Burst | **X**: Ganti preset (`LOW/BAL/HIGH`) | **Y**: Save `slot1`.
- **START** atau tombol **UJI v8**: Buka/tutup panel kontrol interaktif.
- **SELECT**: Jalankan ulang *self-check* ke **Engine Console** (ikon terminal).

## Checklist Screenshot yang Perlu Dikirim Balik
1. **Kartu Launcher**: pastikan `cover.png` tampil tajam di kartu `MyROM Tester v8`.
2. **Tampilan 3D + HUD Atas**: tunjukkan FPS, `tris`, `draws`, `inst`, `rss`, dan `ray` saat melihat hutan 224 pohon.
3. **Engine Console (Terminal Log)**: hasil baris `[CHECK] [OK/FAIL] ...` setelah `on_init()`.
4. **Panel `UJI v8` terbuka**: coba toggle `Culling + LOD Chain`, `Shadow Map 512`, `Target 60/30 FPS`, dan `SAVE / LOAD / DEL`.
