"""Generate or check firmware/core/include/meshable/ui/font_spleen_8x16.hpp.

The header holds printable ASCII from Spleen 8x16 (BSD-2-Clause, Frederic
Cambus), bitmaps unchanged; the T-Deck Plus text font from v0.1.218. The BDF
is not vendored: pass a local copy of spleen-8x16.bdf from the pinned commit.
Its SHA-256 must match the pin.

    python tools/ui_font_8x16.py --bdf path/to/spleen-8x16.bdf          # check
    python tools/ui_font_8x16.py --bdf path/to/spleen-8x16.bdf --write  # regenerate
"""
import argparse
import hashlib
import re
from pathlib import Path

from ui_font import LICENSE

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'firmware/core/include/meshable/ui/font_spleen_8x16.hpp'
COMMIT = 'a4ae62c845208929ec25e609ff6cfe22925af05d'
BDF_SHA256 = 'f74bbf03d508791629f3b0ba37926851a7c5cd78f4fc069e7a270447d82c48dd'


def parse_bdf(text):
    """Printable ASCII glyphs as {code: [16 row bytes]}; every glyph must be 8x16."""
    glyphs, code, rows, box = {}, None, None, None
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == 'ENCODING':
            code = int(parts[1])
        elif parts[0] == 'BBX':
            box = tuple(int(x) for x in parts[1:5])
        elif parts[0] == 'BITMAP':
            rows = []
        elif parts[0] == 'ENDCHAR':
            if code is not None and 32 <= code <= 126:
                if box != (8, 16, 0, -4) or len(rows) != 16:
                    raise ValueError(f'Glyph {code} is not 8x16')
                glyphs[code] = rows
            code, rows, box = None, None, None
        elif rows is not None:
            if not re.fullmatch(r'[0-9A-Fa-f]{2}', parts[0]):
                raise ValueError('Unexpected bitmap row')
            rows.append(int(parts[0], 16))
    if sorted(glyphs) != list(range(32, 127)):
        raise ValueError('Missing printable ASCII glyphs')
    return glyphs


def header(glyphs, sha256):
    out = ['#pragma once',
           '// Generated from Spleen 8x16 (spleen-8x16.bdf), printable ASCII 32-126 only.',
           f'// Source: https://github.com/fcambus/spleen commit {COMMIT}',
           f'// BDF SHA-256 {sha256}; glyph bitmaps unchanged.',
           '// Regenerate only with tools/ui_font_8x16.py; do not edit by hand.',
           '//']
    out += [('// ' + line).rstrip() for line in LICENSE.splitlines()]
    out += ['#include <cstdint>', 'namespace meshable::ui::glyphs {',
            '// 95 glyphs x 16 rows; bit 15 is the leftmost of 8 columns.',
            'inline constexpr std::uint16_t spleen_8x16[95 * 16] = {']
    for code in range(32, 127):
        label = 'backslash' if code == 92 else chr(code)
        out.append('    ' + ','.join(f'0x{r << 8:04x}' for r in glyphs[code]) + f',  // {code} {label}')
    out += ['};', '}  // namespace meshable::ui::glyphs']
    return '\n'.join(out) + '\n'


def header_glyphs(text):
    """Row bytes back out of a generated header, for checks without the BDF."""
    words = [int(w, 16) for w in re.findall(r'0x([0-9a-f]{4})', text.split('spleen_8x16[95 * 16] = {', 1)[1])]
    if len(words) != 95 * 16 or any(w & 0xff for w in words):
        raise ValueError('Header glyph table size mismatch')
    return {32 + i: [w >> 8 for w in words[i * 16:(i + 1) * 16]] for i in range(95)}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--bdf', type=Path, required=True)
    parser.add_argument('--write', action='store_true')
    args = parser.parse_args()
    data = args.bdf.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    if sha != BDF_SHA256:
        raise SystemExit('BDF does not match the pinned Spleen 8x16 file')
    text = header(parse_bdf(data.decode('ascii')), sha)
    if args.write:
        HEADER.write_text(text, encoding='utf-8')
    elif HEADER.read_text(encoding='utf-8') != text:
        raise SystemExit('font_spleen_8x16.hpp differs from the generator output')
    print('font header', 'written' if args.write else 'matches')


if __name__ == '__main__':
    main()
