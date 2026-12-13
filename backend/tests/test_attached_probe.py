import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import source_test_bootstrap  # production source generation
from app.application import attached_probe as probe


@unittest.skipUnless(os.name=='posix', 'POSIX private storage')
class AttachedProbeTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name).resolve()
        self.private=self.root/'meshable-private'; self.private.mkdir(mode=0o700)
        self.identity=lambda: ('a'*64,'b'*64)

    def test_status_is_read_only(self):
        self.assertEqual(probe.status(self.root,'a'*64)['state'],'not_initialized')
        self.assertEqual(list(self.private.iterdir()),[])

    def test_actual_fixed_child_and_one_time_receipt(self):
        result=probe._run_in_slot(self.root,self.identity)
        self.assertEqual(result['state'],'observed')
        self.assertTrue(result['direct_child_reaped'])
        self.assertFalse(result['process_tree_exit_verified'])
        self.assertFalse(result['aggregate_resource_limits_verified'])
        self.assertFalse(result['build_authorized'])
        self.assertEqual((self.private/probe.SLOT/'status.json').stat().st_mode&0o777,0o600)
        self.assertFalse((self.private/'build-jobs').exists())
        self.assertEqual(probe.status(self.root,'c'*64)['state'],'source_mismatch')
        with self.assertRaises(FileExistsError): probe._run_in_slot(self.root,self.identity)

    def test_drift_preserves_evidence_and_blocks_replay(self):
        with patch.object(probe,'_run_fixed',return_value=('observed',1,True)):
            from unittest.mock import Mock
            result=probe._run_in_slot(self.root,Mock(side_effect=[('a'*64,'b'*64),('a'*64,'c'*64)]))
        self.assertEqual(result['state'],'identity_changed')
        with self.assertRaises(FileExistsError): probe._run_in_slot(self.root,self.identity)

    def test_bad_private_mode_and_symlink(self):
        self.private.chmod(0o755)
        with self.assertRaises(ValueError): probe._run_in_slot(self.root,self.identity)
        self.private.chmod(0o700)
        (self.private/probe.SLOT).symlink_to(self.private,target_is_directory=True)
        with self.assertRaises(OSError): probe._run_in_slot(self.root,self.identity)

    def test_output_and_timeout(self):
        # Fixed test-only child substitutions; no product CLI accepts code.
        with patch.object(probe,'CHILD','import os; os.write(1,b"x"*8192)'):
            state,_,reaped=probe._run_fixed(self.private)
        self.assertEqual(state,'output_limit'); self.assertTrue(reaped)
        with patch.object(probe,'CHILD','import time; time.sleep(5)'), patch.object(probe,'WALL_SECONDS',.1):
            state,_,reaped=probe._run_fixed(self.private)
        self.assertEqual(state,'timed_out'); self.assertTrue(reaped)

    def test_interrupted_slot_and_corrupt_receipt(self):
        with patch.object(probe,'_run_fixed',side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt): probe._run_in_slot(self.root,self.identity)
        self.assertEqual(probe.status(self.root,'a'*64)['state'],'started')
        with self.assertRaises(FileExistsError): probe._run_in_slot(self.root,self.identity)
        path=self.private/probe.SLOT/'status.json'; path.write_text('{"schema":1,"schema":1}')
        self.assertEqual(probe.status(self.root,'a'*64)['state'],'unavailable')

    def test_root_guard(self):
        with patch.object(probe.os,'geteuid',return_value=0):
            with self.assertRaises(ValueError): probe.run(self.root,self.identity)
