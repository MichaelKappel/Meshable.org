"""Fixture-only evidence for automatic publication; never a runnable firmware."""
import hashlib
import io
import json
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from zipfile import ZipFile, ZIP_STORED
from test_native_flash_plan import fixture
from native_flash_plan import inspect, FILES
from app.application import experimental_release as release
from version import project_version, revision
VERSION, REV = project_version(), revision()

IDENTITY = ['a'*64, 'b'*64]

def image(payload):
    payload += b'\0' * (-len(payload)%4)
    head=bytearray(24)
    head[0],head[1],head[2],head[3],head[12],head[23]=0xe9,1,2,0x4f,9,1
    data=bytes(head)+struct.pack('<II',0x3fc80000,len(payload))+payload
    checksum=0xef
    for b in payload: checksum ^= b
    data+=bytes(15-len(data)%16)+bytes([checksum])
    return data+hashlib.sha256(data).digest()

class AutoReleaseTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name)
        self.slot=self.root/'meshable-private/hosted-native/build-v195'
        for d in (self.root/'meshable-private',self.slot.parent,self.slot,self.slot/'candidate'):
            d.mkdir(mode=0o700)
        self.build=self.root/'build';self.build.mkdir()
        self.config=self.root/'sdkconfig';self.config.write_text('')
        fixture(self.build,self.config)
        self.bundle=self.slot/'candidate/meshable-candidate.zip'
    def build_result(self, marker):
        (self.build/'meshable_native_probe.bin').write_bytes(image(marker))
        stream=io.BytesIO()
        with ZipFile(stream,'w',ZIP_STORED) as z:
            z.writestr('flash-plan.json',json.dumps(inspect(self.build,self.config)))
            for path,name in FILES.items(): z.writestr(name,(self.build/path).read_bytes())
        raw=stream.getvalue();self.bundle.write_bytes(raw)
        row=dict(identity=IDENTITY,status='complete', state='candidate-review-pending',
                 sdk_commit='880a203ae603d08a94d06aa01e0d6761958e5e9e',source_inventory_sha256=IDENTITY[1],
                 candidate_sha256=hashlib.sha256(raw).hexdigest())
        row['experimental_release']=release.describe(self.slot,row)
        terminal=self.slot/'result.json'
        terminal.write_text(json.dumps(row));terminal.chmod(0o600)
        return row
    @patch('app.application.hosted_native_status.revision_build_status',return_value={'state':'candidate-review-pending'})
    def test_completed_runtime_auto_availability_and_mutation(self, _):
        row=self.build_result(release.RUNTIME_MARKER)
        self.assertTrue(row['experimental_release'])
        public, manifest, parts=release.current(self.root,'0.1.195',IDENTITY[0])
        self.assertEqual(public['channel'],'experimental')
        self.assertEqual(manifest['builds'][0]['chipFamily'],'ESP32-S3')
        self.assertEqual([p['offset'] for p in manifest['builds'][0]['parts']],[0,0x8000,0x10000])
        self.assertEqual(len(parts),3)
        self.assertIsNone(release.current(self.root,'0.1.195','c'*64))
        self.bundle.write_bytes(self.bundle.read_bytes()+b'x')
        self.assertIsNone(release.current(self.root,'0.1.195',IDENTITY[0]))
    def test_diagnostic_stays_private(self):
        row=self.build_result(b'detached synthetic diagnostic')
        self.assertIsNone(row['experimental_release'])
        self.assertIsNone(release.current(self.root,'0.1.195',IDENTITY[0]))
    def test_no_terminal_no_offer(self):
        self.assertIsNone(release.current(self.root,'0.1.195',IDENTITY[0]))

    def test_current_build_with_full_ledger_and_no_status_mock(self):
        from app.application.hosted_native_status import BUILD_STAGES
        self.slot=self.slot.with_name('build-' + REV)
        self.slot.mkdir(mode=0o700)
        (self.slot/'candidate').mkdir(mode=0o700)
        self.bundle=self.slot/'candidate/meshable-candidate.zip'
        row=self.build_result(release.RUNTIME_MARKER)
        self.bundle.chmod(0o600)
        records=self.slot.parent/'setup-recovery'
        records.mkdir(mode=0o700)
        for stage in BUILD_STAGES:
            path=records/(REV + '-stage-'+stage+'.json')
            path.write_text(json.dumps(dict(identity=IDENTITY,stage=stage)))
            path.chmod(0o600)
        def save(name):
            path=self.slot/name
            path.parent.mkdir(mode=0o700,exist_ok=True)
            path.write_text(json.dumps({'fixture':name}))
            path.chmod(0o600)
            return hashlib.sha256(path.read_bytes()).hexdigest()
        row.update(receipt_sha256=[save(d+'/native-receipt.json') for d in ('first','second')],
                   inspection_sha256=[save(d+'/offline-inspection.json') for d in ('first','second')],
                   preflight_tools_sha256=save('preflight/preflight-tools.json'),
                   summary_sha256=save('summary.json'))
        (self.slot/'result.json').write_text(json.dumps(row))
        def current():
            return release.current(self.root,VERSION,IDENTITY[0])
        public,manifest,parts=current()
        self.assertEqual(public['version'],VERSION)
        self.assertEqual(len(parts),3)
        self.assertTrue(all(p['path'].rsplit('/',1)[-1] in parts for p in manifest['builds'][0]['parts']))
        (self.slot/'second/native-receipt.json').write_text('{}')
        self.assertIsNone(current())

    def test_deck_profile_never_matches_pager(self):
        self.slot=self.slot.with_name('build-deck-' + REV)
        self.slot.mkdir(mode=0o700)
        (self.slot/'candidate').mkdir(mode=0o700)
        self.bundle=self.slot/'candidate/meshable-candidate.zip'
        first=self.slot/'first'
        first.mkdir(mode=0o700)
        self.config=self.config.rename(first/'sdkconfig')
        for marker in (release.RUNTIME_MARKER,release.RUNTIME_MARKER+release.DECK_MARKER):
            self.assertIsNone(self.build_result(marker)['experimental_release'])
        row=self.build_result(release.DECK_MARKER)
        self.assertEqual(row['experimental_release']['profile'],release.profile(True))
        self.assertIsNone(release.inspect_runtime(self.bundle.read_bytes(),row['candidate_sha256']))
        with patch('app.application.hosted_native_status.revision_build_status',return_value={'state':'candidate-review-pending'}):
            public, manifest, _=release.current(self.root,VERSION,IDENTITY[0],deck=True)
            self.assertEqual(public['device'],release.DECK_DEVICE)
            self.assertTrue(all(p['path'].startswith(release.PREFIX+'deck/') for p in manifest['builds'][0]['parts']))
            self.assertIsNone(release.current(self.root,VERSION,IDENTITY[0]))
