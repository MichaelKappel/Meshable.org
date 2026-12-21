"""Read-only owner status for fixed foreground slots. No build authority."""
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import os
import re
import stat

SETUP_STAGES=('started','sdk-acquisition','sdk-pin','sdk-install')
BUILD_STAGES=('started','source-inventory','sdk-pin','preflight','first','second',
              'repeat-comparison','offline-inspection','public-summary','private-candidate','final-consistency')
HEX=re.compile(r'[a-f0-9]{64}')
REVISION=re.compile(r'(?:deck-)?v(?:19[0-9]|[2-9][0-9]{2})')


def deployed_revision(expected, build_id):
    if not expected or expected.get('build_id')!=build_id:
        return None
    version=expected.get('project_version')
    if not isinstance(version,str) or not version.startswith('0.1.'):
        return None
    revision='v'+version[4:]
    return revision if REVISION.fullmatch(revision) else None



def safe_dir(path, *, private=True):
    if not path.is_absolute() or path.is_symlink() or path.resolve(strict=True)!=path:
        raise ValueError('Unsafe directory')
    info=path.stat(follow_symlinks=False)
    if (not stat.S_ISDIR(info.st_mode) or info.st_uid!=os.geteuid()
            or (stat.S_IMODE(info.st_mode)!=0o700 if private else info.st_mode&0o022)):
        raise ValueError('Unsafe directory')
    return path


def read_record(path, *, expected_hash=None):
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    with os.fdopen(fd,'rb') as f:
        info=os.fstat(f.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_uid!=os.geteuid()
                or stat.S_IMODE(info.st_mode)!=0o600 or info.st_nlink!=1 or info.st_size>1024*1024):
            raise ValueError('Unsafe hosted record')
        raw=f.read(1024*1024+1)
    if len(raw)>1024*1024: raise ValueError('Oversized hosted record')
    if expected_hash is not None and hashlib.sha256(raw).hexdigest()!=expected_hash:
        raise ValueError('Saved record digest changed')
    def unique(pairs):
        result={}
        for key,value in pairs:
            if key in result: raise ValueError('Duplicate record field')
            result[key]=value
        return result
    row=json.loads(raw,object_pairs_hook=unique)
    identity=row.get('identity') if isinstance(row,dict) else None
    if (not isinstance(identity,list) or len(identity)!=2
            or not all(isinstance(x,str) and HEX.fullmatch(x) for x in identity)):
        raise ValueError('Invalid hosted identity')
    return row


# Slots that exist only on the original host (v185-v192 history). A host set up
# from scratch (v0.1.225+) has none of them: its own SDK setup receipt is the
# only prerequisite and its setup slot keeps the versioned stage markers.
HISTORY_SLOTS=('build','build-recovery','setup-recovery','inspection-recovery')
SDK_COMMIT_ID='880a203ae603d08a94d06aa01e0d6761958e5e9e'


def clean_host(base):
    return not any(os.path.lexists(base/name) for name in HISTORY_SLOTS)


def revision_records(base):
    """Where versioned build stage markers live on this host."""
    return safe_dir(base/'setup-recovery') if os.path.lexists(base/'setup-recovery') else safe_dir(base/'setup')


def fresh_setup_receipt(base):
    """The completed SDK setup of a clean host; any setup source version.

    Fails closed on a host with history slots, a failed setup, a recovered
    setup or incomplete stage evidence."""
    setup=safe_dir(base/'setup')
    if not clean_host(base) or os.path.lexists(setup/'failure.json'):
        raise ValueError('Fresh setup receipt not accepted')
    receipt=read_record(setup/'result.json')
    if (receipt.get('state')!='setup-complete' or receipt.get('sdk_commit')!=SDK_COMMIT_ID
            or 'recovered_from' in receipt or not isinstance(receipt.get('observation'),dict)
            or not receipt['observation'] or not isinstance(receipt.get('identity'),list)):
        raise ValueError('Fresh setup receipt not accepted')
    for name in SETUP_STAGES:
        marker=read_record(setup/('stage-'+name+'.json'))
        if marker.get('stage')!=name or marker.get('identity')!=receipt['identity']:
            raise ValueError('Fresh setup stage evidence mismatch')
    return receipt


def builder_setup_state(root):
    """Public, path-free reason when this host's firmware builder is not set up.

    None means set up (or an original-history host, decided elsewhere)."""
    try:
        private=root/'meshable-private'
        if not os.path.lexists(private) or not os.path.lexists(private/'hosted-native'):
            return 'builder_setup_required'
        base=safe_dir(safe_dir(private)/'hosted-native')
        if not clean_host(base):
            return None
        setup=base/'setup'
        if not os.path.lexists(setup):
            return 'builder_setup_required'
        safe_dir(setup)
        if os.path.lexists(setup/'failure.json'):
            return 'builder_setup_failed'
        if os.path.lexists(setup/'result.json'):
            fresh_setup_receipt(base)
            return None
        fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
        try:
            try: fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB)
            except BlockingIOError: return 'builder_setup_running'
            return 'builder_setup_interrupted'
        finally: os.close(fd)
    except (OSError,ValueError,TypeError,KeyError,RecursionError):
        return None


def status(root, build_id):
    """Report only allowlisted stage/state. A free lock is not proof of tree exit."""
    try:
        base=safe_dir(safe_dir(safe_dir(root,private=False)/'meshable-private')/'hosted-native')
        fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
        try:
            try:
                fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB); active=False
            except BlockingIOError: active=True
            setup=base/'setup'; build=base/'build'
            retry=os.path.lexists(base/'build-recovery')
            if retry: build=safe_dir(base/'build-recovery')
            if os.path.lexists(base/'setup-recovery'):
                safe_dir(setup)
                setup=safe_dir(base/'setup-recovery')
            result={}
            for op,slot,stages,records,prefix,success in (
                ('setup',setup,SETUP_STAGES,setup,'stage-','setup-complete'),
                ('build',build,BUILD_STAGES,setup,'retry-stage-' if retry else 'build-stage-','candidate-review-pending')):
                try: safe_dir(slot)
                except FileNotFoundError:
                    result[op]={'state':'not_started'};continue
                row=None;stage='started'; identity=None
                for name in stages:
                    try: marker=read_record(records/(prefix+name+'.json'))
                    except FileNotFoundError: continue
                    if marker.get('stage')!=name: raise ValueError('Invalid stage marker')
                    if marker['identity'][0]!=build_id:
                        row={'state':'source_mismatch'};break
                    if identity is not None and marker['identity']!=identity: raise ValueError('Conflicting stage identity')
                    identity=marker['identity']
                    stage=name
                if row is not None:
                    result[op]=row;continue
                if os.path.lexists(slot/'failure.json') and os.path.lexists(slot/'result.json'):
                    raise ValueError('Conflicting terminal records')
                for filename,allowed in (('failure.json',('failed','interrupted')),('result.json',(success,))):
                    try: terminal=read_record(slot/filename)
                    except FileNotFoundError: continue
                    if terminal['identity'][0]!=build_id:
                        row={'state':'source_mismatch'};break
                    if identity is None or terminal['identity']!=identity: raise ValueError('Conflicting terminal identity')
                    if terminal.get('state') not in allowed: raise ValueError('Invalid terminal state')
                    row={'state':terminal['state']}
                    if filename=='failure.json':
                        if terminal.get('stage') not in stages: raise ValueError('Invalid failure stage')
                        row['stage']=terminal['stage']
                    break
                result[op]=row or {'state':'active' if active else 'interrupted','stage':stage}
            return result
        finally: os.close(fd)
    except FileNotFoundError: return {'setup':{'state':'not_started'},'build':{'state':'not_started'}}
    except (OSError,ValueError,TypeError,KeyError,AttributeError,RecursionError):
        return {'setup':{'state':'unavailable'},'build':{'state':'unavailable'}}


RECOVERY_IDENTITY=('917565aa34d5a31a85eed9a81f78b489b68411ecc578cb09df5beb4eef90f784',
                   '155ded8d2856855b5cf5265897458885465dad959d777ecbd50296840d315631')


def recovery_source(setup, base, identity=RECOVERY_IDENTITY):
    safe_dir(setup)
    if any(os.path.lexists(base/name) for name in ('build','setup-recovery')) or os.path.lexists(setup/'result.json'):
        raise ValueError('Recovery requires a single failed setup and no build or recovery attempt')
    failure=read_record(setup/'failure.json')
    if (failure.get('identity')!=list(identity) or failure.get('state')!='failed'
            or failure.get('stage')!='sdk-install' or failure.get('exit_code')!=1):
        raise ValueError('Recovery is not authorized for this failure identity or stage')
    for name in ('started','sdk-acquisition','sdk-pin','sdk-install'):
        row=read_record(setup/('stage-'+name+'.json'))
        if row.get('identity')!=list(identity) or row.get('stage')!=name:
            raise ValueError('Prior stage identity mismatch')
    return failure



ERROR_KINDS=frozenset(('CalledProcessError','TimeoutExpired','ValueError','OSError','FileNotFoundError',
                       'PermissionError','KeyboardInterrupt','RuntimeError','BlockingIOError','TypeError','PackageNotFoundError'))


V190_BUILD_ID="a8a2e8a6481fbd5e0c23486d04cf93c9748ac45e074cc1d3d2d1b9c876e85942"

V191_BUILD_ID="eaab921350ff2f43820805818a4b44ee19ba8d861b7af76b995ba3f87382ec1b"

V192_BUILD_ID="3501c64545db50694cc846d4666e511101bb724407a0fad334d5ac5d36d9e074"

def revision_build_status(base, build_id, *, active, revision):
    """Bounded readback for the fixed new build; prior candidate stays separate."""
    if not REVISION.fullmatch(revision): raise ValueError('Unknown build revision')
    slot=base/('build-'+revision)
    if not os.path.lexists(slot): return {'state':'not_started'}
    safe_dir(slot); records=revision_records(base)
    identity=None; stage=None; gap=False; timeline=[]
    for name in BUILD_STAGES:
        path=records/(revision+'-stage-'+name+'.json')
        try: marker=read_record(path)
        except FileNotFoundError: gap=True;continue
        if marker['identity'][0]!=build_id:
            return {'state':'source_mismatch'}
        if gap or marker.get('stage')!=name or (identity is not None and marker['identity']!=identity):
            raise ValueError('Conflicting revision stage evidence')
        identity=marker['identity']; stage=name
        timeline.append({'stage':name,'recorded_at_utc':datetime.fromtimestamp(path.stat().st_mtime,timezone.utc).isoformat()})
    result={'state':'active' if active else 'interrupted','stage':stage,'timeline':timeline}
    if active: return result
    present=[n for n in ('result.json','failure.json') if os.path.lexists(slot/n)]
    if len(present)>1: raise ValueError('Conflicting new build terminal evidence')
    if not present: return result
    row=read_record(slot/present[0]); result['terminal_recorded_at_utc']=datetime.fromtimestamp((slot/present[0]).stat().st_mtime,timezone.utc).isoformat()
    if row['identity'][0]!=build_id: return {'state':'source_mismatch'}
    if identity is not None and row['identity']!=identity: raise ValueError('Conflicting new build identity')
    if present[0]=='failure.json':
        if row.get('state') not in ('failed','interrupted') or row.get('stage') not in BUILD_STAGES:
            raise ValueError('Invalid new build failure')
        result.update(public_failure(row),state=row['state'],stage=row['stage'])
        try: diagnosis=stage_diagnosis(slot,row['stage'])
        except (OSError,ValueError): diagnosis=None
        if diagnosis:
            if result['reason_code']=='unclassified' and diagnosis['reason'] in FAILURE_REASONS:
                result['reason_code']=diagnosis['reason'];result['reason_hint']=FAILURE_REASONS[diagnosis['reason']]
            result['log_tail']=diagnosis['log_tail'];result['stage_output_tail']=diagnosis['stage_output_tail']
        return result
    if (stage!='final-consistency' or row.get('state')!='candidate-review-pending' or row.get('source_inventory_sha256')!=identity[1]
            or row.get('status')!='complete' or row.get('sdk_commit')!='880a203ae603d08a94d06aa01e0d6761958e5e9e'):
        raise ValueError('Incomplete new build success evidence')
    # Hash exact saved artifacts, not a runtime or independent builder claim.
    candidate=bounded_digest(safe_dir(slot/'candidate')/'meshable-candidate.zip',64*1024*1024)
    receipts=[bounded_digest(safe_dir(slot/n)/'native-receipt.json',2*1024*1024) for n in ('first','second')]
    inspections=[bounded_digest(safe_dir(slot/n)/'offline-inspection.json',1024*1024) for n in ('first','second')]
    preflight=bounded_digest(safe_dir(slot/'preflight')/'preflight-tools.json',1024*1024)
    summary=bounded_digest(slot/'summary.json',1024*1024)
    if any(row.get(k)!=v for k,v in dict(candidate_sha256=candidate,receipt_sha256=receipts,inspection_sha256=inspections,
                                        preflight_tools_sha256=preflight,summary_sha256=summary).items()):
        raise ValueError('New build result digest mismatch')
    result.update(state='candidate-review-pending',candidate_sha256=candidate,receipt_sha256=receipts,
                  classification='Saved new compile-only candidate digest readback; no runtime or release approval.')
    return result


def v190_build_status(base, build_id, *, active):
    return revision_build_status(base,build_id,active=active,revision="v190")

def console_report(root, build_id, *, deck=False):
    """Read persisted state, not a process supervisor or authority to launch."""
    report=status(root,build_id)
    report.update(deployment_build_id=build_id, flashing_enabled=False, build_authorized=False,
                  operation_lock='not_observed', execution='owner_foreground_panel', panel_reliability='setup_recovery_observed_disconnect_survival_unverified', next_entry=None,
                  next_action='Inspect the saved result; do not reset or replay an attempt.')
    def pending_update():
        # Presence alone inhibits further work; do not expose private journal contents
        # or infer a valid transaction from a directory/lock observation.
        if os.path.lexists(root/'meshable-private'/'update-transaction'):
            report['source_update']={'state':'pending_owner_review'}
            report['next_entry']=None
            report['next_action']='Source update transaction pending. Use its fixed owner status/recovery entry; do not start a build or replay an update.'
            return True
        report['source_update']={'state':'not_observed'}
        return False
    if pending_update(): return report
    from app.deployment import read_expected
    expected=read_expected(root/'backend')
    revision=deployed_revision(expected,build_id)
    if deck and revision: revision="deck-"+revision
    if revision:
        report['project_version']=expected['project_version']
    try:
        base=safe_dir(safe_dir(safe_dir(root,private=False)/'meshable-private')/'hosted-native')
        original=base/'setup'; recovery=base/'setup-recovery'; build=base/'build'
        retry=os.path.lexists(base/'build-recovery')
        if retry: build=safe_dir(base/'build-recovery')
        for key,slot in (('setup',recovery if os.path.lexists(recovery) else original),('build',build)):
            if report[key]['state'] not in ('failed','interrupted'): continue
            try:
                terminal=read_record(safe_dir(slot)/'failure.json')
                if terminal['identity'][0]!=build_id or terminal['state']!=report[key]['state']: continue
                if terminal.get('stage')!=report[key].get('stage'): continue
                code=terminal.get('exit_code');kind=terminal.get('error_kind')
                report[key]['exit_code']=code if type(code) is int and -255<=code<=255 else None
                report[key]['error_kind']=kind if isinstance(kind,str) and kind in ERROR_KINDS else 'unclassified'
            except (OSError,ValueError,TypeError,KeyError): pass
        fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
        try:
            try: fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB)
            except BlockingIOError:
                report['operation_lock']='held'
                if pending_update(): return report
                report['next_action']='Foreground operation lock held. Refresh for saved progress; do not start another operation.'
                if revision and os.path.lexists(base/('build-'+revision)) and not any(os.path.lexists(base/('build-'+revision)/n) for n in ('result.json','failure.json')):
                    report['current_build']=revision_build_status(base,build_id,active=True,revision=revision)
                elif os.path.lexists(base/'build-v192') and not any(os.path.lexists(base/'build-v192'/n) for n in ('result.json','failure.json')):
                    report['prior_build_v192']=revision_build_status(base,V192_BUILD_ID,active=True,revision='v192')
                elif os.path.lexists(base/'build-v191') and not any(os.path.lexists(base/'build-v191'/n) for n in ('result.json','failure.json')):
                    report['prior_build_v191']=revision_build_status(base,V191_BUILD_ID,active=True,revision='v191')
                elif os.path.lexists(base/'build-v190') and not any(os.path.lexists(base/'build-v190'/n) for n in ('result.json','failure.json')):
                    report['prior_build_v190']=v190_build_status(base,V190_BUILD_ID,active=True)
                elif retry and os.path.lexists(base/'inspection-recovery'):
                    inspection_report(base,build_id,report,active=True)
                return report
            report['operation_lock']='free_at_observation'
            if pending_update(): return report
            current=status(root,build_id)
            if any(current[k]['state']!=report[k]['state'] or current[k].get('stage')!=report[k].get('stage') for k in ('setup','build')):
                report['next_action']='Saved state changed. Refresh before selecting an operation.'
                return report
            if retry and inspection_report(base,build_id,report):
                if revision and report.get('inspection',{}).get('state')=='candidate-review-pending':
                    current_build=revision_build_status(base,build_id,active=False,revision=revision)
                    report['current_build']=current_build
                    if os.path.lexists(base/'build-v190'):
                        report['prior_build_v190']=v190_build_status(base,V190_BUILD_ID,active=False)
                    if os.path.lexists(base/'build-v191'):
                        report['prior_build_v191']=revision_build_status(base,V191_BUILD_ID,active=False,revision='v191')
                    if os.path.lexists(base/'build-v192'):
                        report['prior_build_v192']=revision_build_status(base,V192_BUILD_ID,active=False,revision='v192')
                    # Exact version only; future source cannot silently reuse this slot.
                    if current_build['state']=='not_started':
                        report['next_entry']='run_firmware_build.py'
                        report['next_action']='Current deployed version has no build. The deployment verification operation automatically builds it using the existing SDK; prior slots remain intact.'
                    elif current_build['state']!='not_started':
                        report['next_entry']=None
                        from app.application.experimental_release import current
                        offer=current(root,expected['project_version'],build_id,deck=deck)
                        report['experimental_available']=bool(offer)
                        report['next_action']=('Experimental firmware is automatically available at /install. No publication operation required.' if offer else
                            'Saved result remains a private diagnostic or incomplete build. Do not replay; no experimental firmware available.')
                return report
            if clean_host(base) and revision and os.path.lexists(base/'setup'/'result.json'):
                fresh_setup_receipt(base)
                report['setup']={'state':'setup-complete'}
                current_build=revision_build_status(base,build_id,active=False,revision=revision)
                report['current_build']=current_build
                if current_build['state']=='not_started':
                    report['next_entry']='run_firmware_build.py'
                    report['next_action']='Build tools are set up on this host. Opening /install builds the current version automatically.'
                else:
                    from app.application.experimental_release import current
                    offer=current(root,expected['project_version'],build_id,deck=deck)
                    report['experimental_available']=bool(offer)
                    report['next_action']=('Experimental firmware is automatically available at /install. No publication operation required.' if offer else
                        'Saved result remains a private diagnostic or incomplete build. Do not replay; no experimental firmware available.')
                return report
            # Recognize only the exact original failure approved for recovery.
            if report['setup']['state']=='source_mismatch' and (report['build']['state']=='source_mismatch' or retry):
                build_recovery_source(base)
                report['setup']={'state':'prior_setup_verified','stage':'sdk-install'}
                if not retry:
                    report['build']={'state':'recovery_required','stage':'first','error_kind':'cmake_selection_metadata'}
                    report['next_entry']='run_firmware_build.py recover-build'
                    report['next_action']='Authorize one fresh recovery build in the panel. Existing SDK and tool identities will be rechecked; failed evidence is retained.'
                return report
            if report['setup']['state']=='source_mismatch' and report['build']['state']=='not_started':
                try: recovery_source(original,base)
                except (OSError,ValueError,TypeError,KeyError): pass
                else:
                    report['setup']={'state':'recovery_required','stage':'sdk-install','exit_code':1,
                                     'error_kind':'prior_python_environment_failure'}
                    report['next_entry']='run_sdk_recovery.py'
                    report['next_action']='Authorize recovery in the hosting panel. Existing SDK and tool downloads will be revalidated.'
            elif report['setup']['state']=='setup-complete' and report['build']['state']=='not_started':
                receipt=read_record(safe_dir(recovery if os.path.lexists(recovery) else original)/'result.json')
                if (receipt.get('sdk_commit')!='880a203ae603d08a94d06aa01e0d6761958e5e9e' or not isinstance(receipt.get('observation'),dict) or not receipt['observation']):
                    raise ValueError('Incomplete setup receipt')
                report['next_entry']='run_firmware_build.py'
                report['next_action']='Setup receipt observed. Separately authorize compilation in the hosting panel; the executor revalidates it.'
            elif report['setup']['state']=='not_started' and report['build']['state']=='not_started':
                report['next_entry']='run_sdk_setup.py'
                report['next_action']='No setup slot observed. Run backend/run_sdk_setup.py once in the hosting panel to install the build tools.'
            elif report['build']['state']=='candidate-review-pending':
                report['next_action']='Compile-only candidate result observed. Independent candidate review is still required; flashing is locked.'
        finally: os.close(fd)
    except FileNotFoundError:
        if report['setup']['state']==report['build']['state']=='not_started':
            report['next_entry']='run_sdk_setup.py'
            report['next_action']='Build tools are not set up on this host. Run backend/run_sdk_setup.py once in the hosting panel; it creates the private folder, checks its protection and installs ESP-IDF.'
    except (OSError,ValueError,TypeError,KeyError,RecursionError):
        report['next_entry']=None
        report['next_action']='Private records unavailable or inconsistent. Preserve evidence; do not replay.'
        if 'inspection' in report: report['inspection']={'state':'unavailable'}
        if revision and 'base' in locals() and os.path.lexists(base/('build-'+revision)): report['current_build']={'state':'unavailable'}
    return report


V185_BUILD_IDENTITY=('ce2bc1283a5d29c41f8762f33af8a3450c8411d6f2124f9e9a1a47d5d9ed69f1',
                    '27c5a3964a51ea37bfeea87f85c7e3a9f0c335ee159909e7009f5ec139b4e1d8')
V185_FAILURE_LOG_SHA256='024cfbaa12fea195651b4f3a6ded1ffd9aeabb0197733f40ebfc4d8402907525'


def build_recovery_source(base):
    """Only adopt the exact owner-observed v185 successful setup/failed build."""
    safe_dir(base/'setup')
    records=safe_dir(base/'setup-recovery'); failed=safe_dir(base/'build')
    receipt=read_record(records/'result.json')
    if (receipt.get('identity')!=list(V185_BUILD_IDENTITY) or receipt.get('state')!='setup-complete'
            or receipt.get('sdk_commit')!='880a203ae603d08a94d06aa01e0d6761958e5e9e'
            or not isinstance(receipt.get('observation'),dict) or not receipt['observation']
            or os.path.lexists(records/'failure.json') or os.path.lexists(failed/'result.json')):
        raise ValueError('Prior successful setup receipt not accepted')
    failure=read_record(failed/'failure.json')
    if (failure.get('identity')!=list(V185_BUILD_IDENTITY) or failure.get('state')!='failed'
            or failure.get('stage')!='first' or failure.get('exit_code')!=1):
        raise ValueError('Prior compile failure not accepted')
    for stage in ('started','source-inventory','sdk-pin','preflight','first'):
        marker=read_record(records/('build-stage-'+stage+'.json'))
        if marker.get('identity')!=list(V185_BUILD_IDENTITY) or marker.get('stage')!=stage:
            raise ValueError('Prior build stage identity mismatch')
    for stage in BUILD_STAGES[5:]:
        if os.path.lexists(records/('build-stage-'+stage+'.json')):
            raise ValueError('Unexpected later stage')
    fd=os.open(failed/'first.log',os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    with os.fdopen(fd,'rb') as f:
        info=os.fstat(f.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_uid!=os.geteuid() or stat.S_IMODE(info.st_mode)!=0o600 or info.st_nlink!=1 or info.st_size>65536:
            raise ValueError('Unsafe prior failure log')
        if hashlib.sha256(f.read(65537)).hexdigest()!=V185_FAILURE_LOG_SHA256:
            raise ValueError('Prior failure log differs from owner evidence')
    return receipt


V186_IDENTITY=('0c86765daa69b0cd5fa7c3b37bcff7166fbf70373ecc5d4193e4d0b9b2331097',
               'e99061fc32bf488595bdfc27031486c2c56f7e242a16dba63435fc2773b5e9da')
V186_RECEIPTS=['7c4841894410b304db0edcb25bc07ae33d09a97e234a9efd584a671169b27e59',
               '88cbdd5c35895d4643673145abc9997c3d6364ebdc350e6819ea780eb7e3e5b9']
V186_INSPECTION_LOG='e433b4546615b621670a2f17115f8ba1652c67629b562552a52a5dd25818c809'
INSPECTION_STAGES=('validated','sdk-export','tool-verification','first-inspection','second-inspection','summary','candidate','final-consistency')
INSPECTION_HINTS={
 'validated':'Original evidence validation failed. Preserve both original receipts and the recovery record.',
 'sdk-export':'SDK export did not complete. Review the private SDK export evidence; do not reinstall automatically.',
 'tool-verification':'SDK or selected tool identity check did not pass. Preserve the installed SDK.',
 'first-inspection':'First image/symbol inspection did not pass. Review the private recovery error and inspection logs.',
 'second-inspection':'Second image/symbol inspection did not pass. Preserve both firmware builds.',
 'summary':'Receipt summary verification did not pass. Preserve all records.',
 'candidate':'Private candidate preparation did not pass. No flashing or release is authorized.',
 'final-consistency':'Final identity or artifact comparison did not pass. Preserve the candidate for review; do not distribute.'}


def bounded_digest(path, limit):
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    with os.fdopen(fd,'rb') as f:
        info=os.fstat(f.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_uid!=os.geteuid() or info.st_mode&0o077
                or info.st_nlink!=1 or not 0<info.st_size<=limit):
            raise ValueError('Unsafe private evidence')
        h=hashlib.sha256();total=0
        while chunk:=f.read(65536):
            total+=len(chunk)
            if total>limit: raise ValueError('Oversized private evidence')
            h.update(chunk)
        if total!=info.st_size: raise ValueError('Private evidence changed')
        return h.hexdigest()


# Fixed codes, never raw exception messages, command arguments or tool output.
INSPECTION_STEPS=('receipt-validation','esptool-selection','nm-selection',
                  'bootloader-image-info','application-image-info','nm-version',
                  'nm-symbols','output-consistency','report-write','report-verification')
FAILURE_REASONS={
 'tool_exit':'A selected tool returned a nonzero exit code. Use the recorded substep and exit code; preserve evidence.',
 'tool_timeout':'A selected tool exceeded its execution limit; preserve evidence.',
 'package_missing':'A required SDK Python package was not found in the exported environment.',
 'io_failure':'A required private file or tool could not be read or written.',
 'interrupted':'The foreground operation reported interruption; preserve its partial outputs.',
 'esptool_version':'The selected esptool version or command is not supported by the reviewed inspector.',
 'compiler_changed':'The selected compiler identity differs from the saved receipt.',
 'nm_missing':'The selected compiler companion nm could not be verified.',
 'http_protection':'A required private HTTP-denial check did not pass.',
 'receipt_or_output_changed':'A saved receipt, artifact, or inspected tool no longer matches the verified record.',
 'compiler_killed':'The hosting server stopped the compiler, usually at the account memory limit. Restart the app; the next version builds again.',
 'out_of_memory':'A build tool ran out of memory under the hosting account limit. Restart the app; the next version builds again.',
 'disk_full':'The hosting account ran out of disk space or quota during the build.',
 'process_limit':'The hosting server refused to start another process (account process limit). Restart the app; the next version builds again.',
 'output_limit':'A build step produced more output than the private log limit allows.',
 'compile_error':'The compiler reported an error in the source. Fix the source; do not replay.',
 'unclassified':'The precise exception is not classified. Preserve private evidence; do not replay.'}

# v0.1.228: name hosting failures from the failed stage's private logs, so the
# owner console and the installer can say what happened without File Manager.
LOG_SIGNS=(
    ('compiler_killed',('Killed signal terminated program','internal compiler error: Killed','fatal error: Killed','signal 9')),
    ('out_of_memory',('virtual memory exhausted','Cannot allocate memory','out of memory','std::bad_alloc','MemoryError')),
    ('disk_full',('No space left on device','Disk quota exceeded')),
    ('process_limit',('Resource temporarily unavailable','fork: retry',"can't start new thread",'BlockingIOError')),
    ('output_limit',('Private child output limit exceeded','Private native log limit exceeded')),
    ('tool_timeout',('TimeoutExpired','timed out after')))
PUBLIC_BUILD_FAILURES=frozenset(('compiler_killed','out_of_memory','disk_full','process_limit','output_limit','tool_timeout','compile_error'))
TAIL_BYTES=64*1024
_HOME=re.compile(r'/(?:home\d*|Users|root)/[^/\s"\']+')
_ANSI=re.compile(r'\x1b\[[0-9;]*[A-Za-z]')


def _tail_text(path):
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW)
    with os.fdopen(fd,'rb') as f:
        info=os.fstat(f.fileno())
        if not stat.S_ISREG(info.st_mode): raise ValueError('Unsafe log')
        f.seek(max(0,info.st_size-TAIL_BYTES))
        return f.read(TAIL_BYTES).decode('utf-8','replace')


def stage_diagnosis(slot, stage, *, lines=40):
    """Bounded, redacted tail and failure class of a failed build stage.

    Reads only the stage's own fixed log files inside the private slot; home
    directories become ~ and control sequences are removed."""
    if stage not in ('preflight','first','second'): return None
    texts=[]
    for path in (slot/(stage+'.log'),slot/stage/'build.log'):
        if os.path.lexists(path): texts.append(_tail_text(path))
    if not texts: return None
    text='\n'.join(texts)
    reason=next((code for code,signs in LOG_SIGNS if any(sign in text for sign in signs)),None)
    if reason is None and 'FAILED: ' in text and ' error: ' in text: reason='compile_error'
    def clean(line):
        line=_ANSI.sub('',_HOME.sub('~',line)).replace('\r','')
        return ''.join(c for c in line if c.isprintable() or c=='\t')[:300]
    tail=[clean(l) for l in texts[-1].splitlines()[-lines:]]
    stage_tail=[clean(l) for l in texts[0].splitlines()[-8:]] if len(texts)>1 else []
    return {'reason':reason,'log_tail':tail,'stage_output_tail':stage_tail}


def failure_reason(exc):
    import subprocess
    if isinstance(exc,KeyboardInterrupt): return 'interrupted'
    if isinstance(exc,subprocess.CalledProcessError): return 'tool_exit'
    if isinstance(exc,subprocess.TimeoutExpired): return 'tool_timeout'
    if type(exc).__name__=='PackageNotFoundError': return 'package_missing'
    if isinstance(exc,OSError): return 'io_failure'
    if isinstance(exc,ValueError):
        # Exact messages from reviewed local code only. No arbitrary string is emitted.
        return {
          'Unreviewed esptool version; review command compatibility':'esptool_version',
          'Missing exported SDK esptool module':'package_missing',
          'Selected target compiler changed':'compiler_changed',
          'Missing selected toolchain nm':'nm_missing',
          'Missing or unsafe selected toolchain nm':'nm_missing',
          'Evidence HTTP protection failed':'http_protection',
          'Candidate HTTP protection failed':'http_protection',
          'Recovery HTTP protection failed':'http_protection',
          'Receipt or observed tools changed during offline inspection':'receipt_or_output_changed',
          'Offline diagnostics differ from verified receipt or logs':'receipt_or_output_changed',
          'Final source, SDK, tools or receipts changed':'receipt_or_output_changed',
        }.get(str(exc),'unclassified')
    return 'unclassified'


def public_failure(row):
    code=row.get('exit_code'); kind=row.get('error_kind'); reason=row.get('reason_code')
    if not isinstance(reason,str) or reason not in FAILURE_REASONS: reason='unclassified'
    result={'exit_code':code if type(code) is int and -255<=code<=255 else None,
            'error_kind':kind if isinstance(kind,str) and kind in ERROR_KINDS else 'unclassified',
            'reason_code':reason,'reason_hint':FAILURE_REASONS[reason]}
    step=row.get('inspection_step')
    if isinstance(step,str) and step in INSPECTION_STEPS and row.get('stage') in ('first-inspection','second-inspection'):
        result['inspection_step']=step
    return result


def inspection_steps(slot, identity, stage):
    """Fixed append-only substep markers. Timestamp is observed, not elapsed execution time."""
    if stage not in ('first-inspection','second-inspection'): return {}
    last=None; missing=False
    for step in INSPECTION_STEPS:
        path=slot/(stage+'-'+step+'.json')
        try: row=read_record(path)
        except FileNotFoundError:
            missing=True;continue
        if (missing or row['identity']!=list(identity) or row.get('original_identity')!=list(V186_IDENTITY)
                or row.get('stage')!=stage or row.get('inspection_step')!=step):
            raise ValueError('Inconsistent inspection step marker')
        last=step
    return {'inspection_step':last} if last else {}


def checked_candidate_result(work, slot, row):
    """Read back the fixed terminal artifacts, not just a success label.
    Export only receipt-bound, reviewed fields; no raw paths, logs or binary data.
    Caller holds the shared foreground lock. This is not independent builder review.
    """
    if row.get('receipt_sha256')!=V186_RECEIPTS: raise ValueError('Receipt pair changed')
    result={'receipt_sha256':V186_RECEIPTS}
    for key in ('candidate_sha256','summary_sha256','preflight_tools_sha256','recovery_entry_sha256'):
        value=row.get(key)
        if not isinstance(value,str) or not HEX.fullmatch(value): raise ValueError('Invalid result digest')
        result[key]=value
    if bounded_digest(safe_dir(work/'candidate')/'meshable-candidate.zip',16*1024*1024)!=result['candidate_sha256']:
        raise ValueError('Candidate changed')
    if bounded_digest(safe_dir(work/'preflight')/'preflight-tools.json',1024*1024)!=result['preflight_tools_sha256']:
        raise ValueError('Preflight evidence changed')
    hashes=row.get('inspection_sha256')
    if not isinstance(hashes,list) or len(hashes)!=2 or not all(isinstance(x,str) and HEX.fullmatch(x) for x in hashes):
        raise ValueError('Invalid inspection digest')
    for leaf,receipt_hash,inspection_hash in zip(('first','second'),V186_RECEIPTS,hashes):
        directory=safe_dir(work/leaf)
        if (bounded_digest(directory/'native-receipt.json',2*1024*1024)!=receipt_hash
                or bounded_digest(directory/'offline-inspection.json',64*1024)!=inspection_hash):
            raise ValueError('Receipt or inspection evidence changed')
    result['inspection_sha256']=hashes
    symbols=row.get('defined_crypto_symbols')
    names={'mbedtls_hkdf','mbedtls_gcm_setkey','mbedtls_gcm_crypt_and_tag','mbedtls_gcm_auth_decrypt'}
    if not isinstance(symbols,list) or len(symbols)!=2 or not all(isinstance(x,dict) and set(x)==names and all(type(v) is bool for v in x.values()) for x in symbols):
        raise ValueError('Invalid symbol observations')
    result['defined_crypto_symbols']=symbols
    saved=read_record(slot/'summary.json',expected_hash=result['summary_sha256'])
    if saved['identity']!=row['identity'] or saved.get('original_identity')!=row.get('original_identity'):
        raise ValueError('Summary identity changed')
    summary=saved['summary']
    if (summary.get('schema')!=2 or summary.get('project_version')!='0.1.186'
            or summary.get('receipt_sha256')!=V186_RECEIPTS or summary.get('target')!='esp32s3'
            or summary.get('sdk_commit')!='880a203ae603d08a94d06aa01e0d6761958e5e9e'
            or summary.get('sdk_version')!='5.5.6'):
        raise ValueError('Unexpected summary identity')
    # Only fixed file names and integer counts, never user-controlled filenames.
    artifacts={}
    for name in ('bootloader/bootloader.bin','partition_table/partition-table.bin','meshable_native_probe.bin','sdkconfig'):
        evidence=summary['matching_required_artifacts'][name]
        size=evidence['bytes']; digest=evidence['sha256']
        if type(size) is not int or not 0<size<=16*1024*1024 or not isinstance(digest,str) or not HEX.fullmatch(digest):
            raise ValueError('Invalid summary artifact')
        artifacts[name]={'bytes':size,'sha256':digest}
    repeat={}
    for name in ('map_identical','elf_identical','flasher_json_identical','stack_summary_identical'):
        if type(summary[name]) is not bool: raise ValueError('Invalid repeat observation')
        repeat[name]=summary[name]
    # Report per-mode maximum individual function stack record, NOT call-chain/runtime usage.
    units=('main.cpp','messaging.cpp','inbox.cpp','wire_frame.cpp','sealed_workspace.cpp','idf_sealed_probe.cpp')
    modes=('static','dynamic,bounded','dynamic')
    stacks=[]
    for leaf in ('first_stack_usage','second_stack_usage'):
        values=summary[leaf]; counts={k:0 for k in modes}; maxima={k:0 for k in modes}
        if set(values)!=set(units): raise ValueError('Unexpected stack units')
        for unit in units:
            for mode in modes:
                count=values[unit]['counts'][mode]; maximum=values[unit]['max_reported_bytes'][mode]
                if type(count) is not int or type(maximum) is not int or not 0<=count<=0xffffffff or not 0<=maximum<=0xffffffff:
                    raise ValueError('Invalid stack summary')
                counts[mode]+=count;maxima[mode]=max(maxima[mode],maximum)
        stacks.append({'counts':counts,'max_reported_bytes':maxima})
    result['candidate_review']={'original_firmware_version':'0.1.186','target':'esp32s3','sdk_version':'5.5.6',
        'matching_artifacts':artifacts,'repeat_observations':repeat,'individual_function_stack_observations':stacks,
        'classification':'Saved digest readback and compile-only observations; no independent builder, runtime stack, hardware, flash or release approval.'}
    return result


V188_IDENTITY = ('0f97c3792fa994f3024b10a3802b47b8a042494986ec29a4a0c380b773c46983',
                 'c7dec29ceb057b28f8bafefc576990341bd15224f13a4ea5064259f5cee482be')
V188_RESULT = {
    'candidate_sha256':'04b9f6d990e036b2180964827f547ebb54de22a97ff09e2610d4a92422890a28',
    'summary_sha256':'37dec8533da2add21d9ce0f55d636e9e1108d10671b6aa1afb922ea686c3c780',
    'preflight_tools_sha256':'7c90febf7708288225f9a58ff55ec68256706ed44ab698f12c6b336fa3b53726',
    'recovery_entry_sha256':'5e69fd413e929bbafd03b9b977e890d493716ae094290df2526fb06ebe6b4bba',
    'inspection_sha256':['d84e7887a8f785bc62c52a6300dd76c1a8b9a6bd1266e8f1f223762a4371ec96','4ca64acbb0bf7b9f2a59370b6a7aaea76eda37f3453e281456c24769c27d2942'],
    'receipt_sha256':list(V186_RECEIPTS),
}
def owner_v188_result(row):
    if (row.get('identity')!=list(V188_IDENTITY) or row.get('state')!='candidate-review-pending'
            or row.get('build_authorized') is not False or row.get('flashing_enabled') is not False
            or any(row.get(k)!=v for k,v in V188_RESULT.items())):
        raise ValueError('Not the exact owner-returned v188 result')


def inspection_report(base, build_id, report, *, active=False):
    """Bounded saved evidence only. Does not run tools or grant authority."""
    work=safe_dir(base/'build-recovery')
    failure=read_record(work/'failure.json') if os.path.lexists(work/'failure.json') else None
    if not failure or failure['identity']!=list(V186_IDENTITY) or failure.get('stage')!='offline-inspection':
        return False
    if (failure.get('state')!='failed' or failure.get('exit_code')!=1 or failure.get('error_kind')!='CalledProcessError'
            or bounded_digest(work/'first-inspection.log',65536)!=V186_INSPECTION_LOG):
        raise ValueError('Prior inspection evidence differs')
    build_recovery_source(base)
    records=safe_dir(base/'setup-recovery')
    for name in BUILD_STAGES[:8]:
        marker=read_record(records/('retry-stage-'+name+'.json'))
        if marker['identity']!=list(V186_IDENTITY) or marker.get('stage')!=name:
            raise ValueError('Prior stage differs')
    for name in BUILD_STAGES[8:]:
        if os.path.lexists(records/('retry-stage-'+name+'.json')): raise ValueError('Unexpected later build stage')
    for name,expected in zip(('first','second'),V186_RECEIPTS):
        if bounded_digest(safe_dir(work/name)/'native-receipt.json',2*1024*1024)!=expected:
            raise ValueError('Prior receipt differs')
    report['setup']={'state':'prior_setup_verified','stage':'sdk-install'}
    report['build']={'state':'prior_repeat_recorded','stage':'offline-inspection','receipt_sha256':V186_RECEIPTS,
                     'original_build_id':V186_IDENTITY[0]}
    report['next_entry']=None
    report['original_build_failure']={'state':'failed','stage':'offline-inspection','exit_code':1,'error_kind':'CalledProcessError'}
    slot=base/'inspection-recovery'
    if not os.path.lexists(slot):
        if not active and not any(os.path.lexists(work/name) for name in ('result.json','workshop-result.json','candidate','summary.json')) and all(not any(os.path.lexists(work/leaf/name) for name in ('offline-inspection.json','offline-image-info.log','offline-symbols.log','offline-symbols.txt')) for leaf in ('first','second')):
            report['inspection']={'state':'recovery_required'}
            report['next_entry']='run_inspection_recovery.py'
            report['next_action']='Authorize inspection-only recovery in the panel. Existing v186 firmware and receipts will be revalidated, not rebuilt.'
        else:
            report['inspection']={'state':'unavailable'}
            report['next_action']='Existing or active evidence needs review. Do not replay.'
        return True
    safe_dir(slot);stage=None; timeline=[];identity=None
    historical=False
    # Only the exact successful owner-returned v188 result may cross a revision.
    if not active and build_id!=V188_IDENTITY[0] and os.path.lexists(slot/'result.json'):
        prior=read_record(slot/'result.json')
        if prior['identity']==list(V188_IDENTITY):
            owner_v188_result(prior);historical=True
    accepted_id=V188_IDENTITY[0] if historical else build_id
    for name in INSPECTION_STAGES:
        p=slot/('stage-'+name+'.json')
        try: row=read_record(p)
        except FileNotFoundError: continue
        if (row['identity'][0]!=accepted_id or row.get('original_identity')!=list(V186_IDENTITY) or row.get('stage')!=name
                or (identity is not None and row['identity']!=identity)):
            raise ValueError('Recovery identity mismatch')
        identity=row['identity'];stage=name
        timeline.append({'stage':name,'recorded_at_utc':datetime.fromtimestamp(p.stat().st_mtime,timezone.utc).isoformat()})
    state={'state':'active' if active else 'interrupted','stage':stage,'timeline':timeline}
    if identity is not None: state.update(inspection_steps(slot,identity,stage))
    if not active:
        present=[name for name in ('result.json','failure.json') if os.path.lexists(slot/name)]
        if len(present)>1: raise ValueError('Conflicting terminal records')
        if present:
            row=read_record(slot/present[0])
            if (identity is None or row['identity']!=identity or row.get('original_identity')!=list(V186_IDENTITY)
                    or row.get('flashing_enabled') is not False or row.get('build_authorized') is not False):
                raise ValueError('Invalid terminal identity')
            if present[0]=='result.json':
                if stage!='final-consistency' or row.get('state')!='candidate-review-pending':
                    raise ValueError('Invalid candidate result stage')
                state.update(checked_candidate_result(work,slot,row),state='candidate-review-pending')
                if historical:
                    state['historical_recovery_build_id']=V188_IDENTITY[0]
                    report['next_entry']='run_inspection_recovery.py review'
            else:
                if row.get('state') not in ('failed','interrupted') or row.get('stage') not in INSPECTION_STAGES: raise ValueError('Invalid failure state')
                state.update(public_failure(row),state=row['state'],stage=row['stage'])
    if not active and present:
        state['terminal_recorded_at_utc']=datetime.fromtimestamp((slot/present[0]).stat().st_mtime,timezone.utc).isoformat()
    report['inspection']=state
    report['next_action']=('Foreground lock held; the panel response is not the outcome.' if active else
                           ('Exact prior v188 completion verified. Run the read-only candidate/linkage review; flashing locked.' if historical else 'Private v186 candidate receipt and digest observed; independent review required, flashing locked.') if state['state']=='candidate-review-pending' else
                           INSPECTION_HINTS.get(state.get('stage'),'No terminal result observed; preserve evidence. Do not replay.'))
    return True
