import hashlib
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from app.application import build_host_report as host


@unittest.skipUnless(os.name == 'posix', 'POSIX host probe')
class ToolObservations(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.scripts = self.root / 'scripts'; self.scripts.mkdir()
        self.storage = self.root / 'meshable-private'; self.storage.mkdir(mode=0o700)
        mock = patch.object(host.sysconfig, 'get_path', return_value=str(self.scripts))
        mock.start(); self.addCleanup(mock.stop)
        env = patch.dict(os.environ, {'PATH': ''}); env.start(); self.addCleanup(env.stop)

    def make(self, tool, script):
        p = self.scripts / tool
        p.write_text('#!/bin/sh\n' + script + '\n'); p.chmod(0o700)
        return p

    def test_version_identity_and_range(self):
        cm = self.make('cmake', "[ \"$1\" = --version ] || exit 2; printf 'cmake version 3.30.5\\nPrivate text\\n'")
        self.make('ninja', "printf '1.10.0\\n'")
        result = host.executable_observations(self.storage)
        self.assertEqual(result['cmake'], {'state':'version_observed','source':'python_scripts','version':'3.30.5','launcher_sha256':hashlib.sha256(cm.read_bytes()).hexdigest(),'requirements_range_matches':True})
        self.assertFalse(result['ninja']['requirements_range_matches'])
        self.assertNotIn(str(self.root), str(result)); self.assertNotIn('Private text', str(result))

    def test_ninja_observed_kitware_suffix(self):
        for token, compatible in (('1.13.2.git.kitware.jobserver-pipe-1', True),
                                  ('1.10.9.git.kitware.jobserver-pipe-1', False),
                                  ('2.0.0.git.kitware.jobserver-pipe-1', False)):
            with self.subTest(token=token):
                launcher = self.make('ninja', "printf '%s\\n' '" + token + "'")
                row = host.executable_observations(self.storage)['ninja']
                self.assertEqual(row, {'state':'version_observed', 'source':'python_scripts',
                    'version':token, 'launcher_sha256':hashlib.sha256(launcher.read_bytes()).hexdigest(),
                    'requirements_range_matches':compatible})

    def test_ninja_rejects_unrecognized_suffix(self):
        for token in ('1.13.2/private/path', '1.13.2-rc1', '1.13.2.git.kitware.jobserver-pipe-1 extra',
                      '1.13.2.git.kitware.jobserver-pipe-1234'):
            with self.subTest(token=token):
                self.make('ninja', "printf '%s\\n' '" + token + "'")
                row = host.executable_observations(self.storage)['ninja']
                self.assertEqual(row, {'state':'failed','source':'python_scripts'})

    def test_bad_version_and_output_limit(self):
        self.make('cmake', "printf 'cmake version /private/path\\n'")
        self.make('ninja', "head -c 5000 /dev/zero")
        result = host.executable_observations(self.storage)
        self.assertEqual([v['state'] for v in result.values()], ['failed','failed'])
        self.assertNotIn('/private/path', str(result))

    def test_timeout(self):
        import subprocess
        p = self.make('cmake', 'sleep 10')
        with self.assertRaises(subprocess.TimeoutExpired):
            host._bounded_version(p, self.storage, self.scripts, timeout=.05)

    def test_no_owner_or_no_protection_no_executable_launch(self):
        with patch.object(host, '_child', return_value='observed'), patch.object(host,'executable_observations') as run, patch.object(host,'containment_observations') as containment:
            for owner, protection in ((False,True),(True,False)):
                result=host.owner_probe(self.root,self.storage,verify_tools=owner,candidate_protected=protection)
                self.assertEqual(result['tool_executable_observations']['cmake']['state'],'not_attempted')
                self.assertFalse(result['worker_execution_verified']); self.assertFalse(result['build_authorized'])
                self.assertEqual(result['containment_observations'], {'state':'not_attempted'})
            run.assert_not_called(); containment.assert_not_called()

    def test_successful_launcher_with_lingering_group_member(self):
        # The leader exits normally; a child closes stdout and would otherwise
        # continue. It must not produce its harmless delayed marker.
        p = self.make('cmake', 'printf "cmake version 3.30.5\\n"; (sleep .35; touch marker) >/dev/null 2>&1 &')
        self.assertEqual(host._bounded_version(p,self.storage,self.scripts), b'cmake version 3.30.5\n')
        import time
        time.sleep(.5)
        self.assertFalse((self.storage/'marker').exists())


class ContainmentObservations(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(); self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.proc = self.root/'proc'; self.proc.mkdir()
        self.mount = self.root/'cgroup'; self.mount.mkdir()
        self.group = self.mount/'private-name'; self.group.mkdir()
        (self.proc/'cgroup').write_text('0::/private-name\n')
        self.mountinfo('rw')
        for name, content in {'cgroup.type':'domain\n','cgroup.procs':'','cgroup.kill':'',
                'cgroup.events':'populated 1\n','cgroup.subtree_control':'',
                'memory.max':'1073741824\n','pids.max':'128\n','cpu.max':'200000 100000\n'}.items():
            (self.group/name).write_text(content)

    def mountinfo(self, flags, root='/'):
        (self.proc/'mountinfo').write_text(f'59 55 0:24 {root} {self.mount} {flags},nosuid - cgroup2 cgroup2 rw\n')

    def observe(self):
        return host._cgroup_observations(self.proc,self.mount)

    def test_read_only_and_no_raw_paths_or_writes(self):
        self.mountinfo('ro')
        before={p:p.read_bytes() for p in self.group.iterdir()}
        row=self.observe()
        self.assertEqual(row['state'],'observed'); self.assertTrue(row['mount_read_only'])
        self.assertFalse(row['directory_write_hint']); self.assertFalse(row['procs_write_hint'])
        self.assertTrue(row['kill_interface_present']); self.assertTrue(row['events_interface_present'])
        self.assertEqual(row['current_group_limits'],{'memory_max_bytes':1073741824,'pids_max':128,'cpu_max':{'quota_us':200000,'period_us':100000}})
        self.assertNotIn('private-name',str(row)); self.assertNotIn(str(self.root),str(row))
        self.assertEqual(before,{p:p.read_bytes() for p in self.group.iterdir()})

    def test_writable_hint_not_authorization(self):
        row=self.observe(); self.assertTrue(row['directory_write_hint'])
        self.assertTrue(row['procs_write_hint']); self.assertNotIn('verified',str(row))

    def test_mapping_and_malformed_values(self):
        self.mountinfo('rw','/other'); self.assertEqual(self.observe(),{'state':'mapping_unverified','membership_kind':'v2'})
        self.mountinfo('rw'); (self.group/'memory.max').write_text('private path')
        self.assertIsNone(self.observe()['current_group_limits']['memory_max_bytes'])
        (self.proc/'cgroup').write_text('0::/../escape\n')
        with self.assertRaises(ValueError): self.observe()

    def test_missing_interfaces_and_membership_drift(self):
        (self.group/'cgroup.kill').unlink(); self.assertFalse(self.observe()['kill_interface_present'])
        read=host._read_kernel_text
        count=0
        def drift(path,limit):
            nonlocal count
            if path==self.proc/'cgroup':
                count+=1
                if count==2: return '0::/changed\n'
            return read(path,limit)
        with patch.object(host,'_read_kernel_text',side_effect=drift):
            self.assertEqual(self.observe(),{'state':'membership_changed'})

    def test_legacy_membership_without_mount_inspection(self):
        (self.proc/'cgroup').write_text('1:memory:/private-name\n2:cpu,cpuacct:/other-private\n')
        (self.proc/'mountinfo').unlink()
        self.assertEqual(self.observe(),{'state':'membership_observed','membership_kind':'v1'})

    def test_hybrid_membership(self):
        (self.proc/'cgroup').write_text('1:memory:/legacy-private\n0::/private-name\n')
        row=self.observe()
        self.assertEqual(row['membership_kind'],'hybrid')
        self.assertEqual(row['state'],'observed')
        self.assertNotIn('legacy-private',str(row))
        self.mountinfo('rw','/other')
        self.assertEqual(self.observe(),{'state':'mapping_unverified','membership_kind':'hybrid'})

    def test_empty_and_malformed_membership(self):
        (self.proc/'cgroup').write_text('')
        self.assertEqual(self.observe(),{'state':'not_detected'})
        for value in ('1:cpu:/../secret\n','0::/a\n0::/b\n','invalid\n', '1:cpu:/a\n1:memory:/b\n'):
            with self.subTest(value=value):
                (self.proc/'cgroup').write_text(value)
                with self.assertRaises(ValueError): self.observe()

