"""Generate or check firmware/core/include/meshable/ui/font_spleen_12x24.hpp.

The header holds printable ASCII from Spleen 12x24 (BSD-2-Clause, Frederic
Cambus), bitmaps unchanged. The BDF is not vendored: pass a local copy of
spleen-12x24.bdf from the pinned commit. Its SHA-256 must match the pin.

    python tools/ui_font.py --bdf path/to/spleen-12x24.bdf          # check
    python tools/ui_font.py --bdf path/to/spleen-12x24.bdf --write  # regenerate
"""
import argparse
import hashlib
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'firmware/core/include/meshable/ui/font_spleen_12x24.hpp'
COMMIT = '64aa9c9e106206d4b37d132d1dc6ee4336bf917e'
BDF_SHA256 = 'c7c604cd669ae881427e633d790592bc4fd07b16044464b64c54f254397684a2'
LICENSE = '''Copyright (c) 2018-2026, Frederic Cambus
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS
BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.'''


def parse_bdf(text):
    """Printable ASCII glyphs as {code: [24 row words]}; every glyph must be 12x24."""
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
                if box != (12, 24, 0, -5) or len(rows) != 24:
                    raise ValueError(f'Glyph {code} is not 12x24')
                glyphs[code] = rows
            code, rows, box = None, None, None
        elif rows is not None:
            if not re.fullmatch(r'[0-9A-Fa-f]{4}', parts[0]) or int(parts[0], 16) & 0xF:
                raise ValueError('Unexpected bitmap row')
            rows.append(int(parts[0], 16))
    if sorted(glyphs) != list(range(32, 127)):
        raise ValueError('Missing printable ASCII glyphs')
    return glyphs


def header(glyphs, sha256):
    out = ['#pragma once',
           '// Generated from Spleen 12x24 (spleen-12x24.bdf), printable ASCII 32-126 only.',
           f'// Source: https://github.com/fcambus/spleen commit {COMMIT}',
           f'// BDF SHA-256 {sha256}; glyph bitmaps unchanged.',
           '// Regenerate only with tools/ui_font.py; do not edit by hand.',
           '//']
    out += [('// ' + line).rstrip() for line in LICENSE.splitlines()]
    out += ['#include <cstdint>', 'namespace meshable::ui::glyphs {',
            '// 95 glyphs x 24 rows; bit 15 is the leftmost of 12 columns.',
            'inline constexpr std::uint16_t spleen_12x24[95 * 24] = {']
    for code in range(32, 127):
        label = 'backslash' if code == 92 else chr(code)
        out.append('    ' + ','.join(f'0x{r:04x}' for r in glyphs[code]) + f',  // {code} {label}')
    out += ['};', '}  // namespace meshable::ui::glyphs']
    return '\n'.join(out) + '\n'


def header_glyphs(text):
    """Row words back out of a generated header, for checks without the BDF."""
    words = [int(w, 16) for w in re.findall(r'0x([0-9a-f]{4})', text.split('spleen_12x24[95 * 24] = {', 1)[1])]
    if len(words) != 95 * 24:
        raise ValueError('Header glyph table size mismatch')
    return {32 + i: words[i * 24:(i + 1) * 24] for i in range(95)}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--bdf', type=Path, required=True)
    parser.add_argument('--write', action='store_true')
    args = parser.parse_args()
    data = args.bdf.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    if sha != BDF_SHA256:
        raise SystemExit('BDF does not match the pinned Spleen 12x24 file')
    text = header(parse_bdf(data.decode('ascii')), sha)
    if args.write:
        HEADER.write_text(text, encoding='utf-8')
    elif HEADER.read_text(encoding='utf-8') != text:
        raise SystemExit('font_spleen_12x24.hpp differs from the generator output')
    print('font header', 'written' if args.write else 'matches')


if __name__ == '__main__':
    main()
