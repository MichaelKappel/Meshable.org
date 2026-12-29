"""Synthetic recovery fixtures, no hosted SDK or target execution."""
import contextlib
import fcntl
import hashlib
import json
import os
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch
from build_native_idf import digest
from test_native_repeat import synthetic
from verify_native_receipt import compare_receipts, verify_receipt
import run_inspection_recovery as recovery
from app.application import hosted_native_status as view
from hosted_native_build import write_record
from inspect_native_artifacts import selected_nm

class RecoveryTests(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory();self.addCleanup(tmp.cleanup);self.root=Path(tmp.name)
        old=os.umask(0o077);self.addCleanup(os.umask,old)
        self.current=('d'*64,'e'*64)
        (self.root/'CMakeLists.txt').write_text('project(Meshable VERSION 0.1.193 LANGUAGES CXX)\n')
        p=patch.object(recovery,'CURRENT_IDENTITY',self.current,create=True);p.start();self.addCleanup(p.stop)
        self.base=self.root/'meshable-private'/'hosted-native';self.base.mkdir(parents=True,mode=0o700)
        # The historical v186 build had six component units (before idf_bluetooth.cpp in v213).
        v186_units=frozenset(('main.cpp','messaging.cpp','inbox.cpp','wire_frame.cpp','sealed_workspace.cpp','idf_sealed_probe.cpp'))
        for target in ('build_native_idf.STACK_UNITS','test_native_repeat.STACK_UNITS'):
            p=patch(target,v186_units);p.start();self.addCleanup(p.stop)
    def test_generated_compiler_selection(self):
        b=self.root/'build';b.mkdir();meta=b/'CMakeFiles/3.31.10';meta.mkdir(parents=True)
        cc=self.root/'xtensa-esp-elf-g++';nm=self.root/'xtensa-esp-elf-nm'
        cc.write_text('compiler');nm.write_text('nm');nm.chmod(0o700)
        cache=b/'CMakeCache.txt';cache.write_text('CMAKE_CACHE_MAJOR_VERSION:INTERNAL=3\nCMAKE_CACHE_MINOR_VERSION:INTERNAL=31\nCMAKE_CACHE_PATCH_VERSION:INTERNAL=10\n')
        (meta/'CMakeCXXCompiler.cmake').write_text(f'set(CMAKE_CXX_COMPILER "{cc}")\n')
        receipt={'tools':{'cxx':{'sha256':digest(cc)}}}
        self.assertEqual(selected_nm(self.root,receipt),nm)
        with cache.open('a') as f:f.write('CMAKE_CXX_COMPILER:FILEPATH=/wrong/compiler\n')
        with self.assertRaisesRegex(ValueError,'Conflicting'):selected_nm(self.root,receipt)
    def make_build(self):
        work=self.base/'build-recovery';work.mkdir();a=work/'first';b=work/'second';left=synthetic(a);right=synthetic(b)
        (b/'build.log').write_text('distinct repeat log')
        right['build_log_sha256']=digest(b/'build.log')
        (b/'native-receipt.json').write_text(json.dumps(right))
        comparison=compare_receipts(a,b)
        source_hash=hashlib.sha256(json.dumps(left['sources'],sort_keys=True,separators=(',',':')).encode()).hexdigest()
        return work,a,b,left,comparison,source_hash
    def test_historical_binding_and_hosted_candidate(self):
        from prepare_native_candidate import prepare
        work,a,b,left,comparison,source_hash=self.make_build()
        with self.assertRaisesRegex(ValueError,'Historical'):verify_receipt(a,historical=True)
        with patch('verify_native_receipt.V186_SOURCE_SHA256',source_hash),patch('verify_native_receipt.V186_RECEIPTS',tuple(comparison['receipt_sha256'])),patch('build_native_idf.ROOT',self.root),patch('prepare_native_candidate.ROOT',self.root):
            self.assertEqual(compare_receipts(a,b,historical=True),comparison)
            with self.assertRaisesRegex(ValueError,'pair order'):compare_receipts(b,a,historical=True)
            candidate=work/'candidate';candidate.mkdir()
            # Real hosted staging and candidate packaging: no bypass of stage().
            result=prepare(candidate,a,b,hosted=True,historical=True)
            self.assertTrue(result.is_file())
            self.assertEqual(compare_receipts(a,b,historical=True),comparison)
            p=a/'build.log';p.write_text('tampered')
            with self.assertRaisesRegex(ValueError,'log hash'):verify_receipt(a,historical=True)
    def test_connected_worker(self):
        from build_native_idf import read_preflight_tools
        work,a,b,left,comparison,source_hash=self.make_build()
        setup=self.base/'setup';setup.mkdir();sdk=setup/'esp-idf';sdk.mkdir();tr=setup/'sdk-tools';tr.mkdir()
        idf=sdk/'idf.py';idf.write_text('fixture');module=sdk/'esptool.py';module.write_text('fixture');nm=tr/'xtensa-esp-elf-nm';nm.write_text('fixture');nm.chmod(0o700)
        slot=self.base/recovery.RECOVERY;slot.mkdir();recovery.save(slot,'stage-validated.json',{'stage':'validated'});recovery.save(slot,'stage-sdk-export.json',{'stage':'sdk-export'});(slot/'sdk-before-export.log').write_text('fixture')
        (work/'preflight').mkdir();pf=work/'preflight/preflight-tools.json';pf.write_text(json.dumps(left['tools']));tools,pfh=read_preflight_tools(pf)
        observation={k:left[k] for k in ('sdk_submodules','sdk_tools_sha256')};env={'IDF_TOOLS_PATH':str(tr),'MESHABLE_HOSTED_NATIVE':'1'}
        def fake_run(args,log):
            with log.open('a') as f:f.write('synthetic tool observation\n')
            return '000123 T mbedtls_hkdf' if '--defined-only' in args else 'synthetic'
        fd=os.open(self.base,os.O_RDONLY|os.O_DIRECTORY);fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        with contextlib.ExitStack() as stack:
            for name,value in [('verify_native_receipt.V186_SOURCE_SHA256',source_hash),('verify_native_receipt.V186_RECEIPTS',tuple(comparison['receipt_sha256'])),('run_inspection_recovery.RECEIPTS',comparison['receipt_sha256']),('app.application.hosted_native_status.V186_RECEIPTS',comparison['receipt_sha256']),('prepare_native_candidate.ROOT',self.root),('build_native_idf.ROOT',self.root)]:stack.enter_context(patch(name,value))
            for name,value in [('hosted_worker_preflight.source_identity',self.current),('hosted_native_build.nested_protection',True),('build_native_idf.sdk_preflight',(sdk,idf,env,observation)),('build_native_idf.sdk_observation',observation),('build_native_idf.exported_tools',tools),('build_native_idf.selected_tools',tools),('inspect_native_artifacts.importlib.metadata.version','5.2.0'),('inspect_native_artifacts.importlib.util.find_spec',SimpleNamespace(origin=str(module))),('run_inspection_recovery.corrected_nm',nm),('inspect_native_artifacts.selected_nm',nm)]:stack.enter_context(patch(name,return_value=value))
            stack.enter_context(patch.object(recovery,'checked_inputs',return_value=(work,a,b,{'observation':observation},comparison,tools,pfh)))
            stack.enter_context(patch('inspect_native_artifacts.run',side_effect=fake_run))
            self.assertEqual(recovery.worker(self.base,fd),0)
            status=recovery.status(self.base)
            self.assertEqual(status['state'],'candidate-review-pending')
            self.assertEqual(status['candidate_review']['original_firmware_version'],'0.1.186')
            self.assertIn('meshable_native_probe.bin',status['candidate_review']['matching_artifacts'])
            self.assertTrue((slot/'stage-first-inspection.json').is_file())
            self.assertTrue((slot/'first-inspection-nm-symbols.json').is_file())
            evidence=slot/'summary.json';raw=evidence.read_bytes();evidence.write_bytes(raw+b' ')
            with self.assertRaisesRegex(ValueError,'digest changed'):recovery.status(self.base)
            evidence.write_bytes(raw)
            evidence=a/'offline-inspection.json';raw=evidence.read_bytes();evidence.write_bytes(raw+b' ')
            with self.assertRaisesRegex(ValueError,'evidence changed'):recovery.status(self.base)
            evidence.write_bytes(raw)
            self.assertEqual(compare_receipts(a,b,historical=True),comparison)
            self.assertEqual(json.loads((slot/'summary.json').read_text())['summary']['project_version'],'0.1.186')
            (work/'candidate/meshable-candidate.zip').write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError,'changed'):recovery.status(self.base)
    def test_v188_owner_review_cross_revision(self):
        import review_native_linkage as review
        from test_review_native_linkage import elf_fixture, NAMES
        from build_native_idf import check_outputs
        from inspect_native_artifacts import LOGS, CLASSIFICATION, IMAGES, symbol_observations
        from prepare_native_candidate import prepare
        work,a,b,left,comparison,source_hash=self.make_build()
        for leaf in (a,b):
            (leaf/'build/meshable_native_probe.elf').write_bytes(elf_fixture([n for n in NAMES if n.startswith('esp_aes_') or n=='mbedtls_hkdf']))
            row=json.loads((leaf/'native-receipt.json').read_text());row['artifacts']=check_outputs(leaf/'build',leaf/'sdkconfig');(leaf/'native-receipt.json').write_text(json.dumps(row))
            nm='00004000 T mbedtls_hkdf\n'
            for name in LOGS:(leaf/name).write_text(nm if name=='offline-symbols.txt' else 'synthetic log')
            report=dict(schema=1,classification=CLASSIFICATION,receipt_sha256=digest(leaf/'native-receipt.json'),esptool_version='5.2.0',esptool_module_sha256='a'*64,nm_sha256='b'*64,images={n:row['artifacts'][n]['sha256'] for n in IMAGES},defined_crypto_symbols=symbol_observations(nm),logs={n:digest(leaf/n) for n in LOGS})
            (leaf/'offline-inspection.json').write_text(json.dumps(report))
        comparison=compare_receipts(a,b); receipts=comparison['receipt_sha256']
        slot=self.base/'inspection-recovery';slot.mkdir(); candidate=work/'candidate';candidate.mkdir()
        (work/'preflight').mkdir();preflight=work/'preflight/preflight-tools.json';preflight.write_text(json.dumps(left['tools']))
        with contextlib.ExitStack() as stack:
            for name,value in [('verify_native_receipt.V186_SOURCE_SHA256',source_hash),('verify_native_receipt.V186_RECEIPTS',tuple(receipts)),('review_native_linkage.V186_RECEIPTS',tuple(receipts)),('app.application.hosted_native_status.V186_RECEIPTS',receipts),('prepare_native_candidate.ROOT',self.root),('build_native_idf.ROOT',self.root)]:stack.enter_context(patch(name,value))
            bundle=prepare(candidate,a,b,hosted=True,historical=True)
            # Actual candidate and receipt validation; status-summary helper tested separately.
            expected=dict(review.EXPECTED,candidate_sha256=digest(bundle),receipt_sha256=receipts,inspection_sha256=[digest(leaf/'offline-inspection.json') for leaf in (a,b)],preflight_tools_sha256=digest(preflight))
            stack.enter_context(patch.object(view,'V188_RESULT',expected));stack.enter_context(patch.object(review,'EXPECTED',expected))
            row=dict(expected,identity=list(view.V188_IDENTITY),original_identity=list(view.V186_IDENTITY),state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
            write_record(slot/'result.json',row)
            stack.enter_context(patch.object(view,'checked_candidate_result',return_value={}))
            result=review.review(self.base)
            self.assertEqual(result['observations']['classification'],'hardware_alias_family_defined')
            self.assertFalse(result['flashing_enabled'])
            self.assertTrue(result['observations']['saved_nm_standard_names_agree'])
            (a/'offline-symbols.txt').write_text('tampered')
            with self.assertRaisesRegex(ValueError,'diagnostics differ'):review.review(self.base)

    def test_historical_status_only_accepts_exact_completed_result(self):
        work,a,b,left,comp,_=self.make_build(); records=self.base/'setup-recovery';records.mkdir()
        write_record(work/'failure.json',dict(identity=list(view.V186_IDENTITY),state='failed',stage='offline-inspection',exit_code=1,error_kind='CalledProcessError'))
        log=work/'first-inspection.log';log.write_text('private error')
        for stage in view.BUILD_STAGES[:8]:write_record(records/('retry-stage-'+stage+'.json'),dict(identity=list(view.V186_IDENTITY),stage=stage))
        slot=self.base/'inspection-recovery';slot.mkdir()
        identity=list(view.V188_IDENTITY); original=list(view.V186_IDENTITY)
        for stage in view.INSPECTION_STAGES:write_record(slot/('stage-'+stage+'.json'),dict(identity=identity,original_identity=original,stage=stage))
        row=dict(view.V188_RESULT,identity=identity,original_identity=original,state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
        write_record(slot/'result.json',row)
        with patch.object(view,'V186_RECEIPTS',comp['receipt_sha256']),patch.object(view,'V186_INSPECTION_LOG',digest(log)),patch.object(view,'build_recovery_source',return_value={}),patch.object(view,'checked_candidate_result',return_value={'candidate_sha256':row['candidate_sha256']}):
            report={};self.assertTrue(view.inspection_report(self.base,self.current[0],report));self.assertEqual(report['inspection']['state'],'candidate-review-pending');self.assertEqual(report['next_entry'],'run_inspection_recovery.py review')
            (slot/'result.json').unlink();write_record(slot/'result.json',dict(row,candidate_sha256='0'*64))
            with self.assertRaisesRegex(ValueError,'exact owner-returned'):view.inspection_report(self.base,self.current[0],{})
            (slot/'result.json').unlink();write_record(slot/'result.json',dict(row,identity=['0'*64,'1'*64]))
            with self.assertRaisesRegex(ValueError,'identity mismatch'):view.inspection_report(self.base,self.current[0],{})

    def test_redacted_substep_and_failure(self):
        import subprocess
        slot=self.base/recovery.RECOVERY;slot.mkdir()
        recovery.save(slot,'stage-first-inspection.json',{'stage':'first-inspection'})
        recovery.save(slot,'first-inspection-receipt-validation.json',{'stage':'first-inspection','inspection_step':'receipt-validation'})
        recovery.save(slot,'first-inspection-esptool-selection.json',{'stage':'first-inspection','inspection_step':'esptool-selection'})
        self.assertEqual(view.inspection_steps(slot,self.current,'first-inspection'),{'inspection_step':'esptool-selection'})
        with contextlib.redirect_stdout(__import__('io').StringIO()) as output:
            recovery.failure(slot,'first-inspection',subprocess.CalledProcessError(1,['/private/raw-secret'],output='raw-secret'),'esptool-selection')
        self.assertNotIn('raw-secret',output.getvalue())
        row=view.read_record(slot/'failure.json')
        self.assertEqual(row['reason_code'],'tool_exit')
        self.assertEqual(row['inspection_step'],'esptool-selection')
        self.assertEqual(view.public_failure(row)['reason_code'],'tool_exit')
        self.assertNotIn('raw-secret',json.dumps(view.public_failure(dict(row,reason_code='raw-secret',error_kind='raw-secret',inspection_step='raw-secret'))))
        recovery.save(slot,'first-inspection-nm-version.json',{'stage':'first-inspection','inspection_step':'nm-version'})
        with self.assertRaisesRegex(ValueError,'step marker'):view.inspection_steps(slot,self.current,'first-inspection')

    def test_lock_and_no_replay(self):
        fd=os.open(self.base,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            with self.assertRaises(BlockingIOError):recovery.start(self.root/'entry.py',self.base)
        finally:os.close(fd)
        (self.base/recovery.RECOVERY).mkdir()
        with self.assertRaises(FileExistsError):recovery.start(self.root/'entry.py',self.base)
    def test_console_status_with_original_failure_and_polling(self):
        work,a,b,left,comp,_=self.make_build();records=self.base/'setup-recovery';records.mkdir()
        write_record(work/'failure.json',dict(identity=list(view.V186_IDENTITY),state='failed',stage='offline-inspection',exit_code=1,error_kind='CalledProcessError'))
        log=work/'first-inspection.log';log.write_text('private error')
        for stage in view.BUILD_STAGES[:8]:write_record(records/('retry-stage-'+stage+'.json'),dict(identity=list(view.V186_IDENTITY),stage=stage))
        with patch.object(view,'V186_RECEIPTS',comp['receipt_sha256']),patch.object(view,'V186_INSPECTION_LOG',digest(log)),patch.object(view,'build_recovery_source',return_value={}):
            report={};self.assertTrue(view.inspection_report(self.base,self.current[0],report));self.assertEqual(report['next_entry'],'run_inspection_recovery.py');self.assertNotIn('private error',json.dumps(report))
            slot=self.base/recovery.RECOVERY;slot.mkdir();recovery.save(slot,'stage-validated.json',{'stage':'validated'})
            view.inspection_report(self.base,self.current[0],report,active=True);self.assertEqual(report['inspection']['state'],'active');self.assertIsNone(report['next_entry'])
            view.inspection_report(self.base,self.current[0],report);self.assertEqual(report['inspection']['state'],'interrupted');self.assertEqual(len(report['inspection']['timeline']),1)
            recovery.save(slot,'failure.json',dict(state='failed',stage='validated',error_kind='ValueError',exit_code=None,build_authorized=False,flashing_enabled=False))
            view.inspection_report(self.base,self.current[0],report);self.assertEqual(report['inspection']['state'],'failed');self.assertEqual(report['build']['state'],'prior_repeat_recorded')
            a.joinpath('native-receipt.json').write_text('changed')
            with self.assertRaisesRegex(ValueError,'receipt differs'):view.inspection_report(self.base,self.current[0],report)
