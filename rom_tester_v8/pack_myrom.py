#!/usr/bin/env python3
"""Pack a folder into a MYROM1 (.myrom) archive compatible with MyRom Engine v8."""
import struct
import sys
import zlib
from pathlib import Path


def fnv1a64(s: str) -> int:
    h = 0xCBF29CE484222325
    for b in s.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def asset_type(rel: str) -> int:
    ext = Path(rel).suffix.lower()
    return {
        ".lua": 1, ".json": 2, ".glb": 3, ".gltf": 3,
        ".ktx": 4, ".png": 5, ".jpg": 5, ".jpeg": 5,
        ".ogg": 6, ".wav": 6, ".mp3": 6,
        ".vert": 7, ".frag": 7, ".glsl": 7,
    }.get(ext, 0)


def pack(src_dir: str, out_file: str, rom_id: str) -> None:
    src = Path(src_dir)
    skip = {"pack_myrom.py", "README.md"}
    files = sorted(
        p for p in src.rglob("*")
        if p.is_file() and p.name not in skip and not p.name.startswith(".")
    )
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
        toc += struct.pack(
            "<QQQQBBH",
            fnv1a64(rel),
            cur,
            len(data),
            len(data),
            0,  # RAW so rom.json, cover.png, audio stream instantly
            asset_type(rel),
            len(pb),
        )
        toc += pb
        cur += len(data)

    hdr52 = struct.pack(
        "<6sHIIQQQQI",
        b"MYROM1",
        1,
        1,
        len(entries),
        64,
        len(toc),
        data_offset,
        cur,
        zlib.crc32(rom_id.encode("utf-8")) & 0xFFFFFFFF,
    )
    hdr_crc = zlib.crc32(hdr52) & 0xFFFFFFFF
    header = hdr52 + struct.pack("<I8s", hdr_crc, b"\x00" * 8)

    with open(out_file, "wb") as out:
        out.write(header)
        out.write(toc)
        for d in payloads:
            out.write(d)

    print(f"Packed {len(entries)} assets -> {out_file} ({cur} bytes)")
    for rel, data in entries:
        print(f"  - {rel} ({len(data)} bytes)")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print("Usage: python3 pack_myrom.py <src_dir> <out_file.myrom> [rom_id]")
        sys.exit(1)
    rid = sys.argv[3] if len(sys.argv) > 3 else Path(sys.argv[1]).name
    pack(sys.argv[1], sys.argv[2], rid)
