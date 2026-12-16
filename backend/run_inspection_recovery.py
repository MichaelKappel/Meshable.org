#!/usr/bin/env python3
"""Owner-invoked inspection-only recovery of the exact v186 receipts.
No build, install, deployment or HTTP launch. Invoke with no arguments, status, or read-only review.
"""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import stat
import subprocess
import sys

IDENTITY = ('0c86765daa69b0cd5fa7c3b37bcff7166fbf70373ecc5d4193e4d0b9b2331097',
            'e99061fc32bf488595bdfc27031486c2c56f7e242a16dba63435fc2773b5e9da')
RECEIPTS = ['7c4841894410b304db0edcb25bc07ae33d09a97e234a9efd584a671169b27e59',
            '88cbdd5c35895d4643673145abc9997c3d6364ebdc350e6819ea780eb7e3e5b9']
FAILURE_LOG = 'e433b4546615b621670a2f17115f8ba1652c67629b562552a52a5dd25818c809'
RECOVERY = 'inspection-recovery'
STAGES = ('validated', 'sdk-export', 'tool-verification', 'first-inspection',
          'second-inspection', 'summary', 'candidate', 'final-consistency')


def corrected_nm(base, receipt, tools_root):
    """Use v186's existing validated metadata parser, not a cache-only parser."""
    from build_native_idf import digest, selected_paths
    from native_flash_plan import regular
    cache = regular(base/'build', 'CMakeCache.txt', 4*1024*1024)
    raw = selected_paths(cache)['cxx']
    compiler = raw.resolve(strict=True)
    tools_root = tools_root.resolve(strict=True)
    if not compiler.is_relative_to(tools_root) or not compiler.is_file():
        raise ValueError('Compiler outside recorded private toolchain')
    if digest(compiler) != receipt['tools']['cxx']['sha256']:
        raise ValueError('Selected target compiler changed')
    if not re.fullmatch(r'xtensa-(?:esp|esp32s3)-elf-g\+\+', raw.name):
        raise ValueError('Unrecognized Xtensa compiler name')
    nm = raw.with_name(raw.name[:-3]+'nm').resolve(strict=True)
    if not nm.is_relative_to(tools_root) or not nm.is_file() or not os.access(nm, os.X_OK):
        raise ValueError('Missing or unsafe selected toolchain nm')
    return nm


def initialize():
    sys.dont_write_bytecode = True
    script = Path(__file__).absolute()
    if script.resolve(strict=True) != script or script.parent.name != 'backend' or script.name != 'run_inspection_recovery.py':
        raise ValueError('Use canonical inspection recovery entry')
    info = script.stat()
    if not stat.S_ISREG(info.st_mode) or info.st_uid != os.geteuid() or info.st_mode & 0o022:
        raise ValueError('Unsafe helper ownership or permissions')
    root = script.parents[1]
    if sys.platform != 'linux' or os.geteuid() == 0:
        raise ValueError('Unprivileged Linux account required')
    sys.path[:0] = [str(root/'tools'), str(root/'backend')]
    bootstrap = root/'backend/source_bootstrap.py'
    if bootstrap.resolve(strict=True) != bootstrap:
        raise ValueError('Unsafe bootstrap')
    raw = bootstrap.read_bytes()
    scope = {'__name__': '_meshable_source_bootstrap'}
    exec(compile(raw, str(bootstrap), 'exec', dont_inherit=True), scope)
    generation = scope['install'](root/'backend', hashlib.sha256(raw).hexdigest())
    from app.deployment import read_expected
    expected = read_expected(root/'backend')
    if not expected or any(expected['files'].get(k) != v for k,v in generation.source_digests.items()):
        raise ValueError('Loaded source differs from manifest')
    from build_native_idf import ROOT
    from hosted_native_paths import hosted_base
    from hosted_worker_preflight import source_identity
    if ROOT != root or expected['project_version'] != '0.1.193':
        raise ValueError('Recovery requires the reviewed v193 source')
    global CURRENT_IDENTITY
    CURRENT_IDENTITY=source_identity()
    return script, root, hosted_base(root)


def checked_inputs(base):
    from app.application.hosted_native_status import read_record, build_recovery_source
    from build_native_idf import digest, inventory, read_preflight_tools
    from hosted_native_paths import checked_directory
    from native_flash_plan import regular
    from verify_native_receipt import compare_receipts, verify_receipt, unique_object
    setup = build_recovery_source(base)
    work = checked_directory(base/'build-recovery')
    failure = read_record(work/'failure.json')
    if (failure.get('identity') != list(IDENTITY) or failure.get('state') != 'failed'
            or failure.get('stage') != 'offline-inspection' or failure.get('exit_code') != 1
            or failure.get('error_kind') != 'CalledProcessError'):
        raise ValueError('Not the observed v186 inspection failure')
    if any(os.path.lexists(work/name) for name in ('result.json','workshop-result.json','candidate','summary.json')):
        raise ValueError('Unexpected later workshop evidence; preserve and review')
    if digest(regular(work,'first-inspection.log',65536)) != FAILURE_LOG:
        raise ValueError('Inspection failure log differs from owner evidence')
    records = checked_directory(base/'setup-recovery')
    for name in ('started','source-inventory','sdk-pin','preflight','first','second','repeat-comparison','offline-inspection'):
        row = read_record(records/('retry-stage-'+name+'.json'))
        if row.get('identity') != list(IDENTITY) or row.get('stage') != name:
            raise ValueError('Prior build-stage record mismatch')
    for name in ('public-summary','private-candidate','final-consistency'):
        if os.path.lexists(records/('retry-stage-'+name+'.json')):
            raise ValueError('Unexpected later build stage')
    before = json.loads(regular(work,'source-inventory.json',1024*1024).read_text(),object_pairs_hook=unique_object)
    if hashlib.sha256(json.dumps(before,sort_keys=True,separators=(',',':')).encode()).hexdigest()!=IDENTITY[1]:
        raise ValueError('Original source inventory differs from v186')
    left,right = (checked_directory(work/name) for name in ('first','second'))
    comparison = compare_receipts(left,right,historical=True)
    saved = json.loads(regular(work,'repeat-comparison.json',65536).read_text(),object_pairs_hook=unique_object)
    if comparison != saved or comparison['receipt_sha256'] != RECEIPTS:
        raise ValueError('Original receipt comparison changed')
    preflight,preflight_hash = read_preflight_tools(checked_directory(work/'preflight')/'preflight-tools.json')
    for leaf in (left,right):
        receipt = verify_receipt(leaf,historical=True)
        if receipt['tools'] != preflight or any(receipt[k] != setup['observation'][k] for k in ('sdk_submodules','sdk_tools_sha256')):
            raise ValueError('Original preflight or SDK receipt differs')
    return work,left,right,setup,comparison,preflight,preflight_hash


def save(slot,name,data):
    from hosted_native_build import write_record
    write_record(slot/name, {'identity':list(CURRENT_IDENTITY),'original_identity':list(IDENTITY),**data})


def marker(slot, stage):
    from hosted_worker_preflight import source_identity
    if source_identity() != CURRENT_IDENTITY:
        raise ValueError('Source changed during recovery')
    save(slot,'stage-'+stage+'.json',{'stage':stage})


def failure(slot,stage,exc,inspection_step=None):
    # Only fixed stage and exception class go to the terminal. Details stay private.
    with (slot/'error.txt').open('x',encoding='utf-8') as f:
        f.write(type(exc).__name__+': '+str(exc)[:4096]+'\n')
    from app.application.hosted_native_status import failure_reason, INSPECTION_STEPS
    row={'state':'interrupted' if isinstance(exc,KeyboardInterrupt) else 'failed',
         'stage':stage,'error_kind':type(exc).__name__,
         'exit_code':exc.returncode if isinstance(exc,subprocess.CalledProcessError) else None,
         'flashing_enabled':False,'build_authorized':False}
    row['reason_code']=failure_reason(exc)
    if stage in ('first-inspection','second-inspection') and inspection_step in INSPECTION_STEPS:
        row['inspection_step']=inspection_step
    save(slot,'failure.json',row)
    print(json.dumps(row,sort_keys=True),flush=True)
    return 1


def status(base):
    from app.application.hosted_native_status import read_record
    from hosted_native_paths import checked_directory
    fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try:
        try: fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB); active=False
        except BlockingIOError: active=True
        slot=base/RECOVERY
        if not os.path.lexists(slot):
            return {'state':'operation_busy' if active else 'not_started'}
        checked_directory(slot)
        from app.application.hosted_native_status import V188_IDENTITY, owner_v188_result
        accepted_identity=CURRENT_IDENTITY
        if not active and os.path.lexists(slot/'result.json'):
            prior=read_record(slot/'result.json')
            if prior['identity']==list(V188_IDENTITY):
                owner_v188_result(prior);accepted_identity=V188_IDENTITY
        stage=None
        for name in STAGES:
            path=slot/('stage-'+name+'.json')
            if os.path.lexists(path):
                row=read_record(path)
                if row['identity']!=list(accepted_identity) or row.get('original_identity')!=list(IDENTITY) or row.get('stage')!=name:
                    raise ValueError('Recovery marker mismatch')
                stage=name
        from app.application.hosted_native_status import inspection_steps
        steps=inspection_steps(slot,accepted_identity,stage)
        if active: return dict(state='active',stage=stage,**steps)
        present=[name for name in ('result.json','failure.json') if os.path.lexists(slot/name)]
        if len(present)>1: raise ValueError('Conflicting recovery records')
        if present:
            row=read_record(slot/present[0])
            if (row['identity']!=list(accepted_identity) or row.get('original_identity')!=list(IDENTITY) or row.get('flashing_enabled') is not False
                    or row.get('build_authorized') is not False): raise ValueError('Recovery result mismatch')
            # Records produced by this helper contain no paths or raw error text.
            if present[0]=='result.json':
                if stage!='final-consistency' or row.get('state')!='candidate-review-pending' or row.get('receipt_sha256')!=RECEIPTS:
                    raise ValueError('Invalid recovery result')
                from app.application.hosted_native_status import checked_candidate_result
                result=checked_candidate_result(checked_directory(base/'build-recovery'),slot,row)
                return dict(state='candidate-review-pending',flashing_enabled=False,build_authorized=False,**result)
            if row.get('state') not in ('failed','interrupted') or row.get('stage') not in STAGES:
                raise ValueError('Invalid failure record')
            from app.application.hosted_native_status import public_failure
            return dict(state=row['state'],stage=row['stage'],flashing_enabled=False,build_authorized=False,**public_failure(row))
        return {'state':'interrupted','stage':stage}
    finally: os.close(fd)


def worker(base, fd):
    from build_native_idf import (digest, sdk_preflight, sdk_observation, exported_tools,
                                  selected_tools, read_preflight_tools)
    from hosted_native_build import nested_protection
    from hosted_native_paths import checked_directory
    from hosted_worker_preflight import source_identity
    from verify_native_receipt import compare_receipts, verify_receipt
    from inspect_native_artifacts import LOGS, verify_inspection
    import inspect_native_artifacts as inspector
    from prepare_native_candidate import prepare
    from public_native_summary import summarize
    from app.application.hosted_native_status import read_record
    info=os.fstat(fd); expected=base.stat()
    if (info.st_dev,info.st_ino)!=(expected.st_dev,expected.st_ino) or not stat.S_ISDIR(info.st_mode):
        raise ValueError('Missing inherited operation lock')
    fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
    os.set_inheritable(fd,False)
    slot=checked_directory(base/RECOVERY)
    start=read_record(slot/'stage-sdk-export.json')
    if start != {'identity':list(CURRENT_IDENTITY),'original_identity':list(IDENTITY),'stage':'sdk-export'} or set(p.name for p in slot.iterdir())!={'stage-validated.json','stage-sdk-export.json','sdk-before-export.log'}:
        raise ValueError('Recovery is not a fresh authorized export')
    current='tool-verification'; inspection_step=None
    def observe(name):
        nonlocal inspection_step
        from app.application.hosted_native_status import INSPECTION_STEPS
        if name not in INSPECTION_STEPS or current not in ('first-inspection','second-inspection'):
            raise ValueError('Unexpected inspection step')
        save(slot, current+'-'+name+'.json', {'stage':current,'inspection_step':name})
        inspection_step=name
    try:
        marker(slot,current)
        work,left,right,setup,comparison,tools,preflight_hash=checked_inputs(base)
        sdk,idf,env,observation=sdk_preflight(slot/'tool-verification.log')
        if sdk!=base/'setup/esp-idf' or observation!=setup['observation']:
            raise ValueError('Exported SDK differs from verified setup')
        if env.get('MESHABLE_HOSTED_NATIVE')!='1' or env.get('IDF_TOOLS_PATH')!=str(base/'setup/sdk-tools'):
            raise ValueError('Private SDK environment not retained')
        exported_tools(idf,env,slot/'tool-verification.log',expected=tools)
        tool_root=checked_directory(base/'setup/sdk-tools')
        for leaf in (left,right):
            selected_tools(leaf/'build/CMakeCache.txt',idf,env,slot/'tool-verification.log',expected=tools)
            corrected_nm(leaf,verify_receipt(leaf,historical=True),tool_root)
            # Original records must not be overwritten even if partial inspection exists.
            if any(os.path.lexists(leaf/name) for name in (*LOGS,'offline-inspection.json')):
                raise ValueError('Existing inspection output; preserve and review')
        for name,leaf in (('first-inspection',left),('second-inspection',right)):
            current=name; marker(slot,current)
            if not nested_protection(leaf): raise ValueError('Evidence HTTP protection failed')
            inspection_step=None
            inspector.inspect(leaf,historical=True,on_step=observe)
            observe('report-verification')
            verify_inspection(leaf,historical=True)
        current='summary';marker(slot,current)
        summary=summarize(left,right,historical=True)
        save(slot,'summary.json',{'summary':summary})
        current='candidate';marker(slot,current)
        candidate=work/'candidate';candidate.mkdir(mode=0o700)
        if not nested_protection(candidate): raise ValueError('Candidate HTTP protection failed')
        output=prepare(candidate,left,right,hosted=True,historical=True)
        current='final-consistency';marker(slot,current)
        if (source_identity()!=CURRENT_IDENTITY or compare_receipts(left,right,historical=True)!=comparison
                or summarize(left,right,historical=True)!=summary or sdk_observation(sdk,env,slot/'tool-verification.log')!=observation
                or read_preflight_tools(work/'preflight/preflight-tools.json',preflight_hash)[0]!=tools):
            raise ValueError('Final source, SDK, tools or receipts changed')
        exported_tools(idf,env,slot/'tool-verification.log',expected=tools)
        reports=[verify_inspection(leaf,historical=True) for leaf in (left,right)]
        row={'state':'candidate-review-pending','flashing_enabled':False,'build_authorized':False,
             'receipt_sha256':RECEIPTS,'candidate_sha256':digest(output),
             'inspection_sha256':[digest(leaf/'offline-inspection.json') for leaf in (left,right)],
             'defined_crypto_symbols':[r['defined_crypto_symbols'] for r in reports],
             'summary_sha256':digest(slot/'summary.json'),'preflight_tools_sha256':preflight_hash,
             'recovery_entry_sha256':digest(Path(__file__).resolve()),
             'classification':'private compile-only candidate; original v186 build failure retained; no physical or release approval'}
        save(slot,'result.json',row)
        print(json.dumps(row,sort_keys=True),flush=True)
        return 0
    except (Exception,KeyboardInterrupt) as exc:
        return failure(slot,current,exc,inspection_step)
    finally: os.close(fd)


def start(script,base):
    from hosted_native_build import environment, nested_protection, verify_install_python
    from hosted_native_paths import checked_directory
    from build_native_idf import sdk_observation
    from native_build_host import exported
    from app.interfaces.admin import candidate_protection, configured_dir
    fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    slot=base/RECOVERY; created=False; current='validated'
    try:
        fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        if os.path.lexists(base.parent/'update-transaction'): raise ValueError('Pending source update transaction')
        if os.path.lexists(slot): raise FileExistsError('Recovery slot already exists')
        work,left,right,setup,*_=checked_inputs(base)
        from inspect_native_artifacts import LOGS
        for leaf in (left,right):
            if any(os.path.lexists(leaf/name) for name in (*LOGS,'offline-inspection.json')):
                raise ValueError('Existing inspection output; preserve and review')
        if not candidate_protection(configured_dir()) or not nested_protection(work) or not nested_protection(checked_directory(base/'setup')):
            raise ValueError('Private HTTP protection not verified')
        slot.mkdir(mode=0o700); created=True; checked_directory(slot)
        marker(slot,current)
        if not nested_protection(slot): raise ValueError('Recovery HTTP protection failed')
        env=environment(base/'setup');verify_install_python(env)
        sdk=checked_directory(base/'setup/esp-idf')
        current='sdk-export'
        if sdk_observation(sdk,env,slot/'sdk-before-export.log')!=setup['observation']:
            raise ValueError('SDK differs from successful setup')
        marker(slot,current)
        # Replace the foreground process; same lock survives shell export and worker.
        # No detached daemon, no extra build and no HTTP launch.
        os.set_inheritable(fd,True)
        args=exported(sdk,'python',script,'--worker',str(fd))
        os.execvpe(args[0],args,env)
    except (Exception,KeyboardInterrupt) as exc:
        if created: return failure(slot,current,exc)
        raise
    finally: os.close(fd)


def main():
    def interrupt(_sig,_frame): raise KeyboardInterrupt
    signal.signal(signal.SIGTERM,interrupt)
    os.umask(0o077)
    try:
        script,root,base=initialize()
        args=sys.argv[1:]
        if args==['review']:
            from review_native_linkage import review
            try:
                result=review(base)
            except BlockingIOError:
                result={'state':'operation_busy','stage':'static-review'}
            except (OSError,ValueError,TypeError,KeyError,AttributeError) as exc:
                # Never echo arbitrary path-bearing exception details.
                reasons={'Not the exact owner-returned v188 result':'historical_identity_mismatch',
                         'Original identity mismatch':'historical_identity_mismatch',
                         'Candidate digest mismatch':'candidate_mismatch',
                         'Candidate flash layout mismatch':'candidate_layout_mismatch',
                         'ELF changed during review':'elf_digest_mismatch',
                         'Repeat linkage evidence differs':'repeat_linkage_mismatch',
                         'Ambiguous crypto configuration':'configuration_ambiguous',
                         'Unsupported ELF section table':'elf_table_unsupported',
                         'Invalid ELF symbol table':'elf_table_invalid',
                         'Require one static ELF symbol table':'elf_table_unavailable',
                         'Offline diagnostics differ from verified receipt or logs':'inspection_evidence_mismatch',
                         'Review inputs changed':'evidence_changed'}
                result={'state':'blocked','stage':'static-review','error_kind':type(exc).__name__,
                        'reason_code':reasons.get(str(exc),'private_evidence_unavailable_or_inconsistent'),
                        'build_authorized':False,'flashing_enabled':False}
            print(json.dumps(result,sort_keys=True),flush=True);return 0 if result.get('state')=='static-review-complete' else 1
        if args==['status']:
            print(json.dumps(status(base),sort_keys=True),flush=True);return 0
        if not args: return start(script,base)
        if len(args)==2 and args[0]=='--worker' and args[1].isdigit(): return worker(base,int(args[1]))
        raise ValueError('Only the fixed recovery, status or review operation is allowed')
    except BlockingIOError: row={'state':'operation_busy'}
    except FileExistsError: row={'state':'slot_occupied','next_action':'Use status; do not replay'}
    except (Exception,KeyboardInterrupt) as exc:
        # Pre-slot failures contain only fixed messages or exception types.
        row={'state':'blocked_or_failed','error_kind':type(exc).__name__}
        safe_reasons={
            'Use canonical inspection recovery entry',
            'Unsafe helper ownership or permissions',
            'Recovery requires the reviewed v193 source',
            'Not the observed v186 inspection failure',
            'Unexpected later workshop evidence; preserve and review',
            'Inspection failure log differs from owner evidence',
            'Prior build-stage record mismatch',
            'Unexpected later build stage',
            'Original source inventory differs from v186',
            'Original receipt comparison changed',
            'Original preflight or SDK receipt differs',
            'Existing inspection output; preserve and review',
            'Private HTTP protection not verified',
            'Missing inherited operation lock',
            'Recovery is not a fresh authorized export',
            'Only the fixed recovery, status or review operation is allowed',
        }
        if isinstance(exc,ValueError) and str(exc) in safe_reasons:
            row['reason']=str(exc)
        row['next_action']='Preserve existing evidence; do not replay'
    print(json.dumps(row,sort_keys=True),flush=True);return 1

if __name__=='__main__': sys.exit(main())
