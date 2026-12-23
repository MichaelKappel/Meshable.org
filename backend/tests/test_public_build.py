"""Public fixed missing-version request; local doubles, never native execution."""
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch, Mock
from wsgiref.util import setup_testing_defaults
import source_test_bootstrap
from app import create_app
from app.interfaces import admin
from app.interfaces.http import SOURCE_VERSION as VERSION  # one source: CMakeLists.txt
REV = 'v' + VERSION.rsplit('.', 1)[1]

class PublicBuildTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name)
        self.private=self.root/'meshable-private'; self.private.mkdir(mode=0o700)
        self.base=self.private/'hosted-native'; self.base.mkdir(mode=0o700)
        self.app=create_app()
        self.expected={'project_version':VERSION,'build_id':self.app.build_id}
        self.ready={'current_build':{'state':'not_started'},'operation_lock':'free_at_observation',
                    'source_update':{'state':'not_observed'},'next_entry':'run_firmware_build.py'}
        for patcher in (patch.object(admin,'candidate_root',return_value=self.root),
                        patch.object(admin,'configured_dir',return_value=self.private),
                        patch('app.deployment.read_expected',return_value=self.expected),
                        patch.object(self.app,'diagnostics_accepted',return_value=True),
                        patch.object(self.app,'experimental_release',return_value=None),
                        patch('app.application.hosted_native_status.console_report',return_value=self.ready),
                        # A host whose build tools are set up; setup itself is tested in tools/.
                        patch('app.application.hosted_native_status.builder_setup_state',return_value=None)):
            patcher.start();self.addCleanup(patcher.stop)
    def test_unset_host_reports_setup_reason_and_never_builds(self):
        with patch('app.application.hosted_native_status.builder_setup_state',return_value='builder_setup_required'):
            row=self.status()
            self.assertEqual((row['state'],row['reason'],row['version']),('not_ready','builder_setup_required',VERSION))
        self.assertFalse(any(self.base.iterdir()))
    def request(self,method='POST',origin='https://meshable.org',body=b'current',header='current-v1',query=''):
        env={};setup_testing_defaults(env)
        env.update(QUERY_STRING=query,PATH_INFO='/api/v1/ensure-firmware',REQUEST_METHOD=method,HTTP_HOST='meshable.org',
                   HTTP_ORIGIN=origin,HTTP_X_MESHABLE_BUILD=header,CONTENT_TYPE='application/octet-stream',
                   CONTENT_LENGTH=str(len(body)),**{'wsgi.url_scheme':'https','wsgi.input':io.BytesIO(body)})
        out=[];data=b''.join(self.app(env,lambda s,h:out.extend([s,h])))
        return out[0],json.loads(data)
    def status(self):
        env={};setup_testing_defaults(env)
        env.update(PATH_INFO='/api/v1/firmware-build',REQUEST_METHOD='GET',HTTP_HOST='meshable.org',**{'wsgi.url_scheme':'https'})
        out=[];data=b''.join(self.app(env,lambda status,headers:out.extend([status,headers])))
        self.assertEqual(out[0],'200 OK')
        return json.loads(data)
    def test_shared_clock_during_attached_build(self):
        from concurrent.futures import ThreadPoolExecutor
        from threading import Event
        entered=Event();finish=Event()
        def runner(*args,**kwargs):
            entered.set()
            if not finish.wait(5): raise RuntimeError('Test timed out')
            return Mock(returncode=0)
        self.assertEqual(self.status()['state'],'not_started')
        with patch.object(admin.subprocess,'run',side_effect=runner) as run, ThreadPoolExecutor(max_workers=1) as pool:
            future=pool.submit(self.request)
            try:
                self.assertTrue(entered.wait(5))
                one=self.status();two=self.status()
                self.assertEqual(one['state'],'in_progress')
                self.assertEqual(two['started_at_ms'],one['started_at_ms'])
                self.assertLessEqual(one['started_at_ms'],one['server_time_ms'])
                self.assertEqual(one['version'],VERSION)
                self.assertIsNone(one['ended_at_ms'])
                self.assertEqual(self.request()[1],{'state':'requested'})
                run.assert_called_once()
            finally: finish.set()
            self.assertEqual(future.result(5)[1],{'state':'recorded'})
        ended=self.status()
        self.assertEqual(ended['state'],'built_not_installable')
        self.assertEqual(ended['reason'],'no_verified_candidate')
        self.assertEqual(ended['started_at_ms'],one['started_at_ms'])
        self.assertGreaterEqual(ended['ended_at_ms'],ended['started_at_ms'])
    def test_web_failure_and_interrupted_claim(self):
        with patch.object(admin.subprocess,'run',return_value=Mock(returncode=1)):
            self.request()
        result=self.status()
        self.assertEqual(result['state'],'failed')
        self.assertIsNotNone(result['ended_at_ms'])
        (self.base/('web-build-' + REV)/'failed').unlink()
        self.assertEqual(self.status()['state'],'interrupted')
    def test_existing_foreground_slot_clock(self):
        import fcntl, os
        slot=self.base/('build-' + REV);slot.mkdir(mode=0o700)
        records=self.base/'setup-recovery';records.mkdir(mode=0o700)
        identity=[self.app.build_id,'a'*64]
        marker=records/(REV + '-stage-started.json')
        marker.write_text(json.dumps({'identity':identity,'stage':'started'}));marker.chmod(0o600)
        fd=os.open(self.base,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            active=self.status()
            self.assertEqual(active['state'],'in_progress')
            self.assertEqual(active['stage'],'started')
            step=records/(REV + '-stage-source-inventory.json')
            step.write_text(json.dumps({'identity':identity,'stage':'source-inventory','secret':'private'}))
            step.chmod(0o600)
            self.assertEqual(self.status()['stage'],'source-inventory')
            self.assertNotIn('secret',self.status())
            self.assertEqual(active['started_at_ms'],int(marker.stat().st_mtime*1000))
        finally: os.close(fd)
        self.assertEqual(self.status()['state'],'interrupted')
        terminal=slot/'failure.json'
        terminal.write_text(json.dumps({'identity':identity,'state':'failed','stage':'first','private_log':'DO NOT EXPOSE'}));terminal.chmod(0o600)
        done=self.status()
        self.assertEqual(done['state'],'failed')
        self.assertEqual(done['stage'],'first')
        self.assertEqual(done['started_at_ms'],active['started_at_ms'])
        self.assertNotIn('private_log',done)

    def test_terminal_result_explains_installer_blocker_without_private_fields(self):
        slot=self.base/('build-' + REV);slot.mkdir(mode=0o700)
        (self.base/'setup-recovery').mkdir(mode=0o700)
        terminal=slot/'result.json'
        row={'identity':[self.app.build_id,'a'*64],'state':'candidate-review-pending',
             'status':'complete','private_log':'do not expose'}
        terminal.write_text(json.dumps(row));terminal.chmod(0o600)
        report=self.status()
        self.assertEqual(report['state'],'built_not_installable')
        self.assertEqual(report['reason'],'runtime_not_eligible')
        self.assertNotIn('private_log',report)
        row['experimental_release']={'profile':'pager-runtime-lr1121-experimental-v1'}
        terminal.write_text(json.dumps(row))
        self.assertEqual(self.status()['reason'],'release_verification_failed')
        with patch.object(self.app,'experimental_release',return_value=('verified',)):
            report=self.status()
        self.assertEqual(report['state'],'available')
        self.assertIsNone(report['reason'])

    def test_public_status_never_starts_build(self):
        with patch.object(admin.subprocess,'run') as run:
            self.assertEqual(self.status()['state'],'not_started')
            run.assert_not_called()

    def test_public_exact_version_once_without_session(self):
        with patch.object(admin.subprocess,'run',return_value=Mock(returncode=0)) as run:
            self.assertEqual(self.request(),('200 OK',{'state':'recorded'}))
            self.assertTrue((self.base/('web-build-' + REV)).is_dir())
            args=run.call_args.args[0]
            self.assertEqual(args[-2:],[str(self.root/'backend/run_hosted_native.py'),'build-' + REV])
            self.assertEqual(self.request(),('200 OK',{'state':'requested'}))
            run.assert_called_once()
    def test_simultaneous_requests_claim_once(self):
        from concurrent.futures import ThreadPoolExecutor
        from threading import Barrier
        barrier=Barrier(2)
        def ready(*args):
            barrier.wait(timeout=5)
            return self.ready
        with patch('app.application.hosted_native_status.console_report',side_effect=ready),patch.object(
                admin.subprocess,'run',return_value=Mock(returncode=0)) as run:
            with ThreadPoolExecutor(max_workers=2) as pool:
                a,b=[f.result(timeout=10) for f in (pool.submit(self.request),pool.submit(self.request))]
            self.assertEqual(sorted([a[1]['state'],b[1]['state']]),['recorded','requested'])
            run.assert_called_once()

    def test_no_build_for_wrong_origin_method_or_body(self):
        with patch.object(admin.subprocess,'run') as run:
            self.assertEqual(self.request('GET')[0],'405 Method Not Allowed')
            self.assertEqual(self.request(origin='https://other.test')[0],'403 Forbidden')
            self.assertEqual(self.request(header='wrong')[0],'403 Forbidden')
            self.assertEqual(self.request(body=b'notnow!')[0],'400 Bad Request')
            run.assert_not_called()
    def test_existing_slot_and_pending_update_skip(self):
        with patch.object(admin.subprocess,'run') as run:
            (self.base/('build-' + REV)).mkdir(mode=0o700)
            self.assertEqual(self.request()[1],{'state':'recorded'})
            (self.base/('build-' + REV)).rmdir()
            (self.private/'update-transaction').mkdir(mode=0o700)
            self.assertEqual(self.request()[1],{'state':'not_ready'})
            run.assert_not_called()
    def test_failed_request_remains_single_use(self):
        with patch.object(admin.subprocess,'run',return_value=Mock(returncode=1)) as run:
            self.assertEqual(self.request()[1],{'state':'not_completed'})
            self.assertEqual(self.request()[1],{'state':'requested'})
            run.assert_called_once()
    def test_deployment_not_accepted(self):
        with patch.object(self.app,'diagnostics_accepted',return_value=False),patch.object(admin.subprocess,'run') as run:
            self.assertEqual(self.request()[0],'503 Service Unavailable')
            self.assertFalse((self.base/('web-build-' + REV)).exists())
            run.assert_not_called()
    def test_eligible_build_opens_installer(self):
        with patch.object(admin.subprocess,'run',return_value=Mock(returncode=0)),patch.object(self.app,'experimental_release',return_value=('verified',)):
            self.assertEqual(self.request()[1],{'state':'available'})

    def test_home_and_empty_installer_include_automatic_request_script(self):
        for path in ('/','/install'):
            page=self.app.page(path)
            self.assertIn('id="automatic-build-status"',page)
            self.assertIn('/static/installer.js',page)

    def test_deck_claim_does_not_consume_pager_slot(self):
        with patch.object(admin.subprocess,'run',return_value=Mock(returncode=0)) as run:
            self.assertEqual(self.request(query='device=deck')[1],{'state':'recorded'})
            self.assertEqual(run.call_args.args[0][-1],'build-deck-' + REV)
            self.assertEqual(self.request(query='device=deck')[1],{'state':'requested'})
            self.assertEqual(self.status()['state'],'not_started')
            self.assertEqual(self.request()[1],{'state':'recorded'})
            self.assertEqual(run.call_args.args[0][-1],'build-' + REV)
            self.assertEqual(run.call_count,2)
