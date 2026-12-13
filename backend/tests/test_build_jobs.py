"""Real filesystem and flock tests, no native or SDK actions."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app.application import build_jobs as jobs


@unittest.skipUnless(sys.platform == 'linux', 'Linux filesystem and flock contract')
class JobTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.base = self.root / 'meshable-private'
        self.base.mkdir(mode=0o700)
        self.store = self.base / 'build-jobs'
        self.build = 'a' * 64
        self.inventory = 'd' * 64

    def create(self):
        return jobs.prepare(self.root, self.build, self.inventory)['job_id']

    def test_read_only_status_and_one_slot(self):
        self.assertEqual(jobs.status(self.root, self.build), {'state':'not_initialized'})
        self.assertFalse(self.store.exists())
        self.create()
        self.assertEqual(jobs.status(self.root, self.build), {'state':'queued','revision':0,'cancel_requested':False})
        self.assertEqual(jobs.status(self.root, 'b'*64), {'state':'source_mismatch'})
        with self.assertRaises(FileExistsError): self.create()
        self.assertEqual((self.store/'state.json').stat().st_mode & 0o777, 0o600)
        self.assertFalse((self.store/'worker.lock').exists())

    def test_full_order_and_immutable_identity(self):
        ident = self.create()
        with jobs.worker_lease(self.root) as worker:
            with self.assertRaises(ValueError): worker.claim(ident,'b'*64,self.inventory)
            with self.assertRaises(ValueError): worker.claim(ident,self.build,'e'*64)
            worker.claim(ident,self.build,self.inventory)
            with self.assertRaises(ValueError): worker.advance(ident,self.build,'e'*64,'claimed','preflight')
            with self.assertRaises(ValueError): worker.advance(ident,self.build,self.inventory,'claimed', 'compiling-first')
            with self.assertRaises(ValueError): worker.advance('c'*32,self.build,self.inventory,'claimed', 'preflight')
            for a, b in jobs.NEXT.items():
                row = worker.advance(ident,self.build,self.inventory,a, b)
                self.assertEqual(row['sdk_commit'], jobs.PIN)
                self.assertEqual(row['job_id'], ident)
            self.assertEqual(row['stage'], 'candidate-review-pending')
            with self.assertRaises(ValueError): worker.claim(ident,self.build,self.inventory)
        with self.assertRaises(ValueError): worker.recover(ident)
        with self.assertRaises(FileExistsError): self.create()

    def test_cancel_queue_and_running(self):
        ident = self.create()
        with jobs.worker_lease(self.root) as worker:
            worker.claim(ident,self.build,self.inventory)
            row = jobs.request_cancel(self.root, ident)
            self.assertTrue(row['cancel_requested']); self.assertEqual(row['stage'],'claimed')
            self.assertEqual(jobs.request_cancel(self.root,ident),row)
            with self.assertRaises(ValueError): worker.advance(ident,self.build,self.inventory,'claimed','preflight')
            with self.assertRaises(ValueError): worker.stop(ident,cancelled=True)
            self.assertEqual(worker.stop(ident,cancelled=True,process_tree_exited=True)['stage'],'cancelled')

    def test_queued_cancel_prevents_claim(self):
        ident=self.create()
        self.assertEqual(jobs.request_cancel(self.root,ident)['stage'],'cancelled')
        with jobs.worker_lease(self.root) as worker:
            with self.assertRaises(ValueError): worker.claim(ident,self.build,self.inventory)

    def test_cross_process_lock_and_no_restart(self):
        ident=self.create()
        code='''import sys\nfrom pathlib import Path\nfrom app.application.build_jobs import worker_lease\ntry:\n with worker_lease(Path(sys.argv[1])): pass\nexcept BlockingIOError: sys.exit(23)\nsys.exit(0)'''
        with jobs.worker_lease(self.root) as worker:
            worker.claim(ident,self.build,self.inventory)
            result=subprocess.run([sys.executable,'-c',code,str(self.root)],cwd=str(Path(__file__).resolve().parents[1]), timeout=5)
            self.assertEqual(result.returncode,23)
            with self.assertRaises(ValueError): worker.recover(ident)
        with jobs.worker_lease(self.root) as worker:
            with self.assertRaises(ValueError): worker.claim(ident,self.build,self.inventory)
            with self.assertRaises(ValueError): worker.advance(ident,self.build,self.inventory,'claimed','preflight')
            with self.assertRaises(ValueError): worker.stop(ident,process_tree_exited=True)
            self.assertEqual(worker.recover(ident)['stage'],'interrupted')
        with self.assertRaises(FileExistsError): self.create()

    def test_corrupt_and_unsafe_state_fails_closed(self):
        self.create(); p=self.store/'state.json'; p.write_text('{"schema":1,"schema":1}')
        self.assertEqual(jobs.status(self.root,self.build),{'state':'unavailable'})
        with self.assertRaises(ValueError): self.create()
        p.unlink(); p.symlink_to('/dev/null')
        self.assertEqual(jobs.status(self.root,self.build),{'state':'unavailable'})
        p.unlink(); os.mkfifo(p,0o600)
        self.assertEqual(jobs.status(self.root,self.build),{'state':'unavailable'})

    def test_root_protection_and_symlink(self):
        self.base.chmod(0o755)
        with self.assertRaises(ValueError): self.create()
        self.base.chmod(0o700); self.store.symlink_to(self.root)
        with self.assertRaises(OSError): self.create()
        self.assertEqual(jobs.status(self.root,self.build),{'state':'unavailable'})

    def test_atomic_replace_failure_preserves_old_state(self):
        ident=self.create()
        with patch.object(jobs.os,'replace',side_effect=OSError('simulated')):
            with self.assertRaises(OSError): jobs.request_cancel(self.root,ident)
        self.assertEqual(jobs.status(self.root,self.build)['state'],'queued')
        self.assertEqual([p.name for p in self.store.iterdir()],['state.json'])

    def test_replaced_lease_is_rejected(self):
        ident=self.create()
        with jobs.worker_lease(self.root) as worker:
            worker.claim(ident,self.build,self.inventory)
            (self.store/'worker.lock').unlink(); (self.store/'worker.lock').touch(mode=0o600)
            with self.assertRaises(ValueError): worker.advance(ident,self.build,self.inventory,'claimed','preflight')

    def test_abrupt_exit_retains_active_ledger_and_no_replay(self):
        ident = self.create()
        code = """import os, sys
from pathlib import Path
from app.application.build_jobs import worker_lease
with worker_lease(Path(sys.argv[1])) as worker:
    worker.claim(sys.argv[2], sys.argv[3], sys.argv[4])
    os._exit(27)
"""
        result = subprocess.run([sys.executable, '-c', code, str(self.root), ident, self.build, self.inventory],
                                cwd=str(Path(__file__).resolve().parents[1]), timeout=5)
        self.assertEqual(result.returncode, 27)
        self.assertEqual(jobs.status(self.root, self.build)['state'], 'claimed')
        with jobs.worker_lease(self.root) as worker:
            with self.assertRaises(ValueError): worker.claim(ident, self.build, self.inventory)
            self.assertEqual(worker.recover(ident)['stage'], 'interrupted')
        with self.assertRaises(FileExistsError): self.create()
