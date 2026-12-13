"""Synthetic orchestration tests, not SDK acquisition/build or target evidence."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from native_build_host import workshop, exported, stage
from build_native_idf import SDK_COMMIT, SDK_VERSION, TOOL_NAMES
from test_native_repeat import synthetic
from public_native_summary import summarize


def fixture_tools():
    return {n:{'sha256':'b'*64,'version':'ESP-IDF v'+SDK_VERSION if n=='idf' else 'synthetic tool'} for n in TOOL_NAMES}


def fake_preflight(work):
    (work/'preflight/preflight-tools.json').write_text(json.dumps(fixture_tools()))


class WorkshopTests(unittest.TestCase):
    def test_fixed_export_preserves_arguments_and_separates_streams(self):
        with tempfile.TemporaryDirectory() as td:
            work=Path(td); sdk=work/'SDK with spaces';sdk.mkdir()
            (sdk/'export.sh').write_text('export MESHABLE_TEST_EXPORT=observed\nprintf "export diagnostic\\n"\n')
            output=work/'out.json'
            arg='a b;$(false)'
            stage(work,'export',exported(sdk,sys.executable,'-c','import os,sys,json;print(json.dumps([os.environ["MESHABLE_TEST_EXPORT"],sys.argv[1]]))',arg),dict(os.environ),output=output)
            self.assertEqual(json.loads(output.read_text()),['observed',arg])
            self.assertIn('export diagnostic',(work/'export.log').read_text())
            with self.assertRaises(FileExistsError):stage(work,'export',['false'],dict(os.environ))

    def test_requires_explicit_authority_and_separate_empty_work(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000):
            root=Path(td);work=root/'work';work.mkdir(mode=0o700);sdk=root/'sdk';sdk.mkdir()
            with self.assertRaisesRegex(ValueError,'confirm'):workshop(work,sdk=sdk)
            for kwargs in ({},{'sdk':sdk,'acquire':True},{'sdk':work}):
                with self.assertRaises(ValueError):workshop(work,acknowledged=True,**kwargs)
            self.assertEqual(list(work.iterdir()),[])
            (work/'prior').touch()
            with self.assertRaisesRegex(ValueError,'empty'):workshop(work,sdk=sdk,acknowledged=True)

    def test_acquisition_failure_does_not_install_or_build(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000), patch('native_build_host.stage',side_effect=subprocess.CalledProcessError(1,['git'])) as invoke:
            work=Path(td);workshop_args=dict(acquire=True,acknowledged=True)
            with self.assertRaises(subprocess.CalledProcessError):workshop(work,**workshop_args)
            self.assertEqual(invoke.call_count,1)
            args=invoke.call_args.args
            self.assertEqual(args[1],'sdk-acquisition');self.assertIn('--recursive',args[2]);self.assertEqual(args[3]['IDF_TOOLS_PATH'],str(work/'sdk-tools'))
            self.assertEqual(json.loads((work/'workshop-failed.json').read_text())['stage'],'sdk-acquisition')
            self.assertFalse((work/'workshop-result.json').exists())

    def test_pin_failure_does_not_source_or_install(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000), patch('native_build_host.sdk_observation',side_effect=ValueError('pin mismatch')), patch('native_build_host.stage') as invoke:
            root=Path(td);work=root/'work';work.mkdir(mode=0o700);sdk=root/'sdk';sdk.mkdir()
            with self.assertRaisesRegex(ValueError,'pin mismatch'):workshop(work,sdk=sdk,acknowledged=True)
            invoke.assert_not_called();self.assertEqual(json.loads((work/'workshop-failed.json').read_text())['stage'],'sdk-pin')

    def test_repeat_and_diagnostics_before_candidate(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000), patch('native_build_host.sdk_observation',return_value={'sdk':SDK_COMMIT}), patch('inspect_native_artifacts.verify_inspection'):
            root=Path(td);work=root/'work';work.mkdir(mode=0o700);sdk=root/'sdk';sdk.mkdir();calls=[]
            def fake_stage(w,name,args,env,output=None):
                calls.append(name)
                if name=='preflight':fake_preflight(w)
                elif name in ('first','second'):
                    self.assertIn('--expected-tools',args)
                    self.assertIn('--expected-tools-sha256',args)
                    synthetic(w/name)
                elif name.endswith('-inspection'):(w/name.split('-')[0]/'offline-inspection.json').write_text('synthetic')
                elif name=='public-summary':output.write_text(json.dumps(summarize(w/'first',w/'second')))
                elif name=='private-candidate':(w/'candidate/meshable-candidate.zip').write_text('synthetic')
            with patch('native_build_host.stage',side_effect=fake_stage):
                r=workshop(work,sdk=sdk,acknowledged=True,candidate=True)
            self.assertEqual(calls,['preflight','first','second','first-inspection','second-inspection','public-summary','private-candidate'])
            self.assertEqual(r['status'],'complete');self.assertEqual(len(r['receipt_sha256']),2)
            self.assertTrue((work/'workshop-result.json').exists());self.assertFalse((work/'workshop-failed.json').exists())

    def test_first_build_failure_never_stages_candidate(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000), patch('native_build_host.sdk_observation',return_value={}), patch('native_build_host.stage',side_effect=lambda w,name,*args,**kwargs: fake_preflight(w) if name=='preflight' else (_ for _ in ()).throw(subprocess.CalledProcessError(1,['python']))) as invoke:
            root=Path(td);work=root/'work';work.mkdir(mode=0o700);sdk=root/'sdk';sdk.mkdir()
            with self.assertRaises(subprocess.CalledProcessError):workshop(work,sdk=sdk,acknowledged=True,candidate=True)
            self.assertEqual([c.args[1] for c in invoke.call_args_list],['preflight','first'])
            self.assertFalse((work/'candidate').exists());self.assertFalse((work/'workshop-result.json').exists())
            self.assertEqual(json.loads((work/'workshop-failed.json').read_text())['stage'],'first')

    def test_sdk_drift_blocks_next_export(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000), patch('native_build_host.sdk_observation',side_effect=[{'sdk':SDK_COMMIT},{'sdk':SDK_COMMIT},ValueError('SDK tracked bytes changed')]), patch('native_build_host.stage',side_effect=lambda w,*args,**kw:fake_preflight(w)) as invoke:
            root=Path(td);work=root/'work';work.mkdir(mode=0o700);sdk=root/'sdk';sdk.mkdir()
            with self.assertRaisesRegex(ValueError,'tracked bytes'):workshop(work,sdk=sdk,acknowledged=True,candidate=True)
            self.assertEqual([c.args[1] for c in invoke.call_args_list],['preflight'])
            self.assertEqual(json.loads((work/'workshop-failed.json').read_text())['stage'],'first')
            self.assertFalse((work/'candidate').exists());self.assertFalse((work/'workshop-result.json').exists())

    def test_changed_first_receipt_tool_stops_second_and_candidate(self):
        with tempfile.TemporaryDirectory() as td, patch('native_build_host.os.geteuid',return_value=1000), patch('native_build_host.sdk_observation',return_value={'sdk':SDK_COMMIT}):
            root=Path(td);work=root/'work';work.mkdir(mode=0o700);sdk=root/'sdk';sdk.mkdir();calls=[]
            def stage_fixture(w,name,args,env,output=None):
                calls.append(name)
                if name=='preflight': fake_preflight(w)
                else:
                    receipt=synthetic(w/name);receipt['tools']['cc']['sha256']='c'*64
                    (w/name/'native-receipt.json').write_text(json.dumps(receipt))
            with patch('native_build_host.stage',side_effect=stage_fixture),self.assertRaisesRegex(ValueError,'differ from workshop preflight'):
                workshop(work,sdk=sdk,acknowledged=True,candidate=True)
            self.assertEqual(calls,['preflight','first'])
            self.assertFalse((work/'candidate').exists())
            self.assertFalse((work/'workshop-result.json').exists())
