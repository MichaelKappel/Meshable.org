import json
import struct
import tempfile
import unittest
from pathlib import Path
from build_native_idf import SDK_COMMIT, SDK_VERSION, POLICY, TOOL_NAMES, check_outputs, digest, inventory, check_stack_reports
from verify_native_receipt import verify_receipt

class NativeReceiptTests(unittest.TestCase):
    def test_consistency_only_fixture_and_tampering(self):
        with tempfile.TemporaryDirectory() as td:
            base=Path(td);build=base/'build';build.mkdir();config=base/'sdkconfig'
            config.write_text('CONFIG_IDF_TARGET="esp32s3"\nCONFIG_SPIRAM=y\nCONFIG_SPIRAM_MODE_QUAD=y\nCONFIG_ESPTOOLPY_FLASHSIZE_16MB=y\nCONFIG_APP_REPRODUCIBLE_BUILD=y\nCONFIG_FATFS_LFN_HEAP=y\nCONFIG_FATFS_MAX_LFN=64\nCONFIG_FATFS_VOLUME_COUNT=1\nCONFIG_MBEDTLS_AES_C=y\nCONFIG_MBEDTLS_GCM_C=y\nCONFIG_MBEDTLS_HKDF_C=y\n')
            from test_native_flash_plan import named_image
            from version import project_version
            app=named_image(project_version()+'-pager')
            binfile=build/'meshable_native_probe.bin';binfile.write_bytes(app)
            elf=bytearray(52);elf[:6]=b'\x7fELF\x01\x01';struct.pack_into('<H',elf,18,94)
            (build/'meshable_native_probe.elf').write_bytes(elf)
            from test_native_flash_plan import fixture
            fixture(build,config)
            from test_native_repeat import synthetic_stack
            synthetic_stack(build)
            log=base/'build.log';log.write_text('Synthetic format fixture, NOT compiler output\n')
            obj={'schema':3,'classification':'compile-only; no physical approval','sdk_version':SDK_VERSION,'sdk_commit':SDK_COMMIT,'sdk_submodules':' '+'0'*40+' synthetic','target':'esp32s3','policy':POLICY,'sdk_tools_sha256':'a'*64,'tools':{n:{'sha256':'b'*64,'version':'ESP-IDF v'+SDK_VERSION if n=='idf' else 'synthetic tool'} for n in TOOL_NAMES},'sources':inventory(),'artifacts':check_outputs(build,config),'stack_usage':check_stack_reports(build),'build_log_sha256':digest(log)}
            r=base/'native-receipt.json';r.write_text(json.dumps(obj));self.assertEqual(verify_receipt(base),obj)
            for key,value in [('sources',{}),('target','esp32'),('sdk_submodules',''),('artifacts',{}),('schema',True)]:
                r.write_text(json.dumps(dict(obj,**{key:value})))
                with self.assertRaises(ValueError):verify_receipt(base)
            r.write_text(json.dumps(obj))
            from native_flash_plan import stage
            out=base.parent / (base.name+'-candidate')
            out.mkdir(mode=0o700)
            try:
                stage(base,out)
                self.assertEqual({x.name for x in out.iterdir()}, {'flash-plan.json','bootloader.bin','partition-table.bin','meshable_native_probe.bin'})
                with self.assertRaises(ValueError):stage(base,out)
            finally:
                import shutil
                shutil.rmtree(out)
            from prepare_native_candidate import prepare
            with tempfile.TemporaryDirectory() as a, tempfile.TemporaryDirectory() as b:
                first=prepare(a,base); second=prepare(b,base)
                self.assertEqual(first.read_bytes(),second.read_bytes())
                with self.assertRaises(ValueError):prepare(a,base)
            boot=build/'bootloader/bootloader.bin'; loader=boot.read_bytes(); boot.write_bytes(loader+b'tamper')
            with self.assertRaisesRegex(ValueError,'artifact|image'):verify_receipt(base)
            boot.write_bytes(loader)
            r.write_text(json.dumps(obj));binfile.write_bytes(app+b'bad')
            with self.assertRaisesRegex(ValueError,'artifact|image'):verify_receipt(base)
            binfile.write_bytes(app);log.write_text('tampered')
            with self.assertRaisesRegex(ValueError,'log hash'):verify_receipt(base)
