"""Real local Linux fixture subprocesses; not hosted or native build proof."""
import json
import os
from pathlib import Path
import pwd
import subprocess
import sys
import tempfile
import unittest


@unittest.skipUnless(sys.platform=='linux' and hasattr(os,'pidfd_open'), 'Linux pidfd required')
class AttachedTreeTests(unittest.TestCase):
    def run_fixture(self, name, budget=None, cancel=False):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); work=root/'workspace';work.mkdir(mode=0o700)
            options={}
            if os.geteuid()==0:
                nobody=pwd.getpwnam('nobody');os.chown(root,nobody.pw_uid,nobody.pw_gid);os.chown(work,nobody.pw_uid,nobody.pw_gid)
                options=dict(user=nobody.pw_uid,group=nobody.pw_gid,extra_groups=[])
            code='''import json,sys,time
sys.path.insert(0,sys.argv[1])
from attached_tree_supervisor import Budget,run_local_fixture
start=time.monotonic()
print(json.dumps(run_local_fixture(sys.argv[2],sys.argv[3],Budget(**json.loads(sys.argv[4])),lambda:sys.argv[5]=='1' and time.monotonic()-start>.1)))
'''
            result=subprocess.run([sys.executable,'-I','-S','-B','-c',code,str(Path(__file__).resolve().parent),str(work),name,json.dumps(budget or {}),str(int(cancel))],capture_output=True,text=True,timeout=5,check=False,**options)
            self.assertEqual(result.returncode,0,result.stderr)
            row=json.loads(result.stdout)
            self.assertFalse(row['build_authorized']); self.assertFalse(row['process_tree_exit_verified']);self.assertFalse(row['aggregate_resource_limits_verified'])
            self.assertTrue(row['local_waitable_children_exhausted'],row)
            return row

    def test_normal(self):
        row=self.run_fixture('normal');self.assertIn(row['state'],('fixture_exited','visibility_incomplete'));self.assertEqual(row['leader_exit_code'],0)
    def test_adoption(self):
        row=self.run_fixture('descendant');self.assertEqual(row['adopted_children_reaped'],1);self.assertIn(row['state'],('fixture_exited','visibility_incomplete'))
    def test_session_escape_cancellation(self):
        row=self.run_fixture('escape',cancel=True);self.assertEqual(row['adopted_children_reaped'],1);self.assertIn(row['state'],('cancelled','visibility_incomplete'))
    def test_wall(self): self.assertEqual(self.run_fixture('sleep',{'wall_seconds':.08})['state'],'wall_budget')
    def test_cpu(self): self.assertEqual(self.run_fixture('cpu',{'cpu_seconds':.03})['state'],'cpu_seconds_budget')
    def test_process_budget(self): self.assertEqual(self.run_fixture('processes',{'processes':1})['state'],'processes_budget')
    def test_unsafe_leaf(self): self.assertEqual(self.run_fixture('unsafe_leaf')['state'],'visibility_incomplete')
    def test_storage(self): self.assertEqual(self.run_fixture('storage')['state'],'storage_budget')
    def test_entries(self): self.assertEqual(self.run_fixture('entries')['state'],'entry_budget')
    def test_memory(self): self.assertEqual(self.run_fixture('memory',{'rss_bytes':20*1024**2})['state'],'rss_bytes_budget')
    def test_io(self): self.assertEqual(self.run_fixture('io',{'io_bytes':400000})['state'],'io_bytes_budget')
    def test_output(self): self.assertEqual(self.run_fixture('output')['state'],'output_budget')
    def test_cancel(self): self.assertEqual(self.run_fixture('sleep',cancel=True)['state'],'cancelled')

    def test_parent_death_is_not_tree_death(self):
        # Outer test process is itself a subreaper; all descendants have
        # finite lifetimes and are reaped here, even after controller SIGKILL.
        code = r"""
import ctypes,os,signal,time,select,json
libc=ctypes.CDLL(None,use_errno=True)
assert libc.prctl(36,1,0,0,0)==0
r,w=os.pipe(); controller=os.fork()
if controller==0:
 os.close(r); assert libc.prctl(36,1,0,0,0)==0
 owner=os.getpid(); leader=os.fork()
 if leader==0:
  assert libc.prctl(1,signal.SIGKILL,0,0,0)==0 and os.getppid()==owner
  p=os.fork()
  if p==0:
   os.write(w,b'R'); time.sleep(.3); os.write(w,b'S'); os._exit(0)
  time.sleep(.6); os._exit(0)
 time.sleep(.8); os._exit(0)
os.close(w)
assert select.select([r],[],[],1)[0] and os.read(r,1)==b'R'
os.kill(controller,signal.SIGKILL)
assert select.select([r],[],[],1)[0] and os.read(r,1)==b'S'
os.close(r)
rows=[]; deadline=time.monotonic()+1
while time.monotonic()<deadline:
 try: p,s=os.waitpid(-1,os.WNOHANG)
 except ChildProcessError: break
 if p: rows.append(os.waitstatus_to_exitcode(s))
 else: time.sleep(.01)
else: raise RuntimeError('test cleanup exceeded deadline')
print(json.dumps(rows))
"""
        options={}
        if os.geteuid()==0:
            nobody=pwd.getpwnam('nobody');options=dict(user=nobody.pw_uid,group=nobody.pw_gid,extra_groups=[])
        result=subprocess.run([sys.executable,'-I','-S','-B','-c',code],capture_output=True,text=True,timeout=4,**options)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(sorted(json.loads(result.stdout)),[-9,-9,0])

    def run_namespace(self, mode):
        options={}
        if os.geteuid()==0:
            nobody=pwd.getpwnam('nobody');options=dict(user=nobody.pw_uid,group=nobody.pw_gid,extra_groups=[])
        code='import json,sys;sys.path.insert(0,sys.argv[1]);from attached_tree_supervisor import run_local_namespace_fixture;print(json.dumps(run_local_namespace_fixture(sys.argv[2])))'
        result=subprocess.run([sys.executable,'-I','-S','-B','-c',code,str(Path(__file__).resolve().parent),mode],capture_output=True,text=True,timeout=7,**options)
        self.assertEqual(result.returncode,0,result.stderr)
        row=json.loads(result.stdout)
        if not row.get('marker_observed') and row['state']!='namespace_fixture_observed':
            self.skipTest('Local unprivileged PID namespace unavailable: '+row['state'])
        self.assertEqual(row['state'],'namespace_fixture_observed',row)
        self.assertFalse(row['descendant_survival_marker'])
        self.assertTrue(row['local_waitable_children_exhausted'])
        self.assertFalse(row['build_authorized']);self.assertFalse(row['aggregate_resource_limits_verified'])
        self.assertFalse(row['process_tree_exit_verified'])
        return row

    def test_namespace_init_exit(self): self.run_namespace('exit')
    def test_namespace_outer_controller_death(self): self.assertTrue(self.run_namespace('controller_death')['outer_controller_killed'])

if __name__=='__main__': unittest.main()
