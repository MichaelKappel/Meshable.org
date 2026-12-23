import contextlib
import io
import hashlib
from pathlib import Path
import tempfile
import subprocess
import unittest
from unittest.mock import patch
from compile_probe import compile_probe, FQBN, SKETCH, CORE_ROOT, ROOT, APP_LIMIT, main, board_sources, BOARD_ROOT, source_hashes
from version import project_version
VERSION = project_version()


class CompileProbeTests(unittest.TestCase):
    def test_exact_compile_only_command(self):
        calls = []
        def fake(args, **kwargs):
            calls.append(args)
            self.assertTrue(kwargs['check'])
            self.assertEqual(kwargs['timeout'], 600)
            output = 'esp32:esp32 3.3.0 3.3.1 ESP32' if args[1:3] == ['core', 'list'] else 'ok'
            if args[1] == 'compile':
                build = Path(args[5]); build.mkdir()
                lib = Path(args[7]); sketch = Path(args[8])
                self.assertEqual(args[6], '--library')
                self.assertEqual((sketch/'bringup.ino').read_bytes(), (SKETCH/'bringup.ino').read_bytes())
                for name in ('messaging.cpp', 'inbox.cpp', 'wire_frame.cpp'):
                    self.assertEqual((lib/'src'/name).read_bytes(), (CORE_ROOT/'src'/name).read_bytes())
                self.assertIn('includes=DualMeshCore.h', (lib/'library.properties').read_text())
                self.assertIn('url=https://meshable.org', (lib/'library.properties').read_text())
                self.assertIn('version=' + VERSION, (lib/'library.properties').read_text())
                self.assertEqual((lib/'src/dualmesh/inbox.hpp').read_bytes(), (CORE_ROOT/'include/dualmesh/inbox.hpp').read_bytes())
                self.assertEqual((lib/'src/dualmesh/wire_frame.hpp').read_bytes(), (CORE_ROOT/'include/dualmesh/wire_frame.hpp').read_bytes())
                for path in board_sources():
                    self.assertEqual((lib/'src'/path.relative_to(BOARD_ROOT)).read_bytes(), path.read_bytes())
                (build/'bringup.ino.bin').write_bytes(b'mock binary')
            return subprocess.CompletedProcess(args, 0, output, '')
        with contextlib.redirect_stdout(io.StringIO()):
            receipt = compile_probe('fake-cli', fake)
        self.assertFalse(receipt['release_approved'])
        self.assertFalse(receipt['physical_tested'])
        self.assertEqual(receipt['application_sha256'], hashlib.sha256(b'mock binary').hexdigest())
        self.assertEqual(receipt['application_bytes'], len(b'mock binary'))
        self.assertEqual(receipt['source_sha256'][(SKETCH/'bringup.ino').relative_to(ROOT).as_posix()], hashlib.sha256((SKETCH/'bringup.ino').read_bytes()).hexdigest())
        self.assertEqual(receipt['source_sha256'], source_hashes())
        self.assertEqual(calls[0], ['fake-cli', 'version'])
        self.assertEqual(calls[1], ['fake-cli', 'core', 'list'])
        self.assertEqual(calls[2][:5], ['fake-cli', 'compile', '--fqbn', FQBN, '--build-path'])
        self.assertEqual(Path(calls[2][-1]).name, 'bringup')
        self.assertFalse(Path(calls[2][-1]).exists())
        self.assertEqual(len(calls), 3)

    def test_wrong_core_stops_before_compile(self):
        calls = []
        def fake(args, **kwargs):
            calls.append(args)
            return subprocess.CompletedProcess(args, 0, 'esp32:esp32 3.3.01 3.3.1 ESP32', '')
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(ValueError):
            compile_probe('fake-cli', fake)
        self.assertEqual(len(calls), 2)

    def test_missing_cli(self):
        with patch('compile_probe.shutil.which', return_value=None), patch('sys.argv', ['compile_probe']), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(main(), 2)

    def test_reject_bad_output(self):
        for size in (None, 0, APP_LIMIT + 1):
            def fake(args, **kwargs):
                if args[1] == 'compile' and size is not None:
                    build = Path(args[5]); build.mkdir()
                    (build/'bringup.ino.bin').write_bytes(b'x' * size)
                return subprocess.CompletedProcess(args, 0, 'esp32:esp32 3.3.0', '')
            with self.subTest(size=size), contextlib.redirect_stdout(io.StringIO()), self.assertRaises(ValueError):
                compile_probe('fake-cli', fake)

    def test_receipt_no_overwrite(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/'receipt.json'; path.write_text('preserve')
            with patch('compile_probe.shutil.which', return_value='fake'), patch('sys.argv', ['compile_probe', '--receipt', str(path)]), contextlib.redirect_stderr(io.StringIO()), patch('compile_probe.compile_probe') as compile_mock:
                self.assertEqual(main(), 1)
                compile_mock.assert_not_called()
            self.assertEqual(path.read_text(), 'preserve')

    def test_receipt_written_only_after_success(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/'receipt.json'
            with patch('compile_probe.shutil.which', return_value='fake'), patch('sys.argv', ['compile_probe', '--receipt', str(path)]), patch('compile_probe.compile_probe', return_value={'release_approved': False}):
                self.assertEqual(main(), 0)
            self.assertIn('false', path.read_text())

    def test_retain_application_matches_receipt(self):
        def fake(args, **kwargs):
            if args[1] == 'compile':
                build = Path(args[5]); build.mkdir()
                (build/'bringup.ino.bin').write_bytes(b'mock retained bytes')
            return subprocess.CompletedProcess(args, 0, 'esp32:esp32 3.3.0', '')
        with tempfile.TemporaryDirectory() as temp, contextlib.redirect_stdout(io.StringIO()):
            path = Path(temp)/'diagnostic.bin'
            receipt = compile_probe('fake-cli', fake, application=path)
            self.assertEqual(path.read_bytes(), b'mock retained bytes')
            self.assertEqual(receipt['application_sha256'], hashlib.sha256(path.read_bytes()).hexdigest())
            self.assertFalse(receipt['release_approved'])
            with self.assertRaises(ValueError):
                compile_probe('fake-cli', fake, application=path)
            self.assertEqual(path.read_bytes(), b'mock retained bytes')

    def test_application_cli_requires_distinct_receipt_and_new_file(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/'app.bin'
            receipt = Path(temp)/'receipt.json'
            cases = [['--application', str(path)], ['--application', str(path), '--receipt', str(path)]]
            for args in cases:
                with patch('compile_probe.shutil.which', return_value='fake'), patch('sys.argv', ['compile_probe', *args]), contextlib.redirect_stderr(io.StringIO()), patch('compile_probe.compile_probe') as compile_mock:
                    self.assertEqual(main(), 1)
                    compile_mock.assert_not_called()
            path.write_bytes(b'preserve')
            with patch('compile_probe.shutil.which', return_value='fake'), patch('sys.argv', ['compile_probe','--application',str(path),'--receipt',str(receipt)]), contextlib.redirect_stderr(io.StringIO()), patch('compile_probe.compile_probe') as compile_mock:
                self.assertEqual(main(), 1)
                compile_mock.assert_not_called()
            self.assertEqual(path.read_bytes(), b'preserve')

    def test_compile_failure_propagates(self):
        def fake(args, **kwargs):
            if args[1] == 'compile':
                raise subprocess.CalledProcessError(1, args)
            return subprocess.CompletedProcess(args, 0, 'esp32:esp32 3.3.0', '')
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(subprocess.CalledProcessError):
            compile_probe('fake-cli', fake)


if __name__ == '__main__':
    unittest.main()
