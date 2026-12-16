try:
    import fcntl
except ImportError:
    fcntl = None
import hashlib
import json
from unittest.mock import patch
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from inspect_checkpoint import inspect, inspect_detail, SEALED_FILES
import inspect_checkpoint


@unittest.skipUnless(sys.platform.startswith('linux') and fcntl is not None, 'Linux advisory locks required')
class CheckpointTriageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.cp, self.md = root/'witness', root/'media'
        self.cp.mkdir(mode=0o700); self.md.mkdir(mode=0o700)
        self.file = self.cp/'checkpoint.bin'
        self.a = self.md/SEALED_FILES[0]; self.b = self.md/SEALED_FILES[1]
        self.a.write_bytes(b'a'*5179); self.b.write_bytes(b'b'*5179)
        self.record = self.make(2, hashlib.sha256(self.a.read_bytes()).digest(), hashlib.sha256(self.b.read_bytes()).digest())
        self.put(self.record)

    @staticmethod
    def make(generation, a, b):
        data = b'MSWCP\x01\x00\x00'+bytes([1])*16+generation.to_bytes(4, 'little')+a+b
        return data+hashlib.sha256(data).digest()

    def put(self, data):
        self.file.write_bytes(data); self.file.chmod(0o600)

    def test_matching_and_stale(self):
        self.assertEqual(inspect(self.cp,self.md),'matching-fingerprints')
        self.b.unlink(); self.assertEqual(inspect(self.cp,self.md),'mismatch')
        self.b.write_bytes(b'x'*5179); self.assertEqual(inspect(self.cp,self.md),'mismatch')
        self.b.write_bytes(b'x'); self.assertEqual(inspect(self.cp,self.md),'unavailable')

    def test_empty_and_invalid_generation(self):
        self.a.unlink(); self.b.unlink(); self.put(self.make(0,bytes(32),bytes(32)))
        self.assertEqual(inspect(self.cp,self.md),'matching-empty')
        self.put(self.make(2,bytes(32),bytes(32)))
        self.assertEqual(inspect(self.cp,self.md),'unavailable')

    def test_corruption_or_missing(self):
        self.put(self.record[:-1]+bytes([self.record[-1]^1]))
        self.assertEqual(inspect(self.cp,self.md),'unavailable')
        self.file.unlink(); self.assertEqual(inspect(self.cp,self.md),'unavailable')

    def test_domains_pending_and_links(self):
        other=self.md/'meshable-workspace-a.bin'; other.touch()
        self.assertEqual(inspect(self.cp,self.md),'unavailable'); other.unlink()
        mixed=self.md/'checkpoint.bin'; mixed.touch()
        self.assertEqual(inspect(self.cp,self.md),'unavailable'); mixed.unlink()
        mixed=self.cp/SEALED_FILES[0]; mixed.touch()
        self.assertEqual(inspect(self.cp,self.md),'unavailable'); mixed.unlink()
        pending=self.cp/'checkpoint.pending'; pending.touch()
        self.assertEqual(inspect(self.cp,self.md),'unavailable'); pending.unlink()
        self.a.unlink(); self.a.symlink_to(self.b)
        self.assertEqual(inspect(self.cp,self.md),'unavailable')
        self.assertEqual(inspect(self.cp,self.cp),'unavailable')

    def test_lock_permissions_no_mutation(self):
        before=self.file.stat()
        fd=os.open(self.cp,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            self.assertEqual(inspect(self.cp,self.md),'unavailable')
        finally: os.close(fd)
        self.assertEqual(inspect(self.cp,self.md),'matching-fingerprints')
        self.assertEqual(self.file.read_bytes(),self.record)
        self.assertEqual(self.file.stat().st_mtime_ns,before.st_mtime_ns)
        self.file.chmod(0o644); self.assertEqual(inspect(self.cp,self.md),'unavailable')
        self.file.chmod(0o600); self.md.chmod(0o755); self.assertEqual(inspect(self.cp,self.md),'unavailable')

    def test_structural_successor_hint_never_authorizes_repair(self):
        # A forged, unauthenticated header can look exactly like an interrupted save.
        data = bytearray(5179)
        data[:32] = b'MSWSEAL\x01' + bytes(4) + (3).to_bytes(4, 'little') + bytes([1])*16
        self.a.write_bytes(data)
        self.assertEqual(inspect_detail(self.cp,self.md), {
            'state':'mismatch','reason':'possible-uncommitted-successor',
            'authentication_verified':False,'freshness_verified':False,'repair_authorized':False})
        self.assertEqual(inspect(self.cp,self.md),'mismatch')
        for index in (0,8,9,12,16):
            changed=bytearray(data);changed[index]^=1;self.a.write_bytes(changed)
            self.assertEqual(inspect_detail(self.cp,self.md)['reason'],'fingerprint-mismatch')
        self.a.write_bytes(data);self.b.write_bytes(b'z'*5179)
        self.assertEqual(inspect_detail(self.cp,self.md)['reason'],'fingerprint-mismatch')

    def test_media_rechecked_and_detail_cli_redacted(self):
        original=inspect_checkpoint.read_exact
        calls=0
        def change(fd,name,size,private=False):
            nonlocal calls
            if name==SEALED_FILES[0]:
                calls+=1
                if calls==2:self.a.write_bytes(b'z'*5179)
            return original(fd,name,size,private)
        with patch.object(inspect_checkpoint,'read_exact',change):
            self.assertEqual(inspect_detail(self.cp,self.md)['reason'],'evidence-changed')
        result=subprocess.run([sys.executable,str(Path(__file__).with_name('inspect_checkpoint.py')),
                               str(self.cp),str(self.md),'--offline','--detail'],capture_output=True)
        self.assertEqual(result.returncode,1)
        self.assertFalse(json.loads(result.stdout)['repair_authorized'])
        self.assertNotIn(str(self.cp).encode(),result.stdout)

    def test_cli_requires_acknowledgment(self):
        script=Path(__file__).with_name('inspect_checkpoint.py')
        result=subprocess.run([sys.executable,str(script),str(self.cp),str(self.md)],capture_output=True)
        self.assertNotEqual(result.returncode,0)
        result=subprocess.run([sys.executable,str(script),str(self.cp),str(self.md),'--offline'],capture_output=True)
        self.assertEqual(result.returncode,0)
        self.assertIn(b'no authentication',result.stdout)
        self.assertNotIn(self.record.hex().encode(),result.stdout)
