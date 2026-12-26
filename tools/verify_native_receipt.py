"""Verify native receipt consistency and compare two repeat-build observations.
Neither verifies builder authenticity, complete dependency custody or physical approval.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
from build_native_idf import SDK_COMMIT, SDK_VERSION, POLICY, TOOL_NAMES, MAP, check_outputs, digest, inventory, check_stack_reports, stack_summary, validate_tool_evidence
from native_flash_plan import regular, inspect, FILES


def unique_object(pairs):
    obj={}
    for k,v in pairs:
        if k in obj: raise ValueError('Duplicate JSON field: '+k)
        obj[k]=v
    return obj


def hash_string(x):
    return isinstance(x,str) and re.fullmatch(r'[a-f0-9]{64}',x) is not None


# Explicit migration of the two owner-returned v186 receipt identities only.
V186_SOURCE_SHA256 = 'e99061fc32bf488595bdfc27031486c2c56f7e242a16dba63435fc2773b5e9da'
V186_RECEIPTS = ('7c4841894410b304db0edcb25bc07ae33d09a97e234a9efd584a671169b27e59',
                 '88cbdd5c35895d4643673145abc9997c3d6364ebdc350e6819ea780eb7e3e5b9')


def verify_receipt(directory, *, historical=False):
    base=Path(directory).resolve()
    receipt=regular(base,'native-receipt.json',2*1024*1024)
    obj=json.loads(receipt.read_text(),object_pairs_hook=unique_object)
    keys={'schema','classification','sdk_version','sdk_commit','sdk_submodules','sdk_tools_sha256',
          'target','policy','tools','sources','artifacts','stack_usage','build_log_sha256'}
    if not isinstance(obj,dict) or set(obj)!=keys or type(obj['schema']) is not int or obj['schema']!=3:
        raise ValueError('Unexpected native receipt schema; use a matching historical reader for schemas 1 and 2')
    if (obj['classification'],obj['sdk_version'],obj['sdk_commit'],obj['target'])!=('compile-only; no physical approval',SDK_VERSION,SDK_COMMIT,'esp32s3'):
        raise ValueError('Native receipt target, SDK or classification mismatch')
    subs=obj['sdk_submodules']
    if not isinstance(subs,str) or not subs.strip() or any(not re.fullmatch(r' [a-f0-9]{40} .+',line) for line in subs.splitlines()):
        raise ValueError('Missing or inconsistent SDK submodule status')
    if obj['policy']!=POLICY or not hash_string(obj['sdk_tools_sha256']):
        raise ValueError('Native receipt build policy or SDK tools manifest mismatch')
    validate_tool_evidence(obj['tools'])
    if historical:
        sources=obj['sources']
        if (not isinstance(sources,dict) or not all(isinstance(k,str) and hash_string(v) for k,v in sources.items())
                or hashlib.sha256(json.dumps(sources,sort_keys=True,separators=(',',':')).encode()).hexdigest()!=V186_SOURCE_SHA256
                or digest(receipt) not in V186_RECEIPTS):
            raise ValueError('Historical v186 receipt identity mismatch')
    elif obj['sources']!=inventory(): raise ValueError('Native receipt source inventory mismatch')
    # Check every artifact through bounded, nonsymlinked paths before hashing.
    if (base/'build').resolve()!=base/'build': raise ValueError('Unsafe native build directory')
    expected=check_outputs(base/'build',base/'sdkconfig',historical=historical)
    artifacts=obj['artifacts']
    if not isinstance(artifacts,dict) or any(not isinstance(v,dict) or type(v.get('bytes')) is not int for v in artifacts.values()) or artifacts!=expected:
        raise ValueError('Native artifact hash, size or configuration mismatch')
    # Canonical JSON equality rejects boolean/float substitutions for integers.
    if json.dumps(obj['stack_usage'],sort_keys=True)!=json.dumps(check_stack_reports(base/'build'),sort_keys=True):
        raise ValueError('Native stack report hash, inventory or parsed values mismatch')
    if obj['build_log_sha256']!=digest(regular(base,'build.log',64*1024*1024)):
        raise ValueError('Native build log hash mismatch')
    return obj


def compare_receipts(first,second, *, historical=False):
    a,b=Path(first).resolve(),Path(second).resolve()
    if a==b or a.is_relative_to(b) or b.is_relative_to(a):
        raise ValueError('Require two separate, nonnested evidence directories')
    left,right=verify_receipt(a,historical=historical),verify_receipt(b,historical=historical)
    if historical and (digest(a/'native-receipt.json'),digest(b/'native-receipt.json'))!=V186_RECEIPTS:
        raise ValueError('Historical receipt pair order or identity mismatch')
    fields=('sdk_commit','sdk_version','sdk_submodules','sdk_tools_sha256','policy','tools','target','sources')
    changed=[k for k in fields if left[k]!=right[k]]
    if changed: raise ValueError('Repeat-build input mismatch: '+', '.join(changed))
    required=sorted(set(FILES)|{'sdkconfig'})
    differs=[k for k in required if left['artifacts'][k]!=right['artifacts'][k]]
    # Compare interpreted flash layout, not path-dependent raw JSON text.
    if inspect(a/'build',a/'sdkconfig')!=inspect(b/'build',b/'sdkconfig'):
        differs.append('flash layout')
    if differs: raise ValueError('Repeat-build output mismatch: '+', '.join(differs))
    return {'classification':'matching compile-only observations; no builder authentication or physical approval',
            'matching_required_artifacts':required,'elf_identical':left['artifacts']['meshable_native_probe.elf']==right['artifacts']['meshable_native_probe.elf'],
            'map_identical':left['artifacts'][MAP]==right['artifacts'][MAP],
            'flasher_json_identical':left['artifacts']['flasher_args.json']==right['artifacts']['flasher_args.json'],
            'stack_summary_identical':stack_summary(left['stack_usage'])==stack_summary(right['stack_usage']),
            'receipt_sha256':[digest(a/'native-receipt.json'),digest(b/'native-receipt.json')]}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory',type=Path)
    parser.add_argument('--compare',type=Path,help='Compare another separate receipt; not independent-builder proof')
    args=parser.parse_args()
    try:
        if args.compare: print(json.dumps(compare_receipts(args.directory,args.compare),indent=2,sort_keys=True))
        else:
            verify_receipt(args.directory)
            print('Native receipt consistency verified; no builder authentication or physical approval.')
        return 0
    except (OSError,ValueError,TypeError,KeyError,AttributeError) as exc:
        print('Native receipt rejected:',exc,file=sys.stderr);return 1

if __name__=='__main__':sys.exit(main())
