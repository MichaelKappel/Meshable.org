"""Stack-usage format and receipt consistency tests; never target build evidence."""
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from build_native_idf import STACK_COMPONENT, STACK_MODES, STACK_UNITS, check_stack_reports, stack_report
from test_native_repeat import synthetic, write
from verify_native_receipt import compare_receipts, verify_receipt
from public_native_summary import summarize


class NativeStackTests(unittest.TestCase):
    def test_modes_and_zero(self):
        reports = stack_report(b'private:function\t0\tstatic\nother\t12\tstatic\n'
                               b'bounded\t48\tdynamic,bounded\nunbounded\t8\tdynamic\n')
        self.assertEqual(reports['counts'], dict(zip(STACK_MODES, (2, 1, 1))))
        self.assertEqual(reports['max_reported_bytes'], dict(zip(STACK_MODES, (12, 48, 8))))

    def test_malformed_records_rejected(self):
        for data in (b'', b'\n', b'foo\t-1\tstatic\n', b'foo\t2\tunknown\n',
                     b'foo\t4\tdynamic\tstatic\n', b'foo\t4294967296\tstatic\n',
                     b'foo\t1.0\tstatic\n', b'\xff\t1\tstatic\n'):
            with self.subTest(data=data), self.assertRaises(ValueError):
                stack_report(data)

    def test_missing_duplicate_extra_and_symlink(self):
        with tempfile.TemporaryDirectory() as tmp:
            base=Path(tmp)/'build-record'; synthetic(base)
            build=base/'build'; component=build/STACK_COMPONENT
            p=component/'main.cpp.su'; original=p.read_bytes()
            p.unlink()
            with self.assertRaisesRegex(ValueError, 'Incomplete'): check_stack_reports(build)
            p.write_bytes(original)
            alternate=component/'main.su';alternate.write_bytes(original)
            with self.assertRaisesRegex(ValueError, 'duplicate'): check_stack_reports(build)
            alternate.unlink(); alternate=component/'other.cpp.su';alternate.write_bytes(original)
            with self.assertRaisesRegex(ValueError, 'Unexpected'): check_stack_reports(build)
            alternate.unlink();p.unlink();p.symlink_to(component/'inbox.cpp.su')
            with self.assertRaisesRegex(ValueError, 'unsafe'): check_stack_reports(build)

    def test_crypto_reports_required(self):
        with tempfile.TemporaryDirectory() as tmp:
            base=Path(tmp)/'build-record';synthetic(base);build=base/'build'
            for unit in ('sealed_workspace.cpp','idf_sealed_probe.cpp'):
                p=build/STACK_COMPONENT/(unit+'.su');raw=p.read_bytes();p.unlink()
                with self.subTest(unit=unit), self.assertRaisesRegex(ValueError,'Incomplete'):check_stack_reports(build)
                p.write_bytes(raw)
            self.assertEqual(set(check_stack_reports(build)),STACK_UNITS)

    def test_receipt_tampering_and_type_mismatch(self):
        with tempfile.TemporaryDirectory() as tmp:
            base=Path(tmp)/'first'; obj=synthetic(base)
            path=base/'build'/obj['stack_usage']['main.cpp']['path']; original=path.read_bytes()
            # Even a path-only change that leaves numeric aggregates unchanged must fail.
            path.write_bytes(original.replace(b'/private/', b'/changed/'))
            with self.assertRaisesRegex(ValueError, 'stack report'): verify_receipt(base)
            path.write_bytes(original)
            obj['stack_usage']['main.cpp']['counts']['static']=True
            write(base,obj)
            with self.assertRaisesRegex(ValueError, 'stack report'): verify_receipt(base)

    def test_repeat_and_public_allowlist(self):
        with tempfile.TemporaryDirectory() as tmp:
            a,b=(Path(tmp)/name for name in ('a','b')); synthetic(a); obj=synthetic(b)
            self.assertTrue(compare_receipts(a,b)['stack_summary_identical'])
            p=b/'build'/obj['stack_usage']['main.cpp']['path']
            p.write_text('/local/secret-function.cpp:1:2:do_not_publish\t56\tdynamic\n')
            obj['stack_usage']=check_stack_reports(b/'build');write(b,obj)
            comparison=compare_receipts(a,b)
            self.assertFalse(comparison['stack_summary_identical'])
            summary=summarize(a,b)
            self.assertFalse(summary['stack_summary_identical'])
            self.assertEqual(set(summary['first_stack_usage']), STACK_UNITS)
            self.assertEqual(summary['second_stack_usage']['main.cpp']['counts']['dynamic'],1)
            self.assertIn('not upper bounds',summary['stack_usage_classification'])
            raw=json.dumps(summary)
            for value in ('/local/', 'do_not_publish', 'secret-function', str(tmp), STACK_COMPONENT, '/private/synthetic'):
                self.assertNotIn(value,raw)

    def test_stage_rejects_missing_report_before_output(self):
        from prepare_native_candidate import prepare
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); base=root/'first';obj=synthetic(base)
            (base/'build'/obj['stack_usage']['wire_frame.cpp']['path']).unlink()
            out=root/'out';out.mkdir(mode=0o700)
            with self.assertRaisesRegex(ValueError,'Incomplete'):prepare(out,base)
            self.assertEqual(list(out.iterdir()),[])

    def test_builder_never_receipts_incomplete_reports(self):
        from build_native_idf import build_probe
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); out=root/'out';out.mkdir(mode=0o700)
            # Mock only build machinery: the real collector must fail closed.
            with patch('build_native_idf.sdk_preflight', return_value=(root,root/'idf.py',{},{})), \
                 patch('build_native_idf.run'), patch('build_native_idf.exported_tools',return_value={}), patch('build_native_idf.selected_tools',return_value={}), \
                 patch('build_native_idf.sdk_observation',return_value={}), \
                 patch('build_native_idf.check_outputs',return_value={}):
                with self.assertRaisesRegex(ValueError,'stack-report component'):build_probe(out)
            self.assertFalse((out/'native-receipt.json').exists())
            self.assertIn('BLOCKED OR FAILED',(out/'build.log').read_text())


class StackUnitsMatchFirmware(unittest.TestCase):
    """v0.1.226: idf_bluetooth.cpp (v213) was missing from STACK_UNITS, so every
    host build since failed after compiling. Keep the list equal to the sources."""
    def test_units_are_the_main_component_sources(self):
        import re
        from build_native_idf import PROJECT
        text=(PROJECT/'main'/'CMakeLists.txt').read_text()
        srcs=re.search(r'idf_component_register\(SRCS(.*?)INCLUDE_DIRS',text,re.S).group(1)
        names={Path(s).name for s in re.findall(r'"([^"]+\.cpp)"',srcs)}
        self.assertEqual(names,set(STACK_UNITS))
