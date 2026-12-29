from contextlib import contextmanager
import shutil
import tempfile
import unittest
from pathlib import Path
from hardware_research import RAW, MANIFEST, LEDGER, REGISTRY, verify_hardware
from package import ROOT, check_file

@contextmanager
def corpus():
    """A copy of the reports and the records about them, which is in order."""
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        shutil.copytree(ROOT/RAW,root/RAW)
        for p in (MANIFEST,LEDGER,REGISTRY):shutil.copyfile(ROOT/p,root/p)
        shutil.copytree(ROOT/'.uai',root/'.uai')
        shutil.copytree(ROOT/'firmware',root/'firmware')
        verify_hardware(root)
        yield root


class HardwareResearchTests(unittest.TestCase):
    def test_intake_and_packager(self):
        originals, sections, focused, figures = verify_hardware(ROOT)
        self.assertEqual(len(originals),10)
        self.assertEqual(figures,73)
        self.assertEqual(sections,405)
        self.assertEqual(focused,55)
        self.assertGreater(sections,focused)
        self.assertGreater(focused,0)
        for p in originals:
            self.assertEqual(check_file(p),p.read_bytes())

    def test_missing_and_changed_original_and_ledger(self):
        with corpus() as root:
            p=root/RAW/'LoRa Regional Frequency Plans.md';data=p.read_bytes();p.write_bytes(data+b'changed')
            with self.assertRaisesRegex(ValueError,'digest'):verify_hardware(root)
            p.write_bytes(data)
            ledger=root/LEDGER;s=ledger.read_text();row=next(l for l in s.splitlines() if l.startswith('| H01-S') and 'triaged;' in l)
            for bad in (s.replace(row+'\n',''),s+row+'\n',s.replace(row,row.replace('requires independent verification','accepted constraint'))):
                ledger.write_text(bad)
                with self.assertRaises(ValueError):verify_hardware(root)
            ledger.write_text(s);verify_hardware(root)
            (root/RAW/'extra.md').write_text('extra')
            with self.assertRaisesRegex(ValueError,'inventory'):verify_hardware(root)

    def test_focused_routes_cannot_disappear_or_move(self):
        with corpus() as root:
            p=root/'.uai/constraints.uai'; original=p.read_text()
            line=next(l for l in original.splitlines() if l.startswith('- **H01-S002**'))
            for changed in (original.replace(line+'\n',''), original+line+'\n',
                            original.replace(line,line.replace('Require exact','Ignore exact')),
                            original.replace(line,line.replace('#1-exact-product-identification-and-variant-architecture','#storage-architecture')),
                            original.replace('## Hardware research-backed guidance','## Incorrect heading')):
                self.assertNotEqual(original,changed)
                p.write_text(changed)
                with self.assertRaises(ValueError):verify_hardware(root)
            p.write_text(original.replace(line+'\n',''))
            other=root/'.uai/architecture.uai'; other.write_text(other.read_text()+line+'\n')
            with self.assertRaises(ValueError):verify_hardware(root)
            other.write_text((ROOT/'.uai/architecture.uai').read_text());p.write_text(original)
            verify_hardware(root)

            # Even a coherent-looking demotion with corrected counts and no route is rejected.
            ledger=root/LEDGER; original_ledger=ledger.read_text()
            row=next(l for l in original_ledger.splitlines() if l.startswith('| H01-S002 |'))
            fields=[x.strip() for x in row.strip('|').split('|')]
            fields[4]=fields[4].replace('#hardware-research-backed-guidance','')
            fields[8]='requires independent verification';fields[11]='triaged; semantic review pending'
            ledger.write_text(original_ledger.replace(row,'| '+' | '.join(fields)+' |').replace('| H01 | 39 | 5 | 34 |','| H01 | 39 | 4 | 35 |'))
            p.write_text(original.replace(line+'\n',''))
            with self.assertRaisesRegex(ValueError,'demoted'):verify_hardware(root)
            ledger.write_text(original_ledger);p.write_text(original)
            registry=root/REGISTRY; original_registry=registry.read_text()
            cross=next(l for l in original_registry.splitlines() if l.startswith('| H01-S002 |'))
            for changed in (original_registry.replace(cross+'\n',''),original_registry+cross+'\n'):
                registry.write_text(changed)
                with self.assertRaisesRegex(ValueError,'crosswalk'):verify_hardware(root)
            registry.write_text(original_registry);verify_hardware(root)

    def test_h10_focused_integrity(self):
        with corpus() as root:
            ledger=root/LEDGER; old=ledger.read_text()
            row=next(l for l in old.splitlines() if l.startswith('| H10-S001 |'))
            for changed in (old.replace(row+'\n',''),old+row+'\n',old.replace(row,row.replace('Keep independent','Ignore independent')),old.replace(row,row.replace('architecture.uai','constraints.uai')),old.replace(row,row.replace('focused review; remaining claims pending','triaged; semantic review pending'))):
                ledger.write_text(changed)
                with self.assertRaises(ValueError):verify_hardware(root)
            ledger.write_text(old)
            owner=root/'.uai/architecture.uai'; text=owner.read_text()
            route=next(l for l in text.splitlines() if l.startswith('- **H10-S001**'))
            for changed in (text.replace(route+'\n',''),text+route+'\n',text.replace(route,route.replace('#global-lora-and-lorawan-regional-frequency-plans-regulatory-compliance-channel-architecture-and-deployment-playbook','#incorrect-anchor'))):
                self.assertNotEqual(text,changed)
                owner.write_text(changed)
                with self.assertRaises(ValueError):verify_hardware(root)
            owner.write_text(text)
            registry=root/REGISTRY; text=registry.read_text(); cross=next(l for l in text.splitlines() if l.startswith('| H10-S001 |'))
            registry.write_text(text.replace(cross+'\n',''))
            with self.assertRaises(ValueError):verify_hardware(root)
            registry.write_text(text);verify_hardware(root)
