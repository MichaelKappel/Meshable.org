"""Synthetic receipt-format tests; NEVER evidence of native compilation."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from build_native_idf import SDK_COMMIT, SDK_VERSION, POLICY, TOOL_NAMES, MAP, check_outputs, digest, inventory, run, build_probe, selected_tools, preflight_only, check_stack_reports, STACK_COMPONENT, STACK_UNITS
from verify_native_receipt import verify_receipt, compare_receipts
from prepare_native_candidate import prepare
from test_native_flash_plan import fixture


def synthetic_stack(build):
    component=build/STACK_COMPONENT
    component.mkdir(parents=True)
    for unit in STACK_UNITS:
        (component/(unit+'.su')).write_text('/private/synthetic.cpp:1:1:fixture\t48\tstatic\n')


def synthetic(base):
    base.mkdir(exist_ok=True); b=base/'build';b.mkdir();c=base/'sdkconfig'
    c.write_text('CONFIG_IDF_TARGET="esp32s3"\nCONFIG_SPIRAM=y\nCONFIG_SPIRAM_MODE_QUAD=y\nCONFIG_ESPTOOLPY_FLASHSIZE_16MB=y\nCONFIG_APP_REPRODUCIBLE_BUILD=y\nCONFIG_FATFS_LFN_HEAP=y\nCONFIG_FATFS_MAX_LFN=64\nCONFIG_FATFS_VOLUME_COUNT=1\nCONFIG_MBEDTLS_AES_C=y\nCONFIG_MBEDTLS_GCM_C=y\nCONFIG_MBEDTLS_HKDF_C=y\n')
    fixture(b,c)
    synthetic_stack(b)
    elf=bytearray(52);elf[:6]=b'\x7fELF\x01\x01';struct.pack_into('<H',elf,18,94);(b/'meshable_native_probe.elf').write_bytes(elf)
    log=base/'build.log';log.write_text('Synthetic fixture; NOT compiler evidence\n')
    obj={'schema':3,'classification':'compile-only; no physical approval','sdk_version':SDK_VERSION,'sdk_commit':SDK_COMMIT,
         'sdk_submodules':' '+'0'*40+' synthetic','sdk_tools_sha256':'a'*64,'target':'esp32s3','policy':POLICY,
         'tools':{n:{'sha256':'b'*64,'version':'ESP-IDF v'+SDK_VERSION if n=='idf' else 'synthetic tool'} for n in TOOL_NAMES},
         'sources':inventory(),'artifacts':check_outputs(b,c),'stack_usage':check_stack_reports(b),'build_log_sha256':digest(log)}
    write(base,obj);return obj


def write(base,obj): (base/'native-receipt.json').write_text(json.dumps(obj))


class NativeRepeatTests(unittest.TestCase):
    def test_repeat_and_staging(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d); a=p/'first';b=p/'second';synthetic(a); obj=synthetic(b)
            result=compare_receipts(a,b);self.assertTrue(result['elf_identical']);self.assertTrue(result['map_identical'])
            (b/'build'/MAP).write_text('Different synthetic map')
            obj['artifacts']=check_outputs(b/'build',b/'sdkconfig');write(b,obj)
            self.assertFalse(compare_receipts(a,b)['map_identical'])
            # A repeat comparison is not a claim that all debug outputs are identical.
            out=p/'out';out.mkdir(mode=0o700);prepare(out,a,b)
            self.assertTrue((out/'meshable-candidate.zip').is_file());self.assertFalse(json.loads((out/'repeat-comparison.json').read_text())['map_identical'])
            for bad in (a,a/'build'):
                with self.assertRaisesRegex(ValueError,'separate'):compare_receipts(a,bad)

    def test_repeat_rejects_changed_inputs_and_outputs(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);a=p/'first';b=p/'second';synthetic(a);obj=synthetic(b)
            write(b,dict(obj,sdk_tools_sha256='c'*64))
            with self.assertRaisesRegex(ValueError,'input mismatch'):compare_receipts(a,b)
            write(b,obj)
            binfile=b/'build/meshable_native_probe.bin'
            altered=bytearray(binfile.read_bytes()[:-32]); altered[200]^=1; altered[-1]^=1
            binfile.write_bytes(altered+hashlib.sha256(altered).digest())  # valid but different envelope
            obj['artifacts']=check_outputs(b/'build',b/'sdkconfig');write(b,obj)
            verify_receipt(b)
            out=p/'out';out.mkdir(mode=0o700)
            with self.assertRaisesRegex(ValueError,'output mismatch'):prepare(out,a,b)
            self.assertEqual(list(out.iterdir()),[])

    def test_schema_and_map_tamper(self):
        with tempfile.TemporaryDirectory() as d:
            a=Path(d)/'first';obj=synthetic(a)
            for key,value in [('schema',1),('schema',2),('policy',{}),('tools',{}),('sdk_tools_sha256','bad')]:
                write(a,dict(obj,**{key:value}))
                with self.assertRaises(ValueError):verify_receipt(a)
            write(a,obj); m=a/'build'/MAP;m.write_text('tampered')
            with self.assertRaisesRegex(ValueError,'artifact'):verify_receipt(a)
            m.unlink();m.symlink_to(a/'build.log')
            with self.assertRaisesRegex(ValueError,'unsafe'):verify_receipt(a)

    def test_command_logs_both_streams_on_success_and_failure(self):
        with tempfile.TemporaryDirectory() as d:
            log=Path(d)/'log'
            run([sys.executable,'-c','import sys;print("stdout");print("stderr",file=sys.stderr)'],log=log)
            with self.assertRaises(subprocess.CalledProcessError):run([sys.executable,'-c','import sys;print("bad",file=sys.stderr);sys.exit(7)'],log=log)
            for s in ('COMMAND','stdout','stderr','bad','FAILED'):self.assertIn(s,log.read_text())

    def test_preflight_failure_preserves_log_and_no_receipt(self):
        with tempfile.TemporaryDirectory() as d, patch.dict(os.environ,{},clear=True):
            p=Path(d)
            with self.assertRaisesRegex(ValueError,'not installed'):build_probe(p)
            self.assertIn('BLOCKED OR FAILED',(p/'build.log').read_text());self.assertFalse((p/'native-receipt.json').exists())

    def test_cache_rejects_missing_duplicate_or_relative_tools(self):
        with tempfile.TemporaryDirectory() as d:
            cache=Path(d)/'CMakeCache.txt'
            for value in ('','CMAKE_C_COMPILER:FILEPATH=relative','CMAKE_C_COMPILER:FILEPATH=/a\nCMAKE_C_COMPILER:FILEPATH=/b'):
                cache.write_text(value)
                with self.assertRaisesRegex(ValueError,'Missing or ambiguous|Ambiguous selected'):selected_tools(cache,Path('/missing'),{},None)

    def test_default_prepare_runs_two_separate_builds(self):
        with tempfile.TemporaryDirectory() as d:
            work=Path(d)
            # Only synthetic receipt-format fixtures. No SDK, no target compile.
            with patch('prepare_native_candidate.build_probe',side_effect=synthetic) as build:
                prepare(work)
            self.assertEqual([x.args[0] for x in build.call_args_list],[work/'evidence',work/'repeat-evidence'])
            self.assertTrue((work/'repeat-comparison.json').is_file())
            self.assertTrue((work/'meshable-candidate.zip').is_file())

    def test_conflicting_config_rejected_before_receipt(self):
        with tempfile.TemporaryDirectory() as d:
            a=Path(d)/'first';synthetic(a);c=a/'sdkconfig';original=c.read_text()
            for line in ('CONFIG_SPIRAM_MODE_OCT=y','CONFIG_SPIRAM_MODE_QUAD=n','# CONFIG_SPIRAM is not set','CONFIG_IDF_TARGET="esp32"'):
                c.write_text(original+line+'\n')
                with self.assertRaises(ValueError):check_outputs(a/'build',c)

    def test_preflight_missing_sdk_no_receipt_or_build(self):
        with tempfile.TemporaryDirectory() as d, patch.dict(os.environ,{},clear=True):
            p=Path(d)
            with self.assertRaisesRegex(ValueError,'not installed'):preflight_only(p)
            self.assertEqual([x.name for x in p.iterdir()],['preflight.log'])
            self.assertIn('BLOCKED OR FAILED',(p/'preflight.log').read_text())

    def test_preflight_checks_exported_tools_without_build(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);out=p/'out';out.mkdir(mode=0o700)
            executable=p/'synthetic';executable.write_bytes(b'synthetic tool');executable.chmod(0o700)
            observation={'sdk_submodules':'synthetic'}
            with patch('build_native_idf.sdk_preflight',return_value=(p,executable,{},observation)), patch('build_native_idf.sdk_observation',return_value=observation), patch('build_native_idf.shutil.which',return_value=str(executable)), patch('build_native_idf.run',side_effect=lambda args,**kw: '-- MESHABLE_CMAKE_COMMAND='+str(executable) if '-P' in args else 'xtensa-esp-elf' if args[-1]=='-dumpmachine' else 'ESP-IDF v'+SDK_VERSION if args[-1]=='--version' and len(args)==3 else 'synthetic version') as run_mock:
                preflight_only(out)
            self.assertEqual(len(run_mock.call_args_list),18)
            self.assertEqual(set(x.name for x in out.iterdir()),{'preflight.log','preflight-tools.json'})
            self.assertEqual(set(json.loads((out/'preflight-tools.json').read_text())),TOOL_NAMES)
            self.assertIn('no compile',(out/'preflight.log').read_text())

    def test_complete_repeat_reuses_only_verified_first(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);a=p/'first';synthetic(a);work=p/'work';work.mkdir(mode=0o700)
            before=(a/'native-receipt.json').read_bytes()
            with patch('prepare_native_candidate.build_probe',side_effect=synthetic) as build:
                prepare(work,a,complete_repeat=True)
            build.assert_called_once_with(work/'repeat-evidence')
            self.assertEqual(before,(a/'native-receipt.json').read_bytes())
            self.assertTrue((work/'repeat-comparison.json').is_file())
            self.assertTrue((work/'meshable-candidate.zip').is_file())

    def test_complete_repeat_refuses_bad_first_and_failed_second(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);a=p/'first';obj=synthetic(a);work=p/'work';work.mkdir(mode=0o700)
            write(a,dict(obj,target='wrong'))
            with patch('prepare_native_candidate.build_probe') as build:
                with self.assertRaises(ValueError):prepare(work,a,complete_repeat=True)
            build.assert_not_called();self.assertEqual(list(work.iterdir()),[])
            write(a,obj)
            with patch('prepare_native_candidate.build_probe',side_effect=ValueError('second blocked')):
                with self.assertRaisesRegex(ValueError,'second blocked'):prepare(work,a,complete_repeat=True)
            self.assertFalse((work/'meshable-candidate.zip').exists())

    def test_coherent_staged_plan_change_rejected(self):
        from native_flash_plan import stage
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);a=p/'first';synthetic(a);work=p/'work';work.mkdir(mode=0o700)
            def change(evidence,files,**kwargs):
                plan=stage(evidence,files,**kwargs)
                altered=json.loads((files/'flash-plan.json').read_text())
                altered['settings']['flash_freq']='40m'
                (files/'flash-plan.json').write_text(json.dumps(altered))
                return plan
            with patch('prepare_native_candidate.stage',side_effect=change):
                with self.assertRaisesRegex(ValueError,'Candidate or source evidence changed'):prepare(work,a)
            self.assertFalse((work/'meshable-candidate.zip').exists())

    def test_single_source_change_after_stage_rejected(self):
        from native_flash_plan import stage
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);a=p/'first';obj=synthetic(a);work=p/'work';work.mkdir(mode=0o700)
            def change(evidence,files,**kwargs):
                plan=stage(evidence,files,**kwargs)
                (a/'build'/MAP).write_text('new synthetic map')
                obj['artifacts']=check_outputs(a/'build',a/'sdkconfig');write(a,obj)
                return plan
            with patch('prepare_native_candidate.stage',side_effect=change):
                with self.assertRaisesRegex(ValueError,'Candidate or source evidence changed'):prepare(work,a)
            self.assertFalse((work/'meshable-candidate.zip').exists())
