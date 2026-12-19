import unittest
from ui_font import BDF_SHA256, COMMIT, HEADER, header, header_glyphs, parse_bdf


def bdf(glyphs, box='12 24 0 -5'):
    out = ['STARTFONT 2.1']
    for code, rows in glyphs.items():
        out += [f'STARTCHAR c{code}', f'ENCODING {code}', f'BBX {box}', 'BITMAP']
        out += [f'{r:04X}' for r in rows] + ['ENDCHAR']
    return '\n'.join(out + ['ENDFONT']) + '\n'


class UiFontTests(unittest.TestCase):
    def test_committed_header_is_generator_output(self):
        # Without the BDF: the committed table round-trips through the generator,
        # so its provenance lines, licence and layout are exactly what the tool writes.
        text = HEADER.read_text(encoding='utf-8')
        glyphs = header_glyphs(text)
        self.assertEqual(text, header(glyphs, BDF_SHA256))
        self.assertIn(COMMIT, text)
        self.assertIn('Copyright (c) 2018-2026, Frederic Cambus', text)
        # 'H': 15 px capitals with 2 px stems in columns 1-2 and 9-10.
        self.assertEqual(glyphs[ord('H')][4:19], [0x6060] * 7 + [0x7fe0] + [0x6060] * 7)

    def test_parse_rejects_bad_fonts(self):
        good = {c: [0] * 24 for c in range(32, 127)}
        self.assertEqual(len(parse_bdf(bdf(good))), 95)
        with self.assertRaisesRegex(ValueError, 'not 12x24'):
            parse_bdf(bdf(good, box='8 16 0 -4'))
        missing = dict(good)
        del missing[65]
        with self.assertRaisesRegex(ValueError, 'Missing printable'):
            parse_bdf(bdf(missing))
        wide = dict(good)
        wide[65] = [0x000F] + [0] * 23  # ink beyond 12 columns
        with self.assertRaisesRegex(ValueError, 'Unexpected bitmap row'):
            parse_bdf(bdf(wide))


if __name__ == '__main__':
    unittest.main()
