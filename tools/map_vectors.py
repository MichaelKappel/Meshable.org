#!/usr/bin/env python3
"""Makes firmware/tests/map_vectors.hpp: map files the device has to read.

The packed data comes from Python's zlib and the archives from the reference
library of the PMTiles project (pip install pmtiles), so that the device's own
readers are measured against somebody else's writers.
"""
import argparse
import functools
import gzip
import io
import pathlib
import struct
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
OUT = ROOT / "firmware/tests/map_vectors.hpp"
PX = 256


def filtered(rows, step):
    """Each row with the next of PNG's five filters, as an encoder may choose."""
    out, before = bytearray(), bytes(len(rows[0]))
    for y, row in enumerate(rows):
        way = y % 5
        out.append(way)
        for i, v in enumerate(row):
            left = row[i - step] if i >= step else 0
            up = before[i]
            corner = before[i - step] if i >= step else 0
            if way == 4:
                p = left + up - corner
                pick = min((abs(p - left), 0, left), (abs(p - up), 1, up), (abs(p - corner), 2, corner))
                guess = pick[2]
            else:
                guess = (0, left, up, (left + up) // 2)[way]
            out.append((v - guess) & 255)
        before = row
    return bytes(out)


def png(kind, bits, rows, step, palette=b"", parts=1):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    packed = zlib.compress(filtered(rows, step), 9)
    size = len(packed) // parts + 1
    body = b"".join(chunk(b"IDAT", packed[i:i + size]) for i in range(0, len(packed), size))
    head = struct.pack(">IIBBBBB", PX, PX, bits, kind, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + (chunk(b"PLTE", palette) if palette else b"")
            + chunk(b"tEXt", b"Comment\0test") + body + chunk(b"IEND", b""))


def squares(bits, shift=0):
    """Squares of 16 pixels in as many colours as `bits` allows."""
    rows, colours = [], 1 << bits
    for y in range(PX):
        row, byte, have = bytearray(), 0, 0
        for x in range(PX):
            byte = byte << bits | (x // 16 + y // 16 + shift) % colours
            have += bits
            if have == 8:
                row.append(byte)
                byte = have = 0
        rows.append(bytes(row))
    return rows


PALETTE = b"".join(bytes((i * 16, 255 - i * 16, i * 8)) for i in range(16))


@functools.lru_cache
def tile(shift):
    return png(3, 4, squares(4, shift), 1, PALETTE)


def varint(v):
    out = bytearray()
    while True:
        out.append(v & 127 | (128 if v > 127 else 0))
        v >>= 7
        if not v:
            return bytes(out)


def header(minz, maxz, box):
    from pmtiles.tile import Compression, TileType

    e7 = [round(v * 1e7) for v in box]
    return {"tile_type": TileType.PNG, "tile_compression": Compression.NONE, "min_zoom": minz, "max_zoom": maxz,
            "min_lon_e7": e7[0], "min_lat_e7": e7[1], "max_lon_e7": e7[2], "max_lat_e7": e7[3],
            "center_zoom": minz, "center_lon_e7": (e7[0] + e7[2]) // 2, "center_lat_e7": (e7[1] + e7[3]) // 2}


def reference_archive(tiles, minz, maxz, box=(-180, -85, 180, 85)):
    from pmtiles.tile import zxy_to_tileid
    from pmtiles.writer import Writer

    f = io.BytesIO()
    w = Writer(f)
    for number, data in sorted((zxy_to_tileid(*zxy), data) for zxy, data in tiles.items()):
        w.write_tile(number, data)
    w.finalize(header(minz, maxz, box), {"attribution": "test"})
    return f.getvalue()


def split_archive(tiles, minz, maxz, box, leaf, packed):
    """The same by the letter of the specification, with small leaf directories
    and, if not `packed`, directories as they are. The reference reader checks it."""
    from pmtiles.reader import MemorySource, Reader
    from pmtiles.tile import zxy_to_tileid

    def directory(entries):
        out = bytearray(varint(len(entries)))
        last = 0
        for e in entries:
            out += varint(e[0] - last)
            last = e[0]
        for column in (1, 2):
            for e in entries:
                out += varint(e[column])
        for i, e in enumerate(entries):
            behind = i and e[3] == entries[i - 1][3] + entries[i - 1][2]
            out += varint(0 if behind else e[3] + 1)
        return gzip.compress(bytes(out), 9, mtime=0) if packed else bytes(out)

    data, places, entries = bytearray(), {}, []
    for number, picture in sorted((zxy_to_tileid(*zxy), picture) for zxy, picture in tiles.items()):
        if picture not in places:
            places[picture] = len(data)
            data += picture
        entries.append((number, 1, len(picture), places[picture]))
    leaves, root = bytearray(), []
    for i in range(0, len(entries), leaf):
        d = directory(entries[i:i + leaf])
        root.append((entries[i][0], 0, len(d), len(leaves)))
        leaves += d
    first, meta = directory(root), b"{}"
    if packed:
        meta = gzip.compress(meta, 9, mtime=0)
    at = [127, len(first), 127 + len(first), len(meta), 127 + len(first) + len(meta), len(leaves),
          127 + len(first) + len(meta) + len(leaves), len(data), len(entries), len(entries), len(places)]
    e7 = [round(v * 1e7) for v in box]
    head = (b"PMTiles\x03" + struct.pack("<11Q", *at) + bytes((1, 2 if packed else 1, 1, 2, minz, maxz))
            + struct.pack("<4i", *e7) + bytes((minz,)) + struct.pack("<2i", (e7[0] + e7[2]) // 2, (e7[1] + e7[3]) // 2))
    whole = head + first + meta + bytes(leaves) + bytes(data)
    if packed:  # that reader knows no other directories; both ways share all but gzip
        reader = Reader(MemorySource(whole))
        for zxy, picture in tiles.items():
            assert reader.get(*zxy) == picture
    return whole


def as_array(name, data):
    lines = [",".join(str(b) for b in data[i:i + 32]) for i in range(0, len(data), 32)]
    return f"inline constexpr unsigned char {name}[] = {{\n" + ",\n".join(lines) + "};\n"


def build():
    text = (b"Bring the map along. " * 40 + bytes(range(256))) * 2
    fixed = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_FIXED)
    few = {(0, 0, 0): tile(0)}
    few.update({(1, x, y): tile(1 + x + 2 * y) for x in range(2) for y in range(2)})
    few.update({(2, x, y): tile(5) for x in range(4) for y in range(4)})  # one picture, a run
    many = {(9, x, y): tile((x * 7 + y * 3) % 5) for x in range(120, 150) for y in range(180, 200) if (x + y) % 3}
    box = (-95.625, 36.5978, -74.5313, 46.5588)  # tiles 120 to 149, 180 to 199 at zoom 9
    rgb = [bytes(v for x in range(PX) for v in (x & 240, y & 240, 9)) for y in range(PX)]
    grey = [bytes(v for x in range(PX) for v in ((x ^ y) & 224, 255)) for y in range(PX)]
    rgba = [bytes(v for x in range(PX) for v in (255 - (x & 224), y & 224, 7, 255)) for y in range(PX)]
    parts = {
        "text": text,
        "text_fixed": fixed.compress(text) + fixed.flush(),
        "text_stored": zlib.compress(text, 0),
        "text_gzip": gzip.compress(text, 9, mtime=0),
        "tile_4bit": png(3, 4, squares(4), 1, PALETTE, parts=5),
        "tile_1bit": png(0, 1, squares(1), 1),
        "tile_2bit": png(3, 2, squares(2), 1, PALETTE[:12]),
        "tile_rgb": png(2, 8, rgb, 3),
        "tile_grey_alpha": png(4, 8, grey, 2),
        "tile_rgba": png(6, 8, rgba, 4),
        "archive_few": reference_archive(few, 0, 2),
        "archive_split": split_archive(many, 9, 9, box, 60, True),
        "archive_plain": split_archive(many, 9, 9, box, 25, False),
    }
    out = ["#pragma once\n// Written by tools/map_vectors.py: made with Python's zlib and the reference PMTiles\n"
           "// library. Do not edit.\nnamespace map_vectors {\n"]
    out += [as_array(name, data) for name, data in parts.items()]
    return "".join(out) + "}  // namespace map_vectors\n"


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--write", action="store_true", help="write the header instead of only comparing it")
    a = p.parse_args()
    text = build()
    if a.write:
        OUT.write_text(text)
    same = OUT.exists() and OUT.read_text() == text
    print("map vectors", "written" if a.write else "unchanged" if same else "differ")
    return 0 if same else 1


if __name__ == "__main__":
    raise SystemExit(main())
