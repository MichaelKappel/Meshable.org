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

class V190BuildTests(HostedControllerTests):
    def test_new_slot_preserves_old_evidence_and_saved_result(self):
        import hashlib
        from app.application import hosted_native_status as view
        self.setup_ok()
        records=self.base/'setup-recovery';records.mkdir(mode=0o700)
        prior=self.base/'inspection-recovery';prior.mkdir(mode=0o700)
        old_work=self.base/'build-recovery';old_work.mkdir(mode=0o700)
        old=old_work/'sentinel';old.write_bytes(b'old firmware preserved')
        row=dict(view.V188_RESULT,identity=list(view.V188_IDENTITY),state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
        old_umask=os.umask(0o077);self.addCleanup(os.umask,old_umask)
        controller.write_record(prior/'result.json',row)
        original=(prior/'result.json').read_bytes()
        def workshop(work,**kw):
            self.assertEqual(work,self.base/'build-v190');self.assertFalse(any(work.iterdir()))
            for stage in view.BUILD_STAGES[1:]: kw['on_stage'](stage)
            self.assertEqual(view.v190_build_status(self.base,IDENTITY[0],active=True)['state'],'active')
            def data(name):
                p=work/name;p.parent.mkdir(mode=0o700,exist_ok=True);p.write_bytes(name.encode());return hashlib.sha256(name.encode()).hexdigest()
            return dict(status='complete',sdk_commit=SDK_COMMIT,source_inventory_sha256=IDENTITY[1],
                        candidate_sha256=data('candidate/meshable-candidate.zip'),
                        receipt_sha256=[data(n+'/native-receipt.json') for n in ('first','second')],
                        inspection_sha256=[data(n+'/offline-inspection.json') for n in ('first','second')],
                        preflight_tools_sha256=data('preflight/preflight-tools.json'),summary_sha256=data('summary.json'))
        with patch.object(controller,'build_recovery_source',return_value={'observation':OBSERVATION}),patch.object(view,'checked_candidate_result') as checked,patch('app.deployment.read_expected',return_value={'project_version':'0.1.190','build_id':IDENTITY[0]}),patch.object(controller,'workshop',workshop):
            self.assertEqual(controller.run('build-v190',authorized=True,protection=lambda:True)['state'],'candidate-review-pending')
            checked.assert_called_once_with(old_work,prior,row)
            self.assertEqual(view.v190_build_status(self.base,IDENTITY[0],active=False)['state'],'candidate-review-pending')
            self.assertEqual(view.v190_build_status(self.base,'e'*64,active=False)['state'],'source_mismatch')
            with self.assertRaises(FileExistsError): controller.run('build-v190',authorized=True,protection=lambda:True)
            self.assertEqual((prior/'result.json').read_bytes(),original);self.assertEqual(old.read_bytes(),b'old firmware preserved')
            (self.base/'build-v190/candidate/meshable-candidate.zip').write_bytes(b'tampered')
            with self.assertRaisesRegex(ValueError,'digest mismatch'):view.v190_build_status(self.base,IDENTITY[0],active=False)

    def test_new_build_wrong_version_and_missing_historical_evidence(self):
        self.setup_ok();(self.base/'setup-recovery').mkdir(mode=0o700)
        with patch.object(controller,'build_recovery_source',return_value={'observation':OBSERVATION}),patch.object(controller,'workshop') as workshop:
            with patch('app.deployment.read_expected',return_value={'project_version':'0.1.191','build_id':IDENTITY[0]}):
                with self.assertRaisesRegex(ValueError,'restricted to v190'):controller.run('build-v190',authorized=True,protection=lambda:True)
            with patch('app.deployment.read_expected',return_value={'project_version':'0.1.190','build_id':IDENTITY[0]}):
                with self.assertRaises(FileNotFoundError):controller.run('build-v190',authorized=True,protection=lambda:True)
            workshop.assert_not_called();self.assertFalse((self.base/'build-v190').exists())

    def test_v191_slot_preserves_v190_and_original_evidence(self):
        import hashlib
        from app.application import hosted_native_status as view
        self.setup_ok()
        records=self.base/'setup-recovery';records.mkdir(mode=0o700)
        prior=self.base/'inspection-recovery';prior.mkdir(mode=0o700)
        old_work=self.base/'build-recovery';old_work.mkdir(mode=0o700)
        old=old_work/'sentinel';old.write_bytes(b'old firmware preserved')
        v190=self.base/'build-v190';v190.mkdir(mode=0o700);prior190=v190/'sentinel';prior190.write_bytes(b'v190 evidence')
        row=dict(view.V188_RESULT,identity=list(view.V188_IDENTITY),state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
        old_umask=os.umask(0o077);self.addCleanup(os.umask,old_umask)
        controller.write_record(prior/'result.json',row)
        original=(prior/'result.json').read_bytes()
        def workshop(work,**kw):
            self.assertEqual(work,self.base/'build-v191');self.assertFalse(any(work.iterdir()))
            for stage in view.BUILD_STAGES[1:]: kw['on_stage'](stage)
            self.assertEqual(view.revision_build_status(self.base,IDENTITY[0],active=True,revision="v191")['state'],'active')
            def data(name):
                p=work/name;p.parent.mkdir(mode=0o700,exist_ok=True);p.write_bytes(name.encode());return hashlib.sha256(name.encode()).hexdigest()
            return dict(status='complete',sdk_commit=SDK_COMMIT,source_inventory_sha256=IDENTITY[1],
                        candidate_sha256=data('candidate/meshable-candidate.zip'),
                        receipt_sha256=[data(n+'/native-receipt.json') for n in ('first','second')],
                        inspection_sha256=[data(n+'/offline-inspection.json') for n in ('first','second')],
                        preflight_tools_sha256=data('preflight/preflight-tools.json'),summary_sha256=data('summary.json'))
        with patch.object(controller,'build_recovery_source',return_value={'observation':OBSERVATION}),patch.object(view,'checked_candidate_result') as checked,patch('app.deployment.read_expected',return_value={'project_version':'0.1.191','build_id':IDENTITY[0]}),patch.object(controller,'workshop',workshop):
            self.assertEqual(controller.run('build-v191',authorized=True,protection=lambda:True)['state'],'candidate-review-pending')
            checked.assert_called_once_with(old_work,prior,row)
            self.assertEqual(prior190.read_bytes(),b'v190 evidence')
            self.assertEqual(view.revision_build_status(self.base,IDENTITY[0],active=False,revision="v191")['state'],'candidate-review-pending')
            self.assertEqual(view.revision_build_status(self.base,'e'*64,active=False,revision='v191')['state'],'source_mismatch')
            with self.assertRaises(FileExistsError): controller.run('build-v191',authorized=True,protection=lambda:True)
            self.assertEqual((prior/'result.json').read_bytes(),original);self.assertEqual(old.read_bytes(),b'old firmware preserved')
            (self.base/'build-v191/candidate/meshable-candidate.zip').write_bytes(b'tampered')
            with self.assertRaisesRegex(ValueError,'digest mismatch'):view.revision_build_status(self.base,IDENTITY[0],active=False,revision="v191")


    def test_v192_slot_preserves_v190_and_original_evidence(self):
        import hashlib
        from app.application import hosted_native_status as view
        self.setup_ok()
        records=self.base/'setup-recovery';records.mkdir(mode=0o700)
        prior=self.base/'inspection-recovery';prior.mkdir(mode=0o700)
        old_work=self.base/'build-recovery';old_work.mkdir(mode=0o700)
        old=old_work/'sentinel';old.write_bytes(b'old firmware preserved')
        v190=self.base/'build-v190';v190.mkdir(mode=0o700);prior190=v190/'sentinel';prior190.write_bytes(b'v190 evidence')
        v191=self.base/'build-v191';v191.mkdir(mode=0o700);prior191=v191/'sentinel';prior191.write_bytes(b'v191 evidence')
        row=dict(view.V188_RESULT,identity=list(view.V188_IDENTITY),state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
        old_umask=os.umask(0o077);self.addCleanup(os.umask,old_umask)
        controller.write_record(prior/'result.json',row)
        original=(prior/'result.json').read_bytes()
        def workshop(work,**kw):
            self.assertEqual(work,self.base/'build-v192');self.assertFalse(any(work.iterdir()))
            for stage in view.BUILD_STAGES[1:]: kw['on_stage'](stage)
            self.assertEqual(view.revision_build_status(self.base,IDENTITY[0],active=True,revision="v192")['state'],'active')
            def data(name):
                p=work/name;p.parent.mkdir(mode=0o700,exist_ok=True);p.write_bytes(name.encode());return hashlib.sha256(name.encode()).hexdigest()
            return dict(status='complete',sdk_commit=SDK_COMMIT,source_inventory_sha256=IDENTITY[1],
                        candidate_sha256=data('candidate/meshable-candidate.zip'),
                        receipt_sha256=[data(n+'/native-receipt.json') for n in ('first','second')],
                        inspection_sha256=[data(n+'/offline-inspection.json') for n in ('first','second')],
                        preflight_tools_sha256=data('preflight/preflight-tools.json'),summary_sha256=data('summary.json'))
        with patch.object(controller,'build_recovery_source',return_value={'observation':OBSERVATION}),patch.object(view,'checked_candidate_result') as checked,patch('app.deployment.read_expected',return_value={'project_version':'0.1.192','build_id':IDENTITY[0]}),patch.object(controller,'workshop',workshop):
            self.assertEqual(controller.run('build-v192',authorized=True,protection=lambda:True)['state'],'candidate-review-pending')
            checked.assert_called_once_with(old_work,prior,row)
            self.assertEqual(prior190.read_bytes(),b'v190 evidence')
            self.assertEqual(prior191.read_bytes(),b'v191 evidence')
            self.assertEqual(view.revision_build_status(self.base,IDENTITY[0],active=False,revision="v192")['state'],'candidate-review-pending')
            self.assertEqual(view.revision_build_status(self.base,'e'*64,active=False,revision='v192')['state'],'source_mismatch')
            with self.assertRaises(FileExistsError): controller.run('build-v192',authorized=True,protection=lambda:True)
            self.assertEqual((prior/'result.json').read_bytes(),original);self.assertEqual(old.read_bytes(),b'old firmware preserved')
            (self.base/'build-v192/candidate/meshable-candidate.zip').write_bytes(b'tampered')
            with self.assertRaisesRegex(ValueError,'digest mismatch'):view.revision_build_status(self.base,IDENTITY[0],active=False,revision="v192")

    def test_v193_slot_preserves_v190_and_original_evidence(self):
        import hashlib
        from app.application import hosted_native_status as view
        self.setup_ok()
        records=self.base/'setup-recovery';records.mkdir(mode=0o700)
        prior=self.base/'inspection-recovery';prior.mkdir(mode=0o700)
        old_work=self.base/'build-recovery';old_work.mkdir(mode=0o700)
        old=old_work/'sentinel';old.write_bytes(b'old firmware preserved')
        v190=self.base/'build-v190';v190.mkdir(mode=0o700);prior190=v190/'sentinel';prior190.write_bytes(b'v190 evidence')
        v191=self.base/'build-v191';v191.mkdir(mode=0o700);prior191=v191/'sentinel';prior191.write_bytes(b'v191 evidence')
        row=dict(view.V188_RESULT,identity=list(view.V188_IDENTITY),state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
        old_umask=os.umask(0o077);self.addCleanup(os.umask,old_umask)
        controller.write_record(prior/'result.json',row)
        original=(prior/'result.json').read_bytes()
        v192=self.base/'build-v192';v192.mkdir(mode=0o700);prior192=v192/'sentinel';prior192.write_bytes(b'v192 evidence')
        def workshop(work,**kw):
            self.assertEqual(work,self.base/'build-v193');self.assertFalse(any(work.iterdir()))
            for stage in view.BUILD_STAGES[1:]: kw['on_stage'](stage)
            self.assertEqual(view.revision_build_status(self.base,IDENTITY[0],active=True,revision="v193")['state'],'active')
            def data(name):
                p=work/name;p.parent.mkdir(mode=0o700,exist_ok=True);p.write_bytes(name.encode());return hashlib.sha256(name.encode()).hexdigest()
            return dict(status='complete',sdk_commit=SDK_COMMIT,source_inventory_sha256=IDENTITY[1],
                        candidate_sha256=data('candidate/meshable-candidate.zip'),
                        receipt_sha256=[data(n+'/native-receipt.json') for n in ('first','second')],
                        inspection_sha256=[data(n+'/offline-inspection.json') for n in ('first','second')],
                        preflight_tools_sha256=data('preflight/preflight-tools.json'),summary_sha256=data('summary.json'))
        with patch.object(controller,'build_recovery_source',return_value={'observation':OBSERVATION}),patch.object(view,'checked_candidate_result') as checked,patch('app.deployment.read_expected',return_value={'project_version':'0.1.193','build_id':IDENTITY[0]}),patch.object(controller,'workshop',workshop):
            self.assertEqual(controller.run('build-v193',authorized=True,protection=lambda:True)['state'],'candidate-review-pending')
            checked.assert_called_once_with(old_work,prior,row)
            self.assertEqual(prior190.read_bytes(),b'v190 evidence')
            self.assertEqual(prior192.read_bytes(),b'v192 evidence')
            self.assertEqual(prior191.read_bytes(),b'v191 evidence')
            self.assertEqual(view.revision_build_status(self.base,IDENTITY[0],active=False,revision="v193")['state'],'candidate-review-pending')
            self.assertEqual(view.revision_build_status(self.base,'e'*64,active=False,revision='v193')['state'],'source_mismatch')
            with self.assertRaises(FileExistsError): controller.run('build-v193',authorized=True,protection=lambda:True)
            self.assertEqual((prior/'result.json').read_bytes(),original);self.assertEqual(old.read_bytes(),b'old firmware preserved')
            (self.base/'build-v193/candidate/meshable-candidate.zip').write_bytes(b'tampered')
            with self.assertRaisesRegex(ValueError,'digest mismatch'):view.revision_build_status(self.base,IDENTITY[0],active=False,revision="v193")



class CleanHostTests(HostedControllerTests):
    """v0.1.225: a host set up from scratch builds with only its own SDK setup."""
    NEW=('d'*64,'e'*64)

    def workshop(self, slot_name, identity):
        import hashlib
        from app.application import hosted_native_status as view
        def run(work,**kw):
            self.assertEqual(work,self.base/slot_name);self.assertFalse(any(work.iterdir()))
            self.assertEqual(kw['sdk'],self.base/'setup/esp-idf')
            for stage in view.BUILD_STAGES[1:]: kw['on_stage'](stage)
            def data(name):
                p=work/name;p.parent.mkdir(mode=0o700,exist_ok=True);p.write_bytes(name.encode());return hashlib.sha256(name.encode()).hexdigest()
            return dict(status='complete',sdk_commit=SDK_COMMIT,source_inventory_sha256=identity[1],
                        candidate_sha256=data('candidate/meshable-candidate.zip'),
                        receipt_sha256=[data(n+'/native-receipt.json') for n in ('first','second')],
                        inspection_sha256=[data(n+'/offline-inspection.json') for n in ('first','second')],
                        preflight_tools_sha256=data('preflight/preflight-tools.json'),summary_sha256=data('summary.json'))
        return run

    def build(self, operation, version, identity):
        with patch.object(controller,'source_identity',lambda: identity),\
             patch('app.deployment.read_expected',return_value={'project_version':version,'build_id':identity[0]}),\
             patch.object(controller,'workshop',self.workshop(operation,identity)),\
             patch('app.application.experimental_release.describe',return_value=None):
            return controller.run(operation,authorized=True,protection=lambda:True)

    def test_setup_then_versioned_builds_with_no_history(self):
        from app.application import hosted_native_status as view
        self.assertEqual(view.builder_setup_state(self.root),'builder_setup_required')
        self.setup_ok()
        self.assertIsNone(view.builder_setup_state(self.root))
        self.assertTrue(view.clean_host(self.base))
        # A later deployed version builds on the same setup.
        self.assertEqual(self.build('build-v225','0.1.225',self.NEW)['state'],'candidate-review-pending')
        self.assertEqual(view.revision_build_status(self.base,self.NEW[0],active=False,revision='v225')['state'],'candidate-review-pending')
        self.assertTrue((self.base/'setup/v225-stage-final-consistency.json').exists())
        self.assertEqual(self.build('build-deck-v225','0.1.225',self.NEW)['state'],'candidate-review-pending')
        self.assertEqual(view.revision_build_status(self.base,self.NEW[0],active=False,revision='deck-v225')['state'],'candidate-review-pending')
        with self.assertRaises(FileExistsError): self.build('build-v225','0.1.225',self.NEW)
        self.assertTrue(view.clean_host(self.base))

    def test_clean_host_refusals(self):
        from app.application import hosted_native_status as view
        with patch('app.deployment.read_expected',return_value={'project_version':'0.1.225','build_id':IDENTITY[0]}),patch.object(controller,'workshop') as workshop:
            with self.assertRaises(FileNotFoundError):   # no setup yet
                controller.run('build-v225',authorized=True,protection=lambda:True)
            self.setup_ok()
            with self.assertRaisesRegex(ValueError,'restricted to v226'):
                controller.run('build-v226',authorized=True,protection=lambda:True)
            with patch.object(controller,'nested_protection',lambda slot: False):
                with self.assertRaisesRegex(ValueError,'protection not verified'):
                    controller.run('build-v225',authorized=True,protection=lambda:True)
            receipt=self.base/'setup/result.json'
            saved=receipt.read_bytes()
            old_umask=os.umask(0o077);self.addCleanup(os.umask,old_umask)
            for broken in ({'state':'failed'},{'sdk_commit':'f'*40},{'observation':{}},{'recovered_from':['x','y']}):
                receipt.chmod(0o600);receipt.unlink()
                controller.write_record(receipt,dict(json.loads(saved),**broken))
                with self.assertRaisesRegex(ValueError,'Fresh setup receipt'):
                    controller.run('build-v225',authorized=True,protection=lambda:True)
            receipt.unlink();controller.write_record(receipt,json.loads(saved))
            (self.base/'setup/stage-sdk-pin.json').unlink()
            with self.assertRaises(FileNotFoundError):
                controller.run('build-v225',authorized=True,protection=lambda:True)
            workshop.assert_not_called()
            self.assertFalse(any(p.name.startswith('build-v') for p in self.base.iterdir()))
            self.assertEqual(view.builder_setup_state(self.root),None)  # stage gap is reported elsewhere

    def test_history_slot_keeps_original_rules(self):
        from app.application import hosted_native_status as view
        self.setup_ok();(self.base/'setup-recovery').mkdir(mode=0o700)
        self.assertFalse(view.clean_host(self.base))
        with self.assertRaises((ValueError,FileNotFoundError)):
            self.build('build-v225','0.1.225',IDENTITY)
        self.assertFalse((self.base/'build-v225').exists())
        self.assertIsNone(view.builder_setup_state(self.root))

    def test_setup_states_and_owner_console(self):
        from app.application import hosted_native_status as view
        self.base.mkdir(mode=0o700)
        self.assertEqual(view.builder_setup_state(self.root),'builder_setup_required')
        (self.base/'setup').mkdir(mode=0o700)
        self.assertEqual(view.builder_setup_state(self.root),'builder_setup_interrupted')
        import fcntl
        fd=os.open(self.base,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX)
            # A separate open file description sees the lock as held.
            self.assertEqual(view.builder_setup_state(self.root),'builder_setup_running')
        finally: os.close(fd)
        (self.base/'setup/failure.json').write_text('{}')
        self.assertEqual(view.builder_setup_state(self.root),'builder_setup_failed')
        (self.base/'setup/failure.json').unlink();(self.base/'setup').rmdir()
        self.setup_ok()
        expected={'project_version':'0.1.225','build_id':self.NEW[0]}
        with patch('app.deployment.read_expected',return_value=expected):
            report=view.console_report(self.root,self.NEW[0])
            self.assertEqual((report['next_entry'],report['current_build']['state'],report['operation_lock']),
                             ('run_firmware_build.py','not_started','free_at_observation'))
            self.assertEqual(report['setup'],{'state':'setup-complete'})
            self.assertEqual(view.console_report(self.root,self.NEW[0],deck=True)['next_entry'],'run_firmware_build.py')
        self.build('build-v225','0.1.225',self.NEW)
        with patch('app.deployment.read_expected',return_value=expected),\
             patch('app.application.experimental_release.current',return_value=None):
            report=view.console_report(self.root,self.NEW[0])
            self.assertIsNone(report['next_entry'])
            self.assertEqual(report['current_build']['state'],'candidate-review-pending')
            self.assertFalse(report['experimental_available'])

    def test_public_status_reports_setup_reason(self):
        from app.interfaces import admin
        expected={'project_version':'0.1.225','build_id':self.NEW[0]}
        with patch.object(admin,'candidate_root',lambda: self.root),patch('app.deployment.read_expected',return_value=expected):
            row=admin.public_firmware_status(build_id=self.NEW[0],offer=lambda: None)
            self.assertEqual((row['state'],row['reason'],row['version']),('not_ready','builder_setup_required','0.1.225'))
            self.setup_ok()
            row=admin.public_firmware_status(build_id=self.NEW[0],offer=lambda: None)
            self.assertEqual((row['state'],row['reason']),('not_started',None))
            self.build('build-v225','0.1.225',self.NEW)
            row=admin.public_firmware_status(build_id=self.NEW[0],offer=lambda: None)
            self.assertEqual((row['state'],row['reason']),('built_not_installable','runtime_not_eligible'))
            self.assertEqual(admin.public_firmware_status(build_id=self.NEW[0],offer=lambda: object())['state'],'available')


class FailureDiagnosisTests(CleanHostTests):
    """v0.1.228: a failed stage names its cause from its own private logs."""
    def failing(self, build_log, stage_log=b'Native compile failed or blocked: Command returned 1\n'):
        import subprocess
        def run(work,**kw):
            for name in ('source-inventory','sdk-pin','preflight','first'): kw['on_stage'](name)
            (work/'first').mkdir(mode=0o700)
            (work/'first'/'build.log').write_bytes(build_log)
            (work/'first.log').write_bytes(b'COMMAND ["python"]\nSTDERR:\n'+stage_log)
            raise subprocess.CalledProcessError(1,'build_native_idf.py')
        return run

    def fail(self, build_log, version='0.1.228', identity=None):
        identity=identity or self.NEW
        self.setup_ok()
        import subprocess
        with patch.object(controller,'source_identity',lambda: identity),\
             patch('app.deployment.read_expected',return_value={'project_version':version,'build_id':identity[0]}),\
             patch.object(controller,'workshop',self.failing(build_log)):
            with self.assertRaises(subprocess.CalledProcessError):
                controller.run('build-v'+version[-3:],authorized=True,protection=lambda:True)

    def test_killed_compiler_is_named_everywhere(self):
        from app.application import hosted_native_status as view
        from app.interfaces import admin
        log=(b'COMMAND ["cmake","--build"]\n[611/1104] Building CXX object main.cpp.obj\n'
             b'xtensa-esp32s3-elf-g++: fatal error: Killed signal terminated program cc1plus\n'
             b'compilation terminated.\nninja: build stopped: subcommand failed.\n'
             b'\x1b[31mFAILED: \x1b[0m /home/zuwnkmjtmp/meshable.org/meshable-private/x.obj\n'
             b'BLOCKED OR FAILED: Command returned non-zero exit status 1.\n')
        self.fail(log)
        row=view.revision_build_status(self.base,self.NEW[0],active=False,revision='v228')
        self.assertEqual((row['state'],row['stage'],row['reason_code']),('failed','first','compiler_killed'))
        self.assertIn('memory limit',row['reason_hint'])
        tail='\n'.join(row['log_tail'])
        self.assertIn('Killed signal terminated program cc1plus',tail)
        self.assertNotIn('zuwnkmjtmp',tail);self.assertNotIn('\x1b',tail)
        self.assertIn('~/meshable.org/meshable-private/x.obj',tail)
        self.assertIn('Native compile failed or blocked',' '.join(row['stage_output_tail']))
        expected={'project_version':'0.1.228','build_id':self.NEW[0]}
        with patch.object(admin,'candidate_root',lambda: self.root),patch('app.deployment.read_expected',return_value=expected):
            public=admin.public_firmware_status(build_id=self.NEW[0],offer=lambda: None)
        self.assertEqual((public['state'],public['stage'],public['reason']),('failed','first','compiler_killed'))
        self.assertNotIn('log_tail',public)

    def test_each_hosting_failure_class(self):
        from app.application import hosted_native_status as view
        cases=((b'cc1plus: out of memory allocating 65536 bytes\n','out_of_memory'),
               (b"ld: final link failed: No space left on device\n",'disk_full'),
               (b'BlockingIOError: [Errno 11] Resource temporarily unavailable\n','process_limit'),
               (b'FAILED: main.cpp.obj\nmain.cpp:3:1: error: expected ;\n','compile_error'),
               (b'FAILED: TimeoutExpired\n','tool_timeout'),
               (b'something else entirely\n',None))
        for text,reason in cases:
            with self.subTest(reason=reason):
                slot=self.root/('slot-'+str(reason));(slot/'first').mkdir(parents=True)
                (slot/'first'/'build.log').write_bytes(text)
                self.assertEqual(view.stage_diagnosis(slot,'first')['reason'],reason)
        self.assertIsNone(view.stage_diagnosis(self.root,'final-consistency'))

    def test_unknown_failure_stays_unclassified_and_bounded(self):
        from app.application import hosted_native_status as view
        self.fail(b'x'*200000+b'\n'+b'\n'.join(b'line %d'%i for i in range(100))+b'\n')
        row=view.revision_build_status(self.base,self.NEW[0],active=False,revision='v228')
        self.assertEqual(row['reason_code'],'unclassified')
        self.assertEqual(len(row['log_tail']),40);self.assertEqual(row['log_tail'][-1],'line 99')
        self.assertTrue(all(len(line)<=300 for line in row['log_tail']))
        link=self.base/'build-v228'/'first'/'build.log';link.unlink();link.symlink_to('/etc/passwd')
        row=view.revision_build_status(self.base,self.NEW[0],active=False,revision='v228')
        self.assertNotIn('root:',' '.join(row.get('log_tail',[])))
