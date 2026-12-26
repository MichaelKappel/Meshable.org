import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from native_flash_plan import inspect, partition_factory
from version import project_version


def synthetic_image(payload=b'\x01\x02\x03\x04'):
    img = bytearray(24)
    img[0], img[1], img[2], img[3], img[12], img[23] = 0xe9, 1, 2, 0x4f, 9, 1
    img += struct.pack('<II', 0x3fc80000, len(payload)) + payload
    checksum = 0xef
    for value in payload:
        checksum ^= value
    img += bytes(15 - len(img) % 16) + bytes([checksum])
    return bytes(img) + hashlib.sha256(img).digest()


def named_image(version, name='meshable_native_probe'):
    """An image whose first segment starts with what ESP-IDF says about the program."""
    return synthetic_image(struct.pack('<II8x32s32s', 0xabcd5432, 0, version.encode(), name.encode()).ljust(256, b'\0'))


def fixture(build, config):
    (build/'bootloader').mkdir(); (build/'partition_table').mkdir()
    config.write_text(config.read_text()+'CONFIG_PARTITION_TABLE_OFFSET=0x8000\n')
    img=synthetic_image()
    (build/'bootloader/bootloader.bin').write_bytes(img)
    board='-deck' if config.parent.parent.name.startswith('build-deck-v') else '-pager'
    (build/'meshable_native_probe.bin').write_bytes(named_image(project_version()+board))
    (build/'meshable_native_probe.map').write_text('Synthetic map format fixture, NOT linker evidence\n')
    entries=struct.pack('<HBBII16sI',0x50aa,1,2,0x9000,0x6000,b'nvs',0)+struct.pack('<HBBII16sI',0x50aa,0,0,0x10000,0x180000,b'factory',0)
    table=entries+b'\xeb\xeb'+b'\xff'*14+hashlib.md5(entries).digest()+b'\xff'*32
    (build/'partition_table/partition-table.bin').write_bytes(table)
    obj={'flash_settings':{'flash_mode':'dio','flash_size':'16MB','flash_freq':'80m'}, 'extra_esptool_args':{'chip':'esp32s3','before':'default_reset','after':'hard_reset','stub':True},'write_flash_args':['--flash_mode','dio','--flash_size','16MB','--flash_freq','80m'],'flash_files':{'0x0':'bootloader/bootloader.bin','0x8000':'partition_table/partition-table.bin','0x10000':'meshable_native_probe.bin'}}
    (build/'flasher_args.json').write_text(json.dumps(obj)); return obj

class FlashPlanTests(unittest.TestCase):
    def test_complete_image_envelope(self):
        from app.domain.flash_validation import validate_image
        image = synthetic_image()
        self.assertTrue(validate_image(image))
        no_digest = bytearray(image[:-32]); no_digest[23] = 0
        self.assertFalse(validate_image(no_digest))
        for offset in (1, 2, 12, 23, 28, 36, 47, 79):
            bad = bytearray(image); bad[offset] ^= 0xff
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                validate_image(bad)
        for n in range(len(image)):
            with self.subTest(length=n), self.assertRaises(ValueError):
                validate_image(image[:n])
        with self.assertRaises(ValueError): validate_image(image + b'\x00')

    def test_layout_and_tampering(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); b=root/'build'; b.mkdir(); c=root/'sdkconfig'; c.write_text('')
            obj=fixture(b,c); f=b/'flasher_args.json'; plan=inspect(b,c)
            self.assertEqual([p['offset'] for p in plan['parts']],[0,0x8000,0x10000])
            self.assertIn('not approved',plan['classification'])
            for bad in [{'0x0':'../evil.bin','0x8000':'partition_table/partition-table.bin','0x10000':'meshable_native_probe.bin'}, {'0x0':'bootloader/bootloader.bin','0x8000':'partition_table/partition-table.bin','0x9000':'meshable_native_probe.bin'}, {'0x0':'bootloader/bootloader.bin','0x8000':'partition_table/partition-table.bin','0x10001':'meshable_native_probe.bin'}]:
                f.write_text(json.dumps(dict(obj,flash_files=bad)))
                with self.assertRaises(ValueError): inspect(b,c)
            f.write_text(json.dumps(obj)); table=b/'partition_table/partition-table.bin'; data=bytearray(table.read_bytes()); data[80]^=1; table.write_bytes(data)
            with self.assertRaisesRegex(ValueError,'MD5'): inspect(b,c)
    def test_extra_flags_and_overlapping_sectors(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); c=root/'sdkconfig'; c.write_text(''); b=root/'build'; b.mkdir(); obj=fixture(b,c); f=b/'flasher_args.json'
            f.write_text(json.dumps(dict(obj,write_flash_args=obj['write_flash_args']+['--erase-all'])))
            with self.assertRaisesRegex(ValueError,'options'): inspect(b,c)
            f.write_text(json.dumps(obj)); p=b/'bootloader/bootloader.bin'; p.write_bytes(p.read_bytes()+b'\x00'*0x8000)
            with self.assertRaisesRegex(ValueError,'trailing|Overlapping'): inspect(b,c)
