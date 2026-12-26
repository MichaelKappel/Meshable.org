import struct
import tempfile
import unittest
from pathlib import Path
from build_native_idf import check_outputs, inventory

class NativeBuildTests(unittest.TestCase):
    def test_inventory(self):
        files = inventory()
        self.assertIn('firmware/native-idf/sdkconfig.defaults', files)
        self.assertIn('firmware/native-idf/main/main.cpp', files)
        self.assertIn('firmware/core/src/messaging.cpp', files)
        from build_native_idf import ROOT, digest
        self.assertEqual(files['tools/public_native_summary.py'], digest(ROOT/'tools/public_native_summary.py'))

    def test_missing_crypto_config_fails_closed(self):
        from test_native_repeat import synthetic
        with tempfile.TemporaryDirectory() as temp:
            p=Path(temp)/'receipt';synthetic(p);config=p/'sdkconfig';original=config.read_text()
            for flag in ('AES','GCM','HKDF'):
                entry='CONFIG_MBEDTLS_'+flag+'_C=y'
                for replacement in ('# '+entry[:-2]+' is not set',entry+'\n'+entry):
                    config.write_text(original.replace(entry,replacement))
                    with self.subTest(flag=flag,replacement=replacement),self.assertRaisesRegex(ValueError,'configuration'):
                        check_outputs(p/'build',config)
            config.write_text(original);self.assertEqual(len(check_outputs(p/'build',config)),7)

    def test_wrong_target_or_architecture(self):
        with tempfile.TemporaryDirectory() as temp:
            p = Path(temp); config = p/'sdkconfig'
            config.write_text('CONFIG_IDF_TARGET="esp32s3"\nCONFIG_SPIRAM=y\nCONFIG_SPIRAM_MODE_QUAD=y\nCONFIG_ESPTOOLPY_FLASHSIZE_16MB=y\nCONFIG_APP_REPRODUCIBLE_BUILD=y\nCONFIG_FATFS_LFN_HEAP=y\nCONFIG_FATFS_MAX_LFN=64\nCONFIG_FATFS_VOLUME_COUNT=1\nCONFIG_MBEDTLS_AES_C=y\nCONFIG_MBEDTLS_GCM_C=y\nCONFIG_MBEDTLS_HKDF_C=y\n')
            image = bytearray(24); image[0] = 0xe9; struct.pack_into('<H', image, 12, 9)
            (p/'meshable_native_probe.bin').write_bytes(image)
            elf = bytearray(52); elf[:6] = b'\x7fELF\x01\x01'; struct.pack_into('<H', elf, 18, 94)
            (p/'meshable_native_probe.elf').write_bytes(elf)
            from test_native_flash_plan import fixture
            fixture(p,config)
            self.assertEqual(len(check_outputs(p,config)),7) # synthetic receipt-format fixture, never evidence
            # v0.1.249: the image must name this version and the board it was built for.
            from test_native_flash_plan import named_image, synthetic_image
            from version import project_version
            good=(p/'meshable_native_probe.bin').read_bytes()
            for wrong in (named_image(project_version()+'-deck'),named_image('0.1.1-pager'),named_image('1'),
                          named_image(project_version()+'-pager','other'),synthetic_image()):
                (p/'meshable_native_probe.bin').write_bytes(wrong)
                with self.assertRaisesRegex(ValueError,'does not name itself'):
                    check_outputs(p,config)
            (p/'meshable_native_probe.bin').write_bytes(good)
            elf[18] = 0; (p/'meshable_native_probe.elf').write_bytes(elf)
            with self.assertRaisesRegex(ValueError,'Xtensa'):
                check_outputs(p,config)
            config.write_text('CONFIG_IDF_TARGET="esp32"\n')
            with self.assertRaisesRegex(ValueError,'configuration'):
                check_outputs(p,config)


class SDKTrackedTreeTests(unittest.TestCase):
    """Actual Git worktrees; synthetic commits, not the Espressif SDK."""
    def setUp(self):
        import os, subprocess
        from unittest.mock import patch
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name).resolve();self.sdk=self.root/'sdk';self.sub=self.root/'origin'
        self.env={k:v for k,v in os.environ.items() if not k.startswith('GIT_')}
        self.env.update(GIT_CONFIG_NOSYSTEM='1',GIT_CONFIG_GLOBAL=os.devnull)
        for repo in (self.sdk,self.sub):
            repo.mkdir();self.git(repo,'init','-q');self.git(repo,'config','user.email','fixture@example.invalid');self.git(repo,'config','user.name','Fixture')
        (self.sub/'component.txt').write_text('original component\n')
        self.git(self.sub,'add','.');self.git(self.sub,'commit','-qm','component')
        (self.sdk/'tools').mkdir();(self.sdk/'tools/tools.json').write_text('{}\n')
        (self.sdk/'export.sh').write_text('echo fixture\n');(self.sdk/'export.sh').chmod(0o755)
        (self.sdk/'link').symlink_to('export.sh');(self.sdk/'name with space').write_bytes(b'\x00\xff')
        self.git(self.sdk,'-c','protocol.file.allow=always','submodule','add',str(self.sub),'components/sub')
        self.git(self.sdk,'add','.');self.git(self.sdk,'commit','-qm','SDK fixture')
        self.pin=self.git(self.sdk,'rev-parse','HEAD')
        patcher=patch('build_native_idf.SDK_COMMIT',self.pin);patcher.start();self.addCleanup(patcher.stop)

    def git(self,repo,*args):
        import subprocess
        return subprocess.check_output(['git','-C',str(repo),*args],env=self.env,stderr=subprocess.PIPE,text=True).strip()

    def observe(self,env=None):
        from build_native_idf import sdk_observation
        return sdk_observation(self.sdk,self.env if env is None else env,self.root/'sdk.log')

    def test_exact_tree_and_recursive_submodule(self):
        result=self.observe()
        self.assertIn('components/sub',result['sdk_submodules'])
        self.assertIn('SDK TRACKED TREE CHECKED:',(self.root/'sdk.log').read_text())
        self.assertEqual(result,self.observe())

    def test_assume_unchanged_script_rejected(self):
        self.git(self.sdk,'update-index','--assume-unchanged','export.sh')
        (self.sdk/'export.sh').write_text('echo modified\n')
        self.assertEqual(self.git(self.sdk,'status','--porcelain'),'')
        with self.assertRaisesRegex(ValueError,'tracked bytes'):self.observe()

    def test_skip_worktree_submodule_rejected(self):
        repo=self.sdk/'components/sub'
        self.git(repo,'update-index','--skip-worktree','component.txt')
        (repo/'component.txt').write_text('modified component\n')
        self.assertEqual(self.git(self.sdk,'status','--porcelain'),'')
        with self.assertRaisesRegex(ValueError,'tracked bytes'):self.observe()

    def test_hidden_mode_and_symlink_changes_rejected(self):
        self.git(self.sdk,'update-index','--assume-unchanged','export.sh','link')
        (self.sdk/'export.sh').chmod(0o644)
        with self.assertRaisesRegex(ValueError,'type or mode'):self.observe()
        (self.sdk/'export.sh').chmod(0o755)
        (self.sdk/'link').unlink();(self.sdk/'link').symlink_to('tools/tools.json')
        with self.assertRaisesRegex(ValueError,'tracked bytes'):self.observe()

    def test_inherited_git_selectors_are_not_used(self):
        result=self.observe()
        poisoned={**self.env,'GIT_DIR':str(self.sub/'.git'),'GIT_WORK_TREE':str(self.sub),
                  'GIT_INDEX_FILE':str(self.sub/'.git/index'),'GIT_CONFIG_COUNT':'1',
                  'GIT_CONFIG_KEY_0':'core.filemode','GIT_CONFIG_VALUE_0':'false'}
        self.assertEqual(result,self.observe(poisoned))

    def test_untracked_and_wrong_gitlink_still_rejected(self):
        (self.sdk/'extra').touch()
        with self.assertRaisesRegex(ValueError,'changes'):self.observe()
        (self.sdk/'extra').unlink();repo=self.sdk/'components/sub'
        (repo/'component.txt').write_text('different commit\n');self.git(repo,'add','.');self.git(repo,'-c','user.name=Fixture','-c','user.email=fixture@example.invalid','commit','-qm','different')
        with self.assertRaisesRegex(ValueError,'changes|submodules|gitlink'):self.observe()


class ToolSelectionContractTests(unittest.TestCase):
    def test_configuration_mismatch_blocks_build(self):
        from unittest.mock import patch
        from build_native_idf import build_probe
        with tempfile.TemporaryDirectory() as td:
            out=Path(td); expected={'cc':{'sha256':'a'*64}}; observed={'cc':{'sha256':'b'*64}}
            with patch('build_native_idf.sdk_preflight',return_value=(out,out/'idf.py',{},{})), patch('build_native_idf.inventory',return_value={}), patch('build_native_idf.sdk_observation',return_value={}), patch('build_native_idf.exported_tools',return_value=expected), patch('build_native_idf.selected_tools',return_value=observed), patch('build_native_idf.run') as invoke:
                with self.assertRaisesRegex(ValueError,'identities differ'):build_probe(out)
            self.assertEqual([c.args[0][-1] for c in invoke.call_args_list],['reconfigure'])
            self.assertFalse((out/'native-receipt.json').exists())

    def test_drift_after_main_build_blocks_size_and_receipt(self):
        from unittest.mock import patch
        from build_native_idf import build_probe
        with tempfile.TemporaryDirectory() as td:
            out=Path(td); expected={'cc':{'sha256':'a'*64}}; observed={'cc':{'sha256':'b'*64}}
            with patch('build_native_idf.sdk_preflight',return_value=(out,out/'idf.py',{},{})), patch('build_native_idf.inventory',return_value={}), patch('build_native_idf.sdk_observation',return_value={}), patch('build_native_idf.exported_tools',return_value=expected), patch('build_native_idf.selected_tools',side_effect=[expected,observed]), patch('build_native_idf.run') as invoke:
                with self.assertRaisesRegex(ValueError,'identities differ'):build_probe(out)
            self.assertEqual([c.args[0][-1] for c in invoke.call_args_list],['reconfigure','build'])
            self.assertFalse((out/'native-receipt.json').exists())

    def test_actual_fixed_launcher_observation_detects_changed_file(self):
        import os,sys
        from build_native_idf import observe_tools, SDK_VERSION
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as td:
            root=Path(td);idf=root/'idf.py';idf.write_text('print("ESP-IDF v'+SDK_VERSION+'")\n')
            tool=root/'tool';tool.write_text('#!'+sys.executable+'\nimport sys\nprint("xtensa-esp-elf" if sys.argv[-1]=="-dumpmachine" else "fixture version")\n');tool.chmod(0o700)
            paths={'python':Path(sys.executable),'idf':idf,'cc':tool,'cxx':tool,'cmake':tool,'ninja':tool}
            a=observe_tools(paths,dict(os.environ),None)
            tool.write_text(tool.read_text()+'# changed bytes\n')
            b=observe_tools(paths,dict(os.environ),None)
            self.assertNotEqual(a['cc']['sha256'],b['cc']['sha256'])
            self.assertEqual(a['cc']['version'],b['cc']['version'])
            # Do not execute a changed configured compiler just to learn its version.
            with patch('build_native_idf.run',wraps=__import__('build_native_idf').run) as invoke:
                with self.assertRaisesRegex(ValueError,'identities differ'):observe_tools(paths,dict(os.environ),None,expected=a)
            self.assertFalse(any(Path(c.args[0][0])==tool for c in invoke.call_args_list))

    def test_prior_workshop_mismatch_stops_even_configuration(self):
        from unittest.mock import patch
        from build_native_idf import build_probe
        with tempfile.TemporaryDirectory() as td:
            out=Path(td); expected={'cc':{'sha256':'a'*64}}; observed={'cc':{'sha256':'b'*64}}
            with patch('build_native_idf.sdk_preflight',return_value=(out,out/'idf.py',{},{})), patch('build_native_idf.inventory',return_value={}), patch('build_native_idf.exported_tools',return_value=observed), patch('build_native_idf.run') as invoke:
                with self.assertRaisesRegex(ValueError,'identities differ'):build_probe(out,expected_tools=expected)
            invoke.assert_not_called()
            self.assertFalse((out/'native-receipt.json').exists())

    def test_preflight_evidence_digest_schema_and_duplicate_keys(self):
        import json
        from build_native_idf import read_preflight_tools, TOOL_NAMES, SDK_VERSION
        with tempfile.TemporaryDirectory() as td:
            path=Path(td)/'preflight-tools.json'
            tools={n:{'sha256':'a'*64,'version':'ESP-IDF v'+SDK_VERSION if n=='idf' else 'tool'} for n in TOOL_NAMES}
            path.write_text(json.dumps(tools)); observed,sha=read_preflight_tools(path)
            self.assertEqual(observed,tools)
            self.assertEqual(read_preflight_tools(path,sha)[0],tools)
            path.write_text(path.read_text()+' ')
            with self.assertRaisesRegex(ValueError,'identity changed'):read_preflight_tools(path,sha)
            path.write_text('{"cc":{},"cc":{}}')
            with self.assertRaisesRegex(ValueError,'Duplicate'):read_preflight_tools(path)
            path.write_text('{}')
            with self.assertRaisesRegex(ValueError,'inventory'):read_preflight_tools(path)

class GeneratedCompilerMetadataTests(unittest.TestCase):
    def test_real_metadata_shape_and_conflict(self):
        from build_native_idf import selected_paths
        with tempfile.TemporaryDirectory() as t:
            p=Path(t); cache=p/'CMakeCache.txt'; d=p/'CMakeFiles/3.31.10';d.mkdir(parents=True)
            original='CMAKE_CACHE_MAJOR_VERSION:INTERNAL=3\nCMAKE_CACHE_MINOR_VERSION:INTERNAL=31\nCMAKE_CACHE_PATCH_VERSION:INTERNAL=10\nCMAKE_COMMAND:INTERNAL=/opt/cmake\nCMAKE_MAKE_PROGRAM:FILEPATH=/opt/ninja\n'
            cache.write_text(original)
            (d/'CMakeCCompiler.cmake').write_text('set(CMAKE_C_COMPILER "/opt/xtensa-esp32s3-elf-gcc")\n')
            (d/'CMakeCXXCompiler.cmake').write_text('set(CMAKE_CXX_COMPILER "/opt/xtensa-esp32s3-elf-g++")\n')
            self.assertEqual(selected_paths(cache)['cc'],Path('/opt/xtensa-esp32s3-elf-gcc'))
            cache.write_text(original+'CMAKE_C_COMPILER:FILEPATH=/opt/wrong\n')
            with self.assertRaisesRegex(ValueError,'Conflicting'): selected_paths(cache)
            cache.write_text(original); (d/'CMakeCCompiler.cmake').unlink()
            with self.assertRaisesRegex(ValueError,'Missing'): selected_paths(cache)
    def test_real_cmake_launcher_identity(self):
        import os,shutil
        from build_native_idf import cmake_executable
        cmake=shutil.which('cmake')
        if not cmake: self.skipTest('CMake unavailable')
        with tempfile.TemporaryDirectory() as t:
            p=Path(t); wrapper=p/'cmake';wrapper.write_text('#!/bin/sh\nexec '+cmake+' "$@"\n');wrapper.chmod(0o700)
            self.assertEqual(cmake_executable(wrapper,dict(os.environ),p/'log'),Path(cmake).resolve())
