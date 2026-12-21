import unittest
from ui_font_8x16 import BDF_SHA256, COMMIT, HEADER, header, header_glyphs, parse_bdf


def bdf(glyphs, box='8 16 0 -4'):
    out = ['STARTFONT 2.1']
    for code, rows in glyphs.items():
        out += [f'STARTCHAR c{code}', f'ENCODING {code}', f'BBX {box}', 'BITMAP']
        out += [f'{r:02X}' for r in rows] + ['ENDCHAR']
    return '\n'.join(out + ['ENDFONT']) + '\n'


class UiFont8x16Tests(unittest.TestCase):
    def test_committed_header_is_generator_output(self):
        text = HEADER.read_text(encoding='utf-8')
        glyphs = header_glyphs(text)
        self.assertEqual(text, header(glyphs, BDF_SHA256))
        self.assertIn(COMMIT, text)
        self.assertIn('Copyright (c) 2018-2026, Frederic Cambus', text)
        # 'H' has ink in its left and right stems and a crossbar.
        h = glyphs[ord('H')]
        self.assertTrue(any(r == 0x7E for r in h) or any(r == 0xFE for r in h) or any(r == 0x7C for r in h))
        self.assertTrue(all(r & 0x01 == 0 for r in glyphs[ord('I')]))

    def test_parse_rejects_bad_fonts(self):
        good = {c: [0] * 16 for c in range(32, 127)}
        self.assertEqual(len(parse_bdf(bdf(good))), 95)
        with self.assertRaisesRegex(ValueError, 'not 8x16'):
            parse_bdf(bdf(good, box='12 24 0 -5'))
        missing = dict(good)
        del missing[65]
        with self.assertRaisesRegex(ValueError, 'Missing printable'):
            parse_bdf(bdf(missing))


if __name__ == '__main__':
    unittest.main()
