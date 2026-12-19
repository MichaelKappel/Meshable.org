"""Local fixed-process and failure-path tests; no SDK or hosted execution."""
import os
from pathlib import Path
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app.application import build_jobs as jobs, build_supervisor as supervisor


@unittest.skipUnless(sys.platform == 'linux', 'Linux process contract')
class SupervisorTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(); self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        (self.root/'meshable-private').mkdir(mode=0o700)
        self.store = self.root/'meshable-private'/'build-jobs'
        self.build = 'a'*64; self.inventory = 'b'*64
        self.ident = jobs.prepare(self.root,self.build,self.inventory)['job_id']
        context = jobs.worker_lease(self.root)
        self.lease = context.__enter__(); self.addCleanup(context.__exit__, None,None,None)
        self.lease.claim(self.ident,self.build,self.inventory)
        self.lease.advance(self.ident,self.build,self.inventory,'claimed','preflight')

    def observe(self):
        return self.lease.observe(self.ident,self.build,self.inventory,'preflight')

    def run_code(self, code, **opts):
        return supervisor._run([sys.executable,'-I','-S','-c',code],self.lease,self.observe,**opts)

    def test_fixed_prerequisite_and_no_automatic_transition(self):
        def identity(): return self.build,self.inventory
        with self.assertRaises(ValueError):
            supervisor.run_prerequisite(self.lease,self.ident,self.build,self.inventory,revalidate=identity)
        self.assertFalse((self.store/'preflight.log').exists())
        result=supervisor.run_prerequisite(self.lease,self.ident,self.build,self.inventory,revalidate=identity,authorized=True)
        self.assertEqual(result['state'],'exited_zero'); self.assertTrue(result['leader_reaped'])
        self.assertFalse(result['process_tree_exit_verified'])
        self.assertEqual((self.store/'preflight.log').read_bytes(),b'meshable-private-worker-probe-v1\n')
        self.assertEqual((self.store/'preflight.log').stat().st_mode & 0o777,0o600)
        self.assertEqual(self.observe()['stage'],'preflight')
        with self.assertRaises(FileExistsError): self.run_code('pass')

    def test_output_limit(self):
        result=self.run_code('import os; os.write(1,b"x"*100000)',limit=1024)
        self.assertEqual(result['state'],'output_limit'); self.assertEqual(result['bytes'],1024)
        self.assertEqual((self.store/'preflight.log').stat().st_size,1024)
        self.assertTrue(result['leader_reaped']); self.assertFalse(result['process_tree_exit_verified'])

    def test_timeout_with_descendant_holding_pipe(self):
        # A forked child holds the pipe after the direct leader exits. A bounded
        # group kill is attempted; tree exit is deliberately not asserted.
        result=self.run_code('import os,time; p=os.fork(); time.sleep(5) if p==0 else None',timeout=.2)
        self.assertEqual(result['state'],'timed_out'); self.assertTrue(result['leader_reaped'])
        self.assertFalse(result['process_tree_exit_verified'])

    def test_cancellation_before_launch(self):
        jobs.request_cancel(self.root,self.ident)
        result=self.run_code('raise Exception("must not execute")')
        self.assertEqual(result['state'],'cancel_requested')
        self.assertFalse((self.store/'preflight.log').exists())

    def test_cancellation_during_launch(self):
        # Use the independent state transaction, not the lifetime worker lock.
        def cancel():
            end=time.monotonic()+2
            while time.monotonic()<end:
                if (self.store/'preflight.log').exists() and (self.store/'preflight.log').stat().st_size:
                    try: jobs.request_cancel(self.root,self.ident); return
                    except BlockingIOError: pass
                time.sleep(.01)
        t=threading.Thread(target=cancel); t.start()
        try: result=self.run_code('import time; print("started",flush=True); time.sleep(5)',timeout=3)
        finally: t.join(timeout=3)
        self.assertEqual(result['state'],'cancel_requested')
        self.assertTrue(self.observe()['cancel_requested'])
        self.assertEqual(self.observe()['stage'],'preflight')

    def test_observation_waits_out_brief_state_contention(self):
        # A cancel request holding the state lock must not crash the
        # supervisor's observation loop; a lock held past the bound still fails.
        import fcntl
        fd=os.open(self.store,os.O_RDONLY|os.O_DIRECTORY); self.addCleanup(os.close,fd)
        fcntl.flock(fd,fcntl.LOCK_EX)
        release=threading.Timer(.2,lambda:fcntl.flock(fd,fcntl.LOCK_UN)); release.start()
        start=time.monotonic()
        try: row=self.observe()
        finally: release.join()
        self.assertGreaterEqual(time.monotonic()-start,.15)
        self.assertEqual(row['stage'],'preflight')
        fcntl.flock(fd,fcntl.LOCK_EX)
        try:
            with patch.object(jobs,'STATE_LOCK_WAIT',.05), self.assertRaises(BlockingIOError):
                self.observe()
        finally: fcntl.flock(fd,fcntl.LOCK_UN)
        self.assertEqual(self.observe()['stage'],'preflight')

    def test_revalidation_before_and_after(self):
        identity=(self.build,self.inventory)
        for values in ((('c'*64,self.inventory),), (identity,('c'*64,self.inventory))):
            with self.subTest(values=values), patch.object(supervisor,'PROBE','pass'):
                with self.assertRaises(ValueError):
                    supervisor.run_prerequisite(self.lease,self.ident,self.build,self.inventory,
                        revalidate=iter(values).__next__,authorized=True)
        self.assertEqual(self.observe()['stage'],'preflight')

    def test_nonzero_and_no_unsafe_log(self):
        p=self.store/'preflight.log';p.symlink_to('/dev/null')
        with self.assertRaises(FileExistsError): self.run_code('pass')
        p.unlink()
        result=self.run_code('raise SystemExit(4)')
        self.assertEqual(result['state'],'failed');self.assertTrue(result['leader_reaped'])

    def test_lost_state_aborts_and_preserves_partial_log(self):
        calls=0
        def observe():
            nonlocal calls
            calls+=1
            if calls>3: raise ValueError('lost authority')
            return self.observe()
        with self.assertRaises(ValueError):
            supervisor._run([sys.executable,'-I','-S','-c','import time;time.sleep(5)'],
                            self.lease,observe,timeout=2)
        self.assertTrue((self.store/'preflight.log').is_file())
        self.assertEqual(self.observe()['stage'],'preflight')

    def test_replaced_log_leaf_does_not_attest_success(self):
        replaced=False
        def observe():
            nonlocal replaced
            log=self.store/'preflight.log'
            if log.exists() and not replaced:
                log.rename(self.store/'detached.log')
                log.write_bytes(b'not the original'); log.chmod(0o600)
                replaced=True
            return self.observe()
        with self.assertRaises(ValueError):
            supervisor._run([sys.executable,'-I','-S','-c','pass'],self.lease,observe)
        self.assertTrue(replaced); self.assertEqual(self.observe()['stage'],'preflight')

    def test_independent_controller_with_actual_source_copy(self):
        import shutil, subprocess
        project=Path(__file__).resolve().parents[2]
        copied=self.root/'copy'
        # Exact disposable project copy, never the live deployment or its runtime.
        shutil.copytree(project,copied,ignore=shutil.ignore_patterns('.git','__pycache__','meshable-private','meshable-diagnostics'))
        (copied/'meshable-private').mkdir(mode=0o700)
        code='''from app.application import build_jobs as j
from hosted_worker_preflight import source_identity, local_preflight, ROOT
b,h=source_identity()
r=j.prepare(ROOT,b,h); ident=r['job_id']
with j.worker_lease(ROOT) as lease:
 lease.claim(ident,b,h)
 lease.advance(ident,b,h,'claimed','preflight')
 result=local_preflight(lease,ident,b,h,authorized=True)
 assert result['state']=='exited_zero' and result['leader_reaped'] and not result['process_tree_exit_verified']
 assert j.status(ROOT,b)['state']=='preflight'
 p=ROOT/'tools'/'native_build_host.py';p.write_bytes(p.read_bytes()+b'\\n')
 assert source_identity()[0]==b and source_identity()[1]!=h
 try: local_preflight(lease,ident,b,h,authorized=True)
 except ValueError: pass
 else: raise AssertionError('stale source accepted')
'''
        env={'PATH':os.defpath,'PYTHONPATH':os.pathsep.join(map(str,(copied/'backend',copied/'tools'))),'PYTHONDONTWRITEBYTECODE':'1'}
        r=subprocess.run([sys.executable,'-c',code],cwd=copied,env=env,timeout=15,capture_output=True,text=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual((copied/'meshable-private'/'build-jobs'/'preflight.log').read_bytes(),b'meshable-private-worker-probe-v1\n')
