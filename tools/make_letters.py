#!/usr/bin/env python3
"""Write the letters of the street maps, firmware/core/include/meshable/map/letters_inter.hpp.

    python tools/make_letters.py --font Inter-SemiBold.otf

Names on a map stand at any angle and in several sizes, so the device draws
their outlines instead of keeping pictures of them. This takes the outlines out
of the Inter font (SIL Open Font License 1.1, see THIRD_PARTY_NOTICES.md), makes
their curves into short straight pieces on a grid of 96 steps to the size of the
font, and writes them as bytes: for every letter how far the next one is, then
its outlines, each as the number of points and the points; and how the letter is
written with plain ones, for the names of files. Needs fontTools.
"""

import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "firmware/core/include/meshable/map/letters_inter.hpp"
STEPS = 96
# Everything a name in Latin letters has: English, the rest of Europe, Vietnam.
SIGNS = [
    *range(0x21, 0x7F), *range(0xA1, 0x180), 0x18F, 0x259, 0x1A0, 0x1A1, 0x1AF, 0x1B0,
    *range(0x1CD, 0x1DD), 0x1E6, 0x1E7, 0x1EA, 0x1EB, 0x1F4, 0x1F5, 0x1F8, 0x1F9,
    *range(0x218, 0x21C), 0x21E, 0x21F, 0x22A, 0x22B, 0x22C, 0x22D, 0x230, 0x231,
    *range(0x1E02, 0x1E04), *range(0x1E0A, 0x1E0E), 0x1E1E, 0x1E1F, 0x1E20, 0x1E21, 0x1E24, 0x1E25,
    0x1E36, 0x1E37, 0x1E40, 0x1E41, 0x1E42, 0x1E43, 0x1E44, 0x1E45, 0x1E46, 0x1E47, 0x1E56, 0x1E57,
    0x1E5A, 0x1E5B, 0x1E60, 0x1E61, 0x1E62, 0x1E63, 0x1E6A, 0x1E6B, 0x1E6C, 0x1E6D,
    *range(0x1E80, 0x1E86), 0x1E92, 0x1E93, 0x1E9E, *range(0x1EA0, 0x1EFA),
    0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E, 0x2026,
]


# How a letter is written where there are only plain ones: in the name of a file.
PLAIN = {"ß": "ss", "ẞ": "SS", "Æ": "AE", "æ": "ae", "Ø": "O", "ø": "o", "Đ": "D", "đ": "d", "Ð": "D", "ð": "d",
         "Þ": "Th", "þ": "th", "Ł": "L", "ł": "l", "ı": "i", "Œ": "OE", "œ": "oe", "Ŋ": "Ng", "ŋ": "ng", "ĸ": "k",
         "Ħ": "H", "ħ": "h", "Ŧ": "T", "ŧ": "t", "Ə": "E", "ə": "e", "ŉ": "n", "ſ": "s", "Ĳ": "IJ", "ĳ": "ij",
         "–": "-", "—": "-", "‘": "'", "’": "'", "‚": "'", "“": "'", "”": "'", "„": "'", "…": "."}


def plain(sign):
    import unicodedata

    c = chr(sign)
    text = PLAIN.get(c) or "".join(x for x in unicodedata.normalize("NFKD", c) if ord(x) < 0x7F) or "_"
    return (text + " ")[:2]


def outlines(glyphs, name, scale):
    """The closed lines of one letter, curves already made straight."""
    from fontTools.pens.recordingPen import DecomposingRecordingPen

    pen = DecomposingRecordingPen(glyphs)
    glyphs[name].draw(pen)
    out, line = [], []

    def curve(points, depth=0):
        # Straight enough: the handles are close to the line between the ends.
        (x0, y0), *handles, (x1, y1) = points
        dx, dy = x1 - x0, y1 - y0
        length = (dx * dx + dy * dy) ** 0.5
        off = max(abs((x - x0) * dy - (y - y0) * dx) / length if length > 1e-6 else ((x - x0) ** 2 + (y - y0) ** 2) ** 0.5
                  for x, y in handles)
        if depth > 7 or off < 0.45:
            line.append((x1, y1))
            return
        # De Casteljau, for two or three handles alike.
        left, right, now = [points[0]], [points[-1]], list(points)
        while len(now) > 1:
            now = [((a[0] + b[0]) / 2, (a[1] + b[1]) / 2) for a, b in zip(now, now[1:])]
            left.append(now[0])
            right.append(now[-1])
        curve(left, depth + 1)
        curve(right[::-1], depth + 1)

    for what, points in pen.value:
        points = [(x * scale, y * scale) for x, y in points]
        if what == "moveTo":
            line = [points[0]]
            out.append(line)
        elif what == "lineTo":
            line.append(points[0])
        elif what in ("curveTo", "qCurveTo"):
            assert what == "curveTo" and len(points) == 3, what
            curve([line[-1], *points])
    whole = []
    for line in out:
        dots = []
        for x, y in line:
            p = (round(x), round(y))
            if not dots or dots[-1] != p:
                dots.append(p)
        while len(dots) > 1 and dots[0] == dots[-1]:
            dots.pop()
        # A point in the middle of a straight piece says nothing.
        changed = True
        while changed and len(dots) > 3:
            changed = False
            for i in range(len(dots)):
                (ax, ay), (bx, by), (cx, cy) = dots[i - 1], dots[i], dots[(i + 1) % len(dots)]
                if (bx - ax) * (cy - by) == (by - ay) * (cx - bx) and (bx - ax) * (cx - bx) + (by - ay) * (cy - by) >= 0:
                    del dots[i]
                    changed = True
                    break
        if len(dots) > 2:
            whole.append(dots)
    return whole


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--font", type=Path, required=True)
    args = parser.parse_args()
    from fontTools.ttLib import TTFont

    font = TTFont(args.font)
    names, glyphs = font.getBestCmap(), font.getGlyphSet()
    scale = STEPS / font["head"].unitsPerEm
    signs, places, data = [], [], bytearray()
    for sign in sorted(set(SIGNS)):
        if sign not in names or sign == 0xAD:
            continue
        lines = outlines(glyphs, names[sign], scale)
        assert lines, hex(sign)
        signs.append(sign)
        places.append(len(data))
        data.append(round(glyphs[names[sign]].width * scale))
        data.append(len(lines))
        for line in lines:
            assert len(line) < 256 and all(-128 <= v < 128 for p in line for v in p), (hex(sign), line)
            data.append(len(line))
            for x, y in line:
                data += bytes([x & 255, y & 255])
    assert len(data) < 65536
    blank = round(glyphs[names[0x20]].width * scale)

    def table(values, form, per):
        rows = [", ".join(form % v for v in values[i:i + per]) for i in range(0, len(values), per)]
        return ",\n    ".join(rows)

    pairs = "".join(plain(sign) for sign in signs)
    quoted = pairs.replace("\\", "\\\\").replace('"', '\\"').replace("?", "\\?")
    pieces, at = [], 0
    while at < len(quoted):  # never through the middle of an escape
        end = min(at + 88, len(quoted))
        while quoted[end - 1] == "\\" and end < len(quoted):
            end += 1
        pieces.append(f'"{quoted[at:end]}"')
        at = end
    plain_text = "\n    ".join(pieces)

    version = font["name"].getDebugName(5).split(";")[0]
    OUT.write_text(f"""#pragma once
// Written by tools/make_letters.py from Inter SemiBold, {version}. Do not edit.
// Copyright 2016 The Inter Project Authors (https://github.com/rsms/inter),
// under the SIL Open Font License 1.1: see THIRD_PARTY_NOTICES.md.
#include <cstdint>

namespace meshable::map::letters {{
inline constexpr int steps = {STEPS}, blank = {blank};
inline constexpr unsigned count = {len(signs)};
// clang-format off
inline constexpr std::uint16_t signs[count] = {{
    {table(signs, "%d", 20)}}};
inline constexpr std::uint16_t places[count] = {{
    {table(places, "%d", 20)}}};
// How each is written with plain letters only, two signs for every one.
inline constexpr char plain[] =
    {plain_text};
inline constexpr std::uint8_t outlines[{len(data)}] = {{
    {table(list(data), "%d", 28)}}};
// clang-format on
}}  // namespace meshable::map::letters
""")
    print(f"{len(signs)} letters, {len(data)} bytes, {OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
