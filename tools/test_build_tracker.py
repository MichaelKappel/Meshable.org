"""The tracker's file on the website: whole, for the right chip, and of these sources."""
from hashlib import sha256
import struct
import unittest

import build_tracker as b
from version import project_version


def image_of(file):
    parts = [struct.unpack_from('<8I', file, i) + (file[i + 32:i + 288], file[i + 508:i + 512])
             for i in range(0, len(file), 512)]
    return parts, b''.join(p[8] for p in parts)


class TrackerFile(unittest.TestCase):
    def test_published_file(self):
        file = b.PUBLISHED.read_bytes()
        self.assertEqual(len(file) % 512, 0)
        parts, image = image_of(file)
        for i, (first, second, flags, at, size, number, count, family, _, end) in enumerate(parts):
            self.assertEqual((first, second, flags, at, size, number, count, family, end),
                             (0x0A324655, 0x9E5D5157, 0x2000, b.FLASH + 256 * i, 256, i, len(parts),
                              b.FAMILY, struct.pack('<I', 0x0AB16F30)))
        b.check_image(image)
        self.assertIn(b'Meshable %s on the SenseCAP T1000-E', image)
        self.assertIn(project_version().encode() + b'\0', image)

    def test_built_from_these_sources(self):
        head, *lines = b.RECORD.read_text(encoding='utf-8').splitlines()
        self.assertEqual(head, 'Meshable ' + project_version())
        changed = [path for digest, path in (line.split('  ', 1) for line in lines)
                   if sha256((b.ROOT / path).read_bytes()).hexdigest() != digest]
        self.assertEqual(changed, [], 'build it again: tools/build_tracker.py --publish')
        names = {line.split('  ', 1)[1] for line in lines}
        for path in ('firmware/native-nrf52/main/main.cpp', 'firmware/native-idf/main/idf_bluetooth.cpp',
                     'firmware/core/include/meshable/tracker/tracker.hpp',
                     'backend/app/static/meshable-t1000e.uf2'):
            self.assertIn(path, names)

    def test_licences(self):
        text = b.LICENCES.read_text(encoding='utf-8')
        for where, commit, _ in b.SOURCES.values():
            self.assertIn(f'{where}, commit {commit}', text)
        for words in ('Apache License', 'Nordic Semiconductor', 'Ha Thach', 'Amazon.com', 'Intel'):
            self.assertIn(words, text)

    def test_refuses_what_cannot_start(self):
        good = struct.pack('<2I', 0x20040000, b.FLASH + 9) + bytes(1000)
        b.check_image(good)
        for bad in (struct.pack('<2I', 0, b.FLASH + 9) + bytes(1000),
                    struct.pack('<2I', 0x20040000, b.FLASH + 8) + bytes(1000),
                    struct.pack('<2I', 0x20040000, 9) + bytes(1000),
                    good + bytes(b.FLASH_END - b.FLASH)):
            with self.assertRaises(ValueError):
                b.check_image(bad)
        parts, image = image_of(b.uf2(good))
        self.assertEqual((len(parts), image[:len(good)], set(image[len(good):])),
                         (4, good, {255}))


if __name__ == '__main__':
    unittest.main()
