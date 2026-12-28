import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from native_flash_plan import BLANK_RECORD, inspect, program_places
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


# Type, kind, offset, size, name: firmware/native-idf/partitions.txt, and before v0.1.257.
TWO_PLACES = ((1,2,0x9000,0x6000,'nvs'),(1,1,0xf000,0x1000,'phy_init'),(0,0x10,0x10000,0x300000,'ota_0'),
              (0,0x11,0x310000,0x300000,'ota_1'),(1,0,0x610000,0x2000,'otadata'))
ONE_PLACE = ((1,2,0x9000,0x6000,'nvs'),(0,0,0x10000,0x180000,'factory'))


def partition_table(rows):
    entries=b''.join(struct.pack('<HBBII16sI',0x50aa,kind,sub,offset,size,name.encode(),0) for kind,sub,offset,size,name in rows)
    return entries+b'\xeb\xeb'+b'\xff'*14+hashlib.md5(entries).digest()+b'\xff'*32


def fixture(build, config, rows=TWO_PLACES):
    (build/'bootloader').mkdir(); (build/'partition_table').mkdir()
    config.write_text(config.read_text()+'CONFIG_PARTITION_TABLE_OFFSET=0x8000\n')
    img=synthetic_image()
    (build/'bootloader/bootloader.bin').write_bytes(img)
    board='-deck' if config.parent.parent.name.startswith('build-deck-v') else '-pager'
    (build/'meshable_native_probe.bin').write_bytes(named_image(project_version()+board))
    (build/'meshable_native_probe.map').write_text('Synthetic map format fixture, NOT linker evidence\n')
    table=partition_table(rows)
    (build/'partition_table/partition-table.bin').write_bytes(table)
    obj={'flash_settings':{'flash_mode':'dio','flash_size':'16MB','flash_freq':'80m'}, 'extra_esptool_args':{'chip':'esp32s3','before':'default_reset','after':'hard_reset','stub':True},'write_flash_args':['--flash_mode','dio','--flash_size','16MB','--flash_freq','80m'],'flash_files':{'0x0':'bootloader/bootloader.bin','0x8000':'partition_table/partition-table.bin','0x10000':'meshable_native_probe.bin'}}
    if rows is TWO_PLACES:
        obj['flash_files']['0x610000']=BLANK_RECORD
        (build/BLANK_RECORD).write_bytes(b'\xff'*0x2000)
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

    def test_the_layout_file_of_the_devices(self):
        source=Path(__file__).resolve().parents[1]/'firmware/native-idf/partitions.txt'
        rows=[[v.strip() for v in l.split(',')] for l in source.read_text().splitlines() if l and l[0]!='#']
        self.assertEqual([(r[0],int(r[3],16),int(r[4],16)) for r in rows],[(n,o,s) for _,_,o,s,n in TWO_PLACES])

    def test_one_place_or_two_and_their_record(self):
        self.assertEqual(program_places(partition_table(ONE_PLACE),0x8000),([(0x10000,0x180000)],None))
        self.assertEqual(program_places(partition_table(TWO_PLACES),0x8000),
                         ([(0x10000,0x300000),(0x310000,0x300000)],(0x610000,0x2000)))
        def but(i,**new):
            row=dict(zip(('kind','sub','offset','size','name'),TWO_PLACES[i]),**new)
            return TWO_PLACES[:i]+(tuple(row.values()),)+TWO_PLACES[i+1:]
        for name,rows in {
                'no program':TWO_PLACES[:2], 'one of two':TWO_PLACES[:3]+TWO_PLACES[4:], 'no record':TWO_PLACES[:4],
                'a third place':TWO_PLACES+((0,0x12,0x620000,0x300000,'ota_2'),), 'and a factory':TWO_PLACES+((0,0,0x620000,0x300000,'factory'),),
                'unequal':but(3,size=0x2f0000), 'the same kind twice':but(3,sub=0x10), 'record too small':but(4,size=0x1000),
                'two records':TWO_PLACES+((1,0,0x620000,0x2000,'otadata2'),), 'record inside a program':but(4,offset=0x400000),
                'unaligned':but(3,offset=0x311000,size=0x300000), 'one place and a record':ONE_PLACE+TWO_PLACES[4:]}.items():
            with self.subTest(name), self.assertRaises(ValueError):
                program_places(partition_table(rows),0x8000)

    def test_the_blank_record_is_checked_and_left_out(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); b=root/'build'; b.mkdir(); c=root/'sdkconfig'; c.write_text('')
            obj=fixture(b,c); f=b/'flasher_args.json'
            self.assertEqual([p['file'] for p in inspect(b,c)['parts']],['bootloader.bin','partition-table.bin','meshable_native_probe.bin'])
            (b/BLANK_RECORD).write_bytes(b'\xff'*0x1fff+b'\x00')
            with self.assertRaisesRegex(ValueError,'not blank'): inspect(b,c)
            (b/BLANK_RECORD).write_bytes(b'\xff'*0x1000)
            with self.assertRaisesRegex(ValueError,'does not match'): inspect(b,c)
            (b/BLANK_RECORD).write_bytes(b'\xff'*0x2000)
            files=dict(obj['flash_files']); del files['0x610000']
            for other in (files, dict(files,**{'0x620000':BLANK_RECORD})):
                f.write_text(json.dumps(dict(obj,flash_files=other)))
                with self.assertRaisesRegex(ValueError,'does not match'): inspect(b,c)
        with tempfile.TemporaryDirectory() as tmp:  # a build of an earlier version
            root=Path(tmp); b=root/'build'; b.mkdir(); c=root/'sdkconfig'; c.write_text('')
            obj=fixture(b,c,ONE_PLACE)
            self.assertEqual(inspect(b,c)['parts'][2]['offset'],0x10000)
            (b/BLANK_RECORD).write_bytes(b'\xff'*0x2000)
            (b/'flasher_args.json').write_text(json.dumps(dict(obj,flash_files=dict(obj['flash_files'],**{'0x610000':BLANK_RECORD}))))
            with self.assertRaisesRegex(ValueError,'does not match'): inspect(b,c)

    def test_extra_flags_and_overlapping_sectors(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); c=root/'sdkconfig'; c.write_text(''); b=root/'build'; b.mkdir(); obj=fixture(b,c); f=b/'flasher_args.json'
            f.write_text(json.dumps(dict(obj,write_flash_args=obj['write_flash_args']+['--erase-all'])))
            with self.assertRaisesRegex(ValueError,'options'): inspect(b,c)
            f.write_text(json.dumps(obj)); p=b/'bootloader/bootloader.bin'; p.write_bytes(p.read_bytes()+b'\x00'*0x8000)
            with self.assertRaisesRegex(ValueError,'trailing|Overlapping'): inspect(b,c)
