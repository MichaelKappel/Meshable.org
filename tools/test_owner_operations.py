"""Local fixture checks, not hosting or actual SDK execution."""
import fcntl
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'backend'))
from app.application.hosted_native_status import console_report, RECOVERY_IDENTITY
import run_sdk_setup, run_sdk_recovery, run_firmware_build, run_verify_site
from version import project_version, revision
VERSION, REV = project_version(), revision()

class ConsoleTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name); self.base=self.root/'meshable-private'/'hosted-native'; self.base.parent.mkdir(mode=0o700);self.base.mkdir(mode=0o700)
        self.rev='d'*64
    def put(self,slot,name,row):
        p=self.base/slot;p.mkdir(mode=0o700,exist_ok=True);f=p/name;f.write_text(json.dumps(row));f.chmod(0o600)
    def prior(self):
        for stage in ('started','sdk-acquisition','sdk-pin','sdk-install'):
            self.put('setup','stage-'+stage+'.json',dict(identity=RECOVERY_IDENTITY,stage=stage))
        self.put('setup','failure.json',dict(identity=RECOVERY_IDENTITY,state='failed',stage='sdk-install',exit_code=1,unreviewed='RAW_PRIVATE'))
    def report(self): return console_report(self.root,self.rev)
    def test_new_and_prior_failure(self):
        self.assertEqual(self.report()['next_entry'],'run_sdk_setup.py');self.prior();r=self.report();self.assertEqual(r['next_entry'],'run_sdk_recovery.py');self.assertNotIn('RAW_PRIVATE',json.dumps(r));self.assertFalse(r['build_authorized'])
        (self.base/'setup-recovery').mkdir(mode=0o700);self.assertIsNone(self.report()['next_entry'])
    def test_lock(self):
        self.prior();fd=os.open(self.base,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB);self.assertIsNone(self.report()['next_entry'])
        finally: os.close(fd)
    def test_pending_update_inhibits_recommendations(self):
        self.prior(); (self.base.parent/'update-transaction').mkdir(mode=0o700)
        r=self.report();self.assertIsNone(r['next_entry'])
        self.assertEqual(r['source_update'],{'state':'pending_owner_review'})
        self.assertFalse(r['build_authorized'])
        self.assertIn('do not start a build',r['next_action'])
    def test_bad_record(self):
        self.prior();(self.base/'setup/failure.json').chmod(0o644);self.assertIsNone(self.report()['next_entry'])
    def test_receipt(self):
        identity=[self.rev,'e'*64];self.put('setup','stage-started.json',dict(identity=identity,stage='started'))
        self.put('setup','result.json',dict(identity=identity,state='setup-complete'))
        self.assertIsNone(self.report()['next_entry'])
        self.put('setup','result.json',dict(identity=identity,state='setup-complete',sdk_commit='880a203ae603d08a94d06aa01e0d6761958e5e9e',observation={'fixture':True}))
        self.assertEqual(self.report()['next_entry'],'run_firmware_build.py')
        self.put('setup','failure.json',dict(identity=identity,state='failed',stage='sdk-install'))
        self.assertIsNone(self.report()['next_entry'])
    def test_wrappers(self):
        for module,op in ((run_sdk_setup,'setup'),(run_sdk_recovery,'recover-setup'),(run_firmware_build,'build-current')):
            with patch('sys.argv',['entry']),patch('run_hosted_native.main',return_value=0) as run:
                self.assertEqual(module.main(),0);run.assert_called_once_with([op])
            with patch('sys.argv',['entry','build']),patch('run_hosted_native.main') as run:
                self.assertEqual(module.main(),2);run.assert_not_called()
    def test_deploy_reconciles_only_missing_current_build(self):
        expected={'project_version':VERSION,'build_id':self.rev}
        eligible={'current_build':{'state':'not_started'},'operation_lock':'free_at_observation',
                  'source_update':{'state':'not_observed'},'next_entry':'run_firmware_build.py'}
        with patch('app.deployment.read_expected',return_value=expected), patch(
                'app.application.hosted_native_status.console_report',return_value=eligible), patch(
                'run_verify_site._build_revision',return_value=0) as run:
            self.assertEqual(run_verify_site.ensure_current_build(self.root),0)
            run.assert_called_once_with(self.root,REV,quiet=False)
        for state in ('active','failed','interrupted','candidate-review-pending','source_mismatch','unavailable'):
            with patch('app.deployment.read_expected',return_value=expected), patch(
                    'app.application.hosted_native_status.console_report',return_value=dict(eligible,current_build={'state':state})), patch(
                    'run_verify_site._build_revision') as run:
                self.assertEqual(run_verify_site.ensure_current_build(self.root),0);run.assert_not_called()
        for change in ({'experimental_available':True},{'operation_lock':'held'},
                       {'source_update':{'state':'pending_owner_review'}},{'next_entry':None}):
            with patch('app.deployment.read_expected',return_value=expected), patch(
                    'app.application.hosted_native_status.console_report',return_value=dict(eligible,**change)), patch(
                    'run_verify_site._build_revision') as run:
                self.assertEqual(run_verify_site.ensure_current_build(self.root),0);run.assert_not_called()

    def test_scheduled_future_version_and_no_repeat(self):
        expected={'project_version':VERSION,'build_id':self.rev}
        eligible={'current_build':{'state':'not_started'},'operation_lock':'free_at_observation',
                  'source_update':{'state':'not_observed'},'next_entry':'run_firmware_build.py'}
        with patch('app.deployment.read_expected',return_value=expected), patch(
                'app.application.hosted_native_status.console_report',return_value=eligible) as report, patch(
                'run_verify_site._verify_live',return_value=0) as verify, patch(
                'run_verify_site._build_revision',return_value=0) as run:
            self.assertEqual(run_verify_site.ensure_current_build(self.root,scheduled=True),0)
            verify.assert_called_once_with(self.root,quiet=True)
            run.assert_called_once_with(self.root,REV,quiet=True)
            for mock in (report,verify,run): mock.reset_mock()
            (self.base/('build-' + REV)).mkdir(mode=0o700)
            self.assertEqual(run_verify_site.ensure_current_build(self.root,scheduled=True),0)
            report.assert_not_called();verify.assert_not_called();run.assert_not_called()
            (self.base/('build-' + REV)).rmdir()
            (self.base.parent/'update-transaction').mkdir(mode=0o700)
            self.assertEqual(run_verify_site.ensure_current_build(self.root,scheduled=True),0)
            report.assert_not_called();verify.assert_not_called();run.assert_not_called()

    def test_scheduled_deployment_identity_gate(self):
        expected={'project_version':VERSION,'build_id':self.rev}
        eligible={'current_build':{'state':'not_started'},'operation_lock':'free_at_observation',
                  'source_update':{'state':'not_observed'},'next_entry':'run_firmware_build.py'}
        with patch('app.deployment.read_expected',return_value=expected), patch(
                'app.application.hosted_native_status.console_report',return_value=eligible), patch(
                'run_verify_site._verify_live',return_value=1), patch(
                'run_verify_site._build_revision') as run:
            self.assertEqual(run_verify_site.ensure_current_build(self.root,scheduled=True),1)
            run.assert_not_called()
        with patch('app.deployment.read_expected',side_effect=[expected,dict(expected,build_id='f'*64)]), patch(
                'app.application.hosted_native_status.console_report',return_value=eligible), patch(
                'run_verify_site._verify_live',return_value=0), patch('run_verify_site._build_revision') as run:
            self.assertEqual(run_verify_site.ensure_current_build(self.root,scheduled=True),1)
            run.assert_not_called()

    def test_owner_report(self):
        from app.interfaces import admin,owner_access
        env={'PATH_INFO':'/admin/api/hosted-native-report','REQUEST_METHOD':'GET','wsgi.url_scheme':'https'}
        with patch.object(admin,'candidate_root',return_value=self.root),patch.object(admin,'configured_dir',return_value=self.base.parent),patch.object(owner_access,'authorized',return_value=True):
            code,_,body,headers=admin.handle(env,'',build_accepted=lambda:True,build_id=self.rev)
            self.assertEqual(code,'200 OK');self.assertFalse(json.loads(body)['flashing_enabled']);self.assertIn(('Content-Disposition','attachment; filename=meshable-build-report.json'),headers)
            env['REQUEST_METHOD']='POST';self.assertNotEqual(admin.handle(env,'',build_accepted=lambda:True,build_id=self.rev)[0],'200 OK')
        with patch.object(admin,'configured_dir',return_value=self.base.parent),patch.object(owner_access,'authorized',return_value=False):
            env['REQUEST_METHOD']='GET';self.assertNotEqual(admin.handle(env,'',build_accepted=lambda:True,build_id=self.rev)[0],'200 OK')
if __name__=='__main__':unittest.main()
