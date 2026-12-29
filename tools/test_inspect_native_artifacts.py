"""Synthetic receipt/tool observations: not real SDK or compiler evidence."""
import json
from pathlib import Path
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

from build_native_idf import digest
from inspect_native_artifacts import image_command, inspect, verify_inspection, selected_nm, SYMBOLS
from test_native_repeat import synthetic, write


class OfflineInspectionTests(unittest.TestCase):
    def test_supported_commands_never_access_serial(self):
        self.assertEqual(image_command('4.9.0','file.bin')[3:],['--chip','esp32s3','image_info','--version','2','file.bin'])
        self.assertEqual(image_command('5.2.0','file.bin')[3:],['--chip','esp32s3','image-info','file.bin'])
        for bad in ('6.0.0','4.9','5.2.0rc1','other'):
            with self.assertRaises(ValueError):image_command(bad,'file.bin')

    def test_selected_compiler_and_nm_bound_to_receipt(self):
        with tempfile.TemporaryDirectory() as td:
            base=Path(td);r=synthetic(base);c=base/'xtensa-esp-elf-g++';n=base/'xtensa-esp-elf-nm';c.write_text('compiler');n.write_text('nm')
            (base/'build/CMakeCache.txt').write_text('CMAKE_CXX_COMPILER:FILEPATH='+str(c)+'\n')
            r['tools']['cxx']['sha256']=digest(c)
            self.assertEqual(selected_nm(base,r),n)
            c.write_text('changed')
            with self.assertRaisesRegex(ValueError,'changed'):selected_nm(base,r)

    def test_report_binds_images_receipt_and_logs_and_reports_missing_symbol(self):
        with tempfile.TemporaryDirectory() as td:
            base=Path(td);synthetic(base);module=base/'esptool.py';module.write_text('fake');nm=base/'nm';nm.write_text('fake')
            def fake_run(args,log):
                with log.open('a') as f:f.write('synthetic '+str(args)+'\n')
                return '000123 T '+SYMBOLS[0] if '--defined-only' in args else 'synthetic'
            with patch('inspect_native_artifacts.importlib.metadata.version',return_value='4.9.0'),patch('inspect_native_artifacts.importlib.util.find_spec',return_value=SimpleNamespace(origin=str(module))),patch('inspect_native_artifacts.selected_nm',return_value=nm),patch('inspect_native_artifacts.run',side_effect=fake_run) as call:
                report=inspect(base)
                self.assertEqual(call.call_count,4)
                self.assertTrue(report['defined_crypto_symbols'][SYMBOLS[0]]);self.assertFalse(report['defined_crypto_symbols'][SYMBOLS[1]])
                self.assertEqual(verify_inspection(base),report)
                with self.assertRaisesRegex(ValueError,'Preserve'):inspect(base)
            modified=dict(report,defined_crypto_symbols=dict(report['defined_crypto_symbols'],**{SYMBOLS[1]:True}))
            (base/'offline-inspection.json').write_text(json.dumps(modified))
            with self.assertRaisesRegex(ValueError,'symbol'):verify_inspection(base)
            (base/'offline-inspection.json').write_text(json.dumps(report))
            (base/'offline-image-info.log').write_text('changed')
            with self.assertRaisesRegex(ValueError,'differ'):verify_inspection(base)

    def test_inspection_rejects_tampered_receipt_before_tool_invocation(self):
        with tempfile.TemporaryDirectory() as td:
            base=Path(td);r=synthetic(base);r['sdk_commit']='wrong';write(base,r)
            with patch('inspect_native_artifacts.run') as run:
                with self.assertRaises(ValueError):inspect(base)
                run.assert_not_called()
