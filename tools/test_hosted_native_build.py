"""Controlled local fixtures: no upstream acquisition or target compilation."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'backend'))
import hosted_native_build as controller
from hosted_native_paths import hosted_base, hosted_work
from hosted_native_process import capture, append_log
from app.application.hosted_native_status import status
from build_native_idf import SDK_COMMIT

IDENTITY=('a'*64,'b'*64)
OBSERVATION={'sdk_submodules':'fixture','sdk_tools_sha256':'c'*64}


class ProcessTests(unittest.TestCase):
    def test_real_foreground_streams_and_exit(self):
        result=capture([sys.executable,'-c','import sys;print("out");print("err",file=sys.stderr);sys.exit(7)'])
        self.assertEqual((result.returncode,result.stdout,result.stderr),(7,b'out\n',b'err\n'))
        with self.assertRaises(subprocess.CalledProcessError): result.check_returncode()

    def test_output_bound_and_timeout(self):
        with self.assertRaisesRegex(ValueError,'output limit'):
            capture([sys.executable,'-c','print("x"*10000)'],limit=100)
        with self.assertRaises(subprocess.TimeoutExpired):
            capture([sys.executable,'-c','import time;time.sleep(10)'],timeout=.1)

    def test_log_cap(self):
        with tempfile.TemporaryDirectory() as t, patch('hosted_native_process.LOG_LIMIT',10):
            log=Path(t)/'log'; append_log(log,b'123456')
            with self.assertRaises(ValueError): append_log(log,b'78901')
            self.assertEqual(log.read_bytes(),b'1234567890')


@unittest.skipUnless(sys.platform=='linux' and os.geteuid()!=0,'Unprivileged Linux fixture required')
class HostedControllerTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name).resolve();(self.root/'meshable-private').mkdir(mode=0o700)
        for key,value in [('ROOT',self.root),('source_identity',lambda: IDENTITY),
                          ('nested_protection',lambda slot: True),
                          ('sdk_observation',lambda *args: OBSERVATION)]:
            p=patch.object(controller,key,value);p.start();self.addCleanup(p.stop)
        self.base=self.root/'meshable-private/hosted-native'
        self.calls=[]

    def stage(self,work,name,args,env,**kwargs):
        self.calls.append(name)
        for k in ('HOME','TMPDIR','IDF_TOOLS_PATH','PIP_CACHE_DIR','XDG_CACHE_HOME'):
            self.assertTrue(Path(env[k]).is_relative_to(self.base/'setup'))
        self.assertEqual(Path(env['PATH'].split(os.pathsep)[0]),controller.base_python_path().parent)
        self.assertNotIn('BASH_ENV',env);self.assertNotIn('IDF_PATH',env)
        if name=='sdk-acquisition': (work/'esp-idf').mkdir(mode=0o700)

    def setup_ok(self):
        with patch.object(controller,'stage',self.stage):
            self.assertEqual(controller.run('setup',authorized=True,protection=lambda: True)['state'],'setup-complete')
        self.assertEqual(self.calls,['sdk-acquisition','sdk-install'])

    def test_explicit_authority_and_denial_before_acquisition(self):
        with patch.object(controller,'stage') as stage:
            for op in ('setup','build','shell'):
                with self.assertRaises(ValueError): controller.run(op)
            with self.assertRaises(ValueError): controller.run('setup',authorized=True,protection=lambda:False)
            self.assertFalse(self.base.exists());stage.assert_not_called()

    def test_setup_then_compile_result_and_no_replay(self):
        self.setup_ok()
        self.assertEqual(status(self.root,IDENTITY[0])['setup']['state'],'setup-complete')
        with self.assertRaises(FileExistsError): controller.run('setup',authorized=True,protection=lambda:True)
        def workshop(work,**kw):
            self.assertEqual(work,self.base/'build');self.assertTrue(kw['hosted']);self.assertTrue(kw['candidate'])
            self.assertEqual(kw['sdk'],self.base/'setup/esp-idf');self.assertFalse(any(work.iterdir()))
            for stage in ('source-inventory','sdk-pin','preflight','first','second','repeat-comparison','offline-inspection','public-summary','private-candidate','final-consistency'):
                kw['on_stage'](stage)
                self.assertEqual(status(self.root,IDENTITY[0])['build'],{'state':'active','stage':stage})
            return {'status':'complete','source_inventory_sha256':IDENTITY[1]}
        with patch.object(controller,'workshop',workshop):
            result=controller.run('build',authorized=True,protection=lambda:True)
        self.assertEqual(result['state'],'candidate-review-pending');self.assertFalse(result['flashing_enabled'])
        self.assertEqual(status(self.root,IDENTITY[0])['build'],{'state':'candidate-review-pending'})
        self.assertEqual(status(self.root,'c'*64)['build'],{'state':'source_mismatch'})
        with self.assertRaises(FileExistsError): controller.run('build',authorized=True,protection=lambda:True)

    def failed_install(self):
        def failing(work,name,args,env,**kwargs):
            self.stage(work,name,args,env,**kwargs)
            if name=='sdk-install': raise subprocess.CalledProcessError(1,args)
        with patch.object(controller,'stage',failing),patch.object(controller,'RECOVERY_IDENTITY',IDENTITY):
            with self.assertRaises(subprocess.CalledProcessError):
                controller.run('setup',authorized=True,protection=lambda:True)
        self.calls.clear()

    def test_recover_install_and_preserve_failure(self):
        self.failed_install()
        old=(self.base/'setup/failure.json').read_bytes()
        current=('d'*64,'e'*64)
        source=patch.object(controller,'source_identity',return_value=current); source.start(); self.addCleanup(source.stop)
        with patch.object(controller,'stage',self.stage),patch.object(controller,'RECOVERY_IDENTITY',IDENTITY):
            self.assertEqual(controller.run('recover-setup',authorized=True,protection=lambda:True)['state'],'setup-complete')
            self.assertEqual(self.calls,['sdk-install'])
            self.assertEqual((self.base/'setup/failure.json').read_bytes(),old)
            self.assertEqual(status(self.root,current[0])['setup']['state'],'setup-complete')
            with self.assertRaises(ValueError): controller.run('recover-setup',authorized=True,protection=lambda:True)
        def workshop(work,**kw):
            self.assertEqual(kw['sdk'],self.base/'setup/esp-idf')
            kw['on_stage']('preflight')
            return {'source_inventory_sha256':current[1]}
        with patch.object(controller,'workshop',workshop):
            self.assertEqual(controller.run('build',authorized=True,protection=lambda:True)['state'],'candidate-review-pending')
        self.assertEqual(status(self.root,current[0])['build']['state'],'candidate-review-pending')

    def test_recover_reject_wrong_prior_and_sdk(self):
        self.failed_install()
        with patch.object(controller,'stage') as stage:
            with self.assertRaises(ValueError): controller.run('recover-setup',authorized=True,protection=lambda:True)
            stage.assert_not_called()
        with patch.object(controller,'RECOVERY_IDENTITY',IDENTITY),patch.object(controller,'sdk_observation',side_effect=ValueError('wrong pin')),patch.object(controller,'stage') as stage:
            with self.assertRaises(ValueError): controller.run('recover-setup',authorized=True,protection=lambda:True)
            stage.assert_not_called()
        self.assertEqual(status(self.root,IDENTITY[0])['setup'],{'state':'failed','stage':'sdk-pin'})

    def test_setup_pin_error_preserved(self):
        with patch.object(controller,'stage',self.stage),patch.object(controller,'sdk_observation',side_effect=ValueError('wrong pin')):
            with self.assertRaises(ValueError): controller.run('setup',authorized=True,protection=lambda:True)
        self.assertEqual(self.calls,['sdk-acquisition'])
        self.assertEqual(status(self.root,IDENTITY[0])['setup'],{'state':'failed','stage':'sdk-pin'})
        with self.assertRaises(FileNotFoundError): controller.run('build',authorized=True,protection=lambda:True)

    def test_interrupt_and_concurrent_invocation(self):
        self.setup_ok()
        with controller.exclusive(self.base):
            with self.assertRaises(BlockingIOError): controller.run('build',authorized=True,protection=lambda:True)
        def interrupted(work,**kw):
            kw['on_stage']('preflight');raise KeyboardInterrupt
        with patch.object(controller,'workshop',interrupted):
            with self.assertRaises(KeyboardInterrupt): controller.run('build',authorized=True,protection=lambda:True)
        self.assertEqual(status(self.root,IDENTITY[0])['build'],{'state':'interrupted','stage':'preflight'})
        with self.assertRaises(FileExistsError): controller.run('build',authorized=True,protection=lambda:True)

    def test_reject_source_drift_and_wrong_sdk(self):
        self.setup_ok()
        with patch.object(controller,'source_identity',return_value=('d'*64,IDENTITY[1])):
            with self.assertRaisesRegex(ValueError,'Setup receipt'): controller.run('build',authorized=True,protection=lambda:True)
        self.assertFalse((self.base/'build').exists())
        with patch.object(controller,'sdk_observation',return_value={'changed':True}):
            with self.assertRaisesRegex(ValueError,'differs'): controller.run('build',authorized=True,protection=lambda:True)
        self.assertEqual(status(self.root,IDENTITY[0])['build']['state'],'failed')

    def test_wrong_private_paths_symlink_and_permissions(self):
        self.base.mkdir(mode=0o700);(self.base/'build').mkdir(mode=0o700)
        leaf=self.base/'build/first';leaf.mkdir(mode=0o700)
        self.assertEqual(hosted_work(self.root,leaf,leaf='first'),leaf)
        with self.assertRaises(ValueError):hosted_work(self.root,self.root,leaf='first')
        leaf.chmod(0o755)
        with self.assertRaises(ValueError):hosted_work(self.root,leaf,leaf='first')
        leaf.rmdir();leaf.symlink_to(self.root, target_is_directory=True)
        with self.assertRaises(ValueError):hosted_work(self.root,leaf,leaf='first')

    def test_owner_status_route_read_only(self):
        from app.interfaces import admin
        from app.interfaces import owner_access
        env={'PATH_INFO':'/admin/api/hosted-native-status','REQUEST_METHOD':'GET','wsgi.url_scheme':'https'}
        with patch.object(admin,'candidate_root',return_value=self.root),patch.object(admin,'configured_dir',return_value=self.root/'meshable-private'),patch.object(owner_access,'authorized',return_value=True):
            code,_,body,_=admin.handle(env,'',build_accepted=lambda:True,build_id=IDENTITY[0])
            self.assertEqual(code,'200 OK');self.assertEqual(json.loads(body)['build'],{'state':'not_started'})
            env['REQUEST_METHOD']='POST'
            code,_,_,_=admin.handle(env,'',build_accepted=lambda:True,build_id=IDENTITY[0]);self.assertNotEqual(code,'200 OK')
        with patch.object(admin,'configured_dir',return_value=self.root/'meshable-private'),patch.object(owner_access,'authorized',return_value=False):
            env['REQUEST_METHOD']='GET';code,_,_,_=admin.handle(env,'',build_accepted=lambda:True,build_id=IDENTITY[0]);self.assertNotEqual(code,'200 OK')

if __name__=='__main__': unittest.main()

class RecoveryBuildTests(HostedControllerTests):
    def test_exact_failed_build_recovery(self):
        import hashlib
        from app.application import hosted_native_status as status_module
        self.setup_ok()
        setup=self.base/'setup'; records=self.base/'setup-recovery';records.mkdir(mode=0o700)
        # Model actual prior successful setup-recovery receipt and failed build.
        import shutil
        shutil.copy2(setup/'result.json',records/'result.json')
        build=self.base/'build';build.mkdir(mode=0o700)
        controller.write_record(build/'failure.json',dict(identity=list(IDENTITY),state='failed',stage='first',exit_code=1))
        for stage in ('started','source-inventory','sdk-pin','preflight','first'):
            controller.write_record(records/('build-stage-'+stage+'.json'),dict(identity=list(IDENTITY),stage=stage))
        for record in [*records.glob('*.json'),build/'failure.json']: record.chmod(0o600)
        log=build/'first.log';log.write_bytes(b'fixture failure');log.chmod(0o600)
        current=('d'*64,'e'*64)
        def workshop(work,**kw):
            self.assertEqual(work,self.base/'build-recovery');self.assertFalse(any(work.iterdir()))
            kw['on_stage']('first');return {'source_inventory_sha256':current[1]}
        with patch.object(status_module,'V185_BUILD_IDENTITY',IDENTITY),patch.object(status_module,'V185_FAILURE_LOG_SHA256',hashlib.sha256(log.read_bytes()).hexdigest()),patch.object(controller,'source_identity',return_value=current),patch.object(controller,'workshop',workshop):
            self.assertEqual(controller.run('recover-build',authorized=True,protection=lambda:True)['state'],'candidate-review-pending')
            self.assertEqual(status(self.root,current[0])['build']['state'],'candidate-review-pending')
            with self.assertRaises(FileExistsError):controller.run('recover-build',authorized=True,protection=lambda:True)
            self.assertEqual(log.read_bytes(),b'fixture failure')
