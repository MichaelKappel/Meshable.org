"""Build and prepare one private compile-only ZIP; never access a device or publish."""
import argparse
import io
import json
import os
import subprocess
import tempfile
from pathlib import Path
import sys
from zipfile import ZipFile, ZipInfo, ZIP_STORED
from build_native_idf import ROOT, build_probe
from native_flash_plan import stage, inspect
from verify_native_receipt import verify_receipt
sys.path.insert(0, str(ROOT/'backend'))
from app.domain.candidate_review import inspect_bundle, bounded_file
from app.domain.flash_validation import NAMES, LIMIT


def prepare(work, evidence=None, repeat_evidence=None, complete_repeat=False, *, hosted=False, historical=False):
    if historical and (not hosted or evidence is None or repeat_evidence is None or complete_repeat):
        raise ValueError("Historical recovery requires two fixed hosted receipts")
    if hosted:
        from hosted_native_paths import hosted_work
        work=hosted_work(ROOT, work, leaf='candidate')
        if complete_repeat or evidence is None or repeat_evidence is None:
            raise ValueError('Hosted candidate requires both existing receipts')
        evidence=hosted_work(ROOT, evidence, leaf='first')
        repeat_evidence=hosted_work(ROOT, repeat_evidence, leaf='second')
        if work.parent!=evidence.parent or work.parent!=repeat_evidence.parent:
            raise ValueError('Cannot mix hosted build attempts')
    else:
        work=Path(work).resolve()
    if not work.is_dir() or (not hosted and work.is_relative_to(ROOT)) or any(work.iterdir()):
        raise ValueError('Use an existing empty private directory outside source')
    if os.name == "posix" and work.stat().st_mode & 0o077:
        raise ValueError("Restrict the private work directory to mode 700")
    if complete_repeat and (evidence is None or repeat_evidence is not None):
        raise ValueError("--complete-repeat requires only --evidence")
    provided = evidence is not None
    if evidence is None:
        if repeat_evidence is not None: raise ValueError("--repeat-evidence requires --evidence")
        evidence=work/'evidence'; evidence.mkdir(mode=0o700)
        build_probe(evidence)
        repeat_evidence=work/'repeat-evidence'; repeat_evidence.mkdir(mode=0o700)
        build_probe(repeat_evidence)
    else:
        evidence=Path(evidence).resolve()
        if work.is_relative_to(evidence) or evidence.is_relative_to(work):
            raise ValueError('Keep existing evidence separate from output')
    if complete_repeat:
        # Retain the verified first receipt; rebuild only the missing second observation.
        first=verify_receipt(evidence,historical=historical)
        repeat_evidence=work/'repeat-evidence'; repeat_evidence.mkdir(mode=0o700)
        build_probe(repeat_evidence)
        if verify_receipt(evidence,historical=historical)!=first:
            raise ValueError('First receipt changed during repeat build')
    if repeat_evidence is not None:
        from verify_native_receipt import compare_receipts
        repeat_evidence=Path(repeat_evidence).resolve()
        if provided and not complete_repeat and (work.is_relative_to(repeat_evidence) or repeat_evidence.is_relative_to(work)):
            raise ValueError("Keep repeat evidence separate from output")
        comparison=compare_receipts(evidence,repeat_evidence,historical=historical)
        with (work/'repeat-comparison.json').open('x') as f:
            json.dump(comparison,f,indent=2,sort_keys=True); f.write('\n')
    else:
        print('Single receipt only; repeat-build consistency NOT established.')
    expected_receipt=verify_receipt(evidence,historical=historical)
    expected_plan=inspect(evidence/'build',evidence/'sdkconfig')
    files=work/'files'; files.mkdir(mode=0o700)
    if stage(evidence,files,hosted=hosted,historical=historical)!=expected_plan:
        raise ValueError('Staged layout differs from verified input')
    if repeat_evidence is not None and compare_receipts(evidence,repeat_evidence,historical=historical)!=comparison:
        raise ValueError("Repeat evidence changed during staging")
    stream=io.BytesIO()
    with ZipFile(stream,'w',ZIP_STORED) as z:
        for name in ('flash-plan.json',*NAMES):
            info=ZipInfo(name,date_time=(1980,1,1,0,0,0)); info.external_attr=0o100600<<16
            z.writestr(info,bounded_file(files/name,65536 if name=='flash-plan.json' else LIMIT))
    raw=stream.getvalue(); details=inspect_bundle(raw)
    if (details['plan']!=expected_plan or verify_receipt(evidence,historical=historical)!=expected_receipt or
        inspect(evidence/'build',evidence/'sdkconfig')!=expected_plan):
        raise ValueError('Candidate or source evidence changed before publication')
    if repeat_evidence is not None and compare_receipts(evidence,repeat_evidence,historical=historical)!=comparison:
        raise ValueError('Repeat evidence changed before publication')
    output=work/'meshable-candidate.zip'
    fd,tmp=tempfile.mkstemp(prefix='.candidate-',dir=work)
    try:
        with os.fdopen(fd,'wb') as f:
            f.write(raw)
            f.flush()
            os.fsync(f.fileno())
        os.link(tmp,output)
    finally:
        os.unlink(tmp)
    print('Candidate SHA-256:',details['sha256'])
    if hosted:
        print('Private candidate prepared. Review saved owner report; NOT approved for flashing.')
    else:
        print('Upload',output,'to /admin. Compile-only; NOT approved for flashing.')
    return output


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('work',type=Path,help='Existing empty private output directory')
    p.add_argument('--evidence',type=Path,help='Reuse a verified existing receipt instead of building')
    p.add_argument('--repeat-evidence',type=Path,help='Second matching receipt for repeat comparison')
    p.add_argument('--complete-repeat',action='store_true',help='Build only the missing second receipt after verifying --evidence')
    p.add_argument('--hosted',action='store_true',help='Fixed root-local candidate slot only')
    a=p.parse_args()
    try:prepare(a.work,a.evidence,a.repeat_evidence,a.complete_repeat,hosted=True) if a.hosted else prepare(a.work,a.evidence,a.repeat_evidence,a.complete_repeat);return 0
    except (OSError,ValueError,TypeError,KeyError,AttributeError,subprocess.SubprocessError) as exc:
        print('Candidate preparation failed:',exc,file=sys.stderr);return 1

if __name__=='__main__':sys.exit(main())
