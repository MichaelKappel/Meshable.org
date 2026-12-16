"""Explicit foreground overlay transaction, with independent stdlib rollback.

Not an HTTP handler. Requires a quiesced owner-managed deployment. The lock
coordinates Meshable operations, not Passenger, File Manager or other writers.
Private state is trusted same-account storage, not a tamper-proof journal.
"""
from contextlib import contextmanager
import fcntl
import hashlib
import io
import json
import os
from pathlib import Path
import re
import secrets
import stat
from zipfile import ZipFile

LIMIT = 16 * 1024**2
TOTAL = 256 * 1024**2
JOURNAL_LIMIT = 8 * 1024**2
PENDING = 'update-transaction'
STABLE = ('backend/run_verify_site.py', 'tools/hosted_update_transaction.py')
GUARDS = ('.htaccess', 'backend/.htaccess')
ANCHORS = tuple('.uai/'+n+'.uai' for n in ('totem','taboo','talisman'))
PHASES = ('preparing','prepared','applied','rolling-back','rolled-back','accepted')


class TransactionBlocked(ValueError):
    """Fixed reason, no private path or contents."""


def need(ok, reason):
    if not ok:
        raise TransactionBlocked(reason)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def encoded(obj):
    return (json.dumps(obj,sort_keys=True,separators=(',',':'))+'\n').encode('ascii')


def reference(version, checksum):
    need(re.fullmatch(r'(?:0|[1-9][0-9]{0,8})(?:\.(?:0|[1-9][0-9]{0,8})){2}',version)
         and re.fullmatch(r'[0-9a-f]{64}',checksum),'invalid_release_reference')


def directory(path, private=False):
    need(path.is_absolute() and path.resolve(strict=True)==path,'unsafe_directory')
    st=path.lstat()
    need(stat.S_ISDIR(st.st_mode) and st.st_uid==os.geteuid() and
         (stat.S_IMODE(st.st_mode)==0o700 if private else not st.st_mode&0o022),'unsafe_directory')
    return path


@contextmanager
def locked(root):
    directory(root)
    private=directory(root/'meshable-private',True)
    base=directory(private/'hosted-native',True)
    fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try:
        fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        yield private
    finally:
        os.close(fd)


def sync_dir(path):
    fd=os.open(path,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try: os.fsync(fd)
    finally: os.close(fd)


def safe_name(name):
    # Recovery must not import potentially replaced source-policy modules.
    parts=name.split('/')
    restricted={'meshable-private','meshable-diagnostics','.git','__pycache__','.venv','admin-access.txt','query-reviewed.txt'}
    need(name.casefold()!='docs/long-term-memory/research/creative-method-source.pdf' and len(name)<=512 and all(p not in ('','.','..') and not any(ord(c)<32 or ord(c)==127 or c in ':\\' for c in p)
         and p.casefold() not in restricted and '.private' not in p.casefold() and not p.casefold().startswith(('.access-','meshable-probe-')) for p in parts), 'unsafe_journal_path')
    return parts


def target(root,name,create=False):
    parts=safe_name(name); path=root
    for part in parts[:-1]:
        parent=path; path=path/part
        if not os.path.lexists(path):
            if not create: return root/name
            path.mkdir(mode=0o755); sync_dir(parent)
        directory(path)
    return path/parts[-1]


def read_file(path,limit=LIMIT,private=False):
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    with os.fdopen(fd,'rb') as f:
        st=os.fstat(f.fileno()); mode=stat.S_IMODE(st.st_mode)
        need(stat.S_ISREG(st.st_mode) and st.st_nlink==1 and st.st_uid==os.geteuid() and
             not mode&0o7022 and (not private or mode==0o600) and 0<=st.st_size<=limit,'unsafe_file')
        data=f.read(limit+1); end=os.fstat(f.fileno())
        need(len(data)==st.st_size and (st.st_size,st.st_mtime_ns,st.st_ctime_ns)==(end.st_size,end.st_mtime_ns,end.st_ctime_ns),'file_changed')
        return data,mode


def observed(root,name):
    p=target(root,name)
    if not os.path.lexists(p): return None,None
    raw,mode=read_file(p)
    return sha(raw),mode


def atomic(path,data,mode,private):
    # Same-filesystem rename required; never fall back to partial public copy.
    tmp=private/('.pending-'+secrets.token_hex(16))
    fd=os.open(tmp,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600)
    try:
        with os.fdopen(fd,'wb') as f:
            f.write(data); f.flush(); os.fchmod(f.fileno(),mode); os.fsync(f.fileno())
        os.replace(tmp,path)
        sync_dir(path.parent)
        if path.parent!=private: sync_dir(private)
    finally:
        if os.path.lexists(tmp): tmp.unlink()


def set_state(slot,version,checksum,phase,plan_hash=None):
    state={'schema':1,'version':version,'checksum':checksum,'phase':phase,'plan_sha256':plan_hash}
    atomic(slot/'state.json',encoded(state),0o600,slot)
    need(read_file(slot/'state.json',private=True)[0]==encoded(state),'state_readback_failed')
    return state


def load_state(slot,version,checksum):
    directory(slot,True)
    state=json.loads(read_file(slot/'state.json',private=True)[0])
    need(set(state)=={'schema','version','checksum','phase','plan_sha256'} and state['schema']==1 and
         state['version']==version and state['checksum']==checksum and state['phase'] in PHASES,'transaction_identity_mismatch')
    if state['phase']!='preparing':
        need(isinstance(state['plan_sha256'],str) and re.fullmatch('[0-9a-f]{64}',state['plan_sha256']),'invalid_journal')
    return state


def load_plan(root,slot,state):
    raw,_=read_file(slot/'plan.json',JOURNAL_LIMIT,True)
    need(sha(raw)==state['plan_sha256'],'journal_digest_mismatch')
    plan=json.loads(raw); st=root.stat()
    need(set(plan)=={'schema','root_identity','version','checksum','files','absent_dirs'} and plan['schema']==1 and
         plan['root_identity']==[st.st_dev,st.st_ino] and plan['version']==state['version'] and plan['checksum']==state['checksum'] and
         isinstance(plan['files'],dict) and 0<len(plan['files'])<=10000 and isinstance(plan['absent_dirs'],list),'invalid_journal')
    dirs=set()
    for name,row in plan['files'].items():
        parts=safe_name(name); dirs.update('/'.join(parts[:i]) for i in range(1,len(parts)))
        need(isinstance(row,list) and len(row)==3 and re.fullmatch('[0-9a-f]{64}',row[1]) and
             ((row[0] is None and row[2] is None) or (isinstance(row[0],str) and re.fullmatch('[0-9a-f]{64}',row[0]) and
              type(row[2]) is int and 0<=row[2]<=0o777 and not row[2]&0o022)),'invalid_journal')
    need(set(plan['absent_dirs'])<=dirs and all(n in plan['files'] and plan['files'][n][0]==plan['files'][n][1]
         for n in (*STABLE,*GUARDS,*ANCHORS)),'invalid_journal')
    return plan


def backup_name(name): return sha(name.encode('utf-8'))+'.bak'


def expected_mode(row): return 0o644 if row[2] is None else row[2]


def check_files(root,plan,phase):
    for name,row in plan['files'].items():
        old,new,mode=row; before=(old,mode); after=(new,expected_mode(row))
        allowed=(before,) if phase=='old' else (after,) if phase=='new' else (before,after)
        need(observed(root,name) in allowed,'destination_drift')


def check_backups(slot,plan):
    backup=directory(slot/'backup',True); total=0
    for name,(old,new,mode) in plan['files'].items():
        if old is not None and old!=new:
            raw,_=read_file(backup/backup_name(name),private=True); total+=len(raw)
            need(total<=TOTAL and sha(raw)==old,'backup_digest_mismatch')
    return backup


def result(state, **extra):
    return {'state':state,'build_authorized':False,'flashing_enabled':False,**extra}


def apply(root,version,checksum,*,maintenance=False,protection=None,fault=None):
    """New transaction only. Never automatically resume or roll back a failure."""
    reference(version,checksum)
    need(maintenance is True and protection is not None,'owner_maintenance_and_protection_required')
    from hosted_update_preflight import plan_locked
    with locked(root) as private:
        slot=private/PENDING
        need(not os.path.lexists(slot),'update_transaction_pending')
        need(not os.path.lexists(private/('update-history-'+version+'-'+checksum)),'transaction_reference_already_used')
        info,hashes,archives=plan_locked(root,version,checksum)
        # Recovery code must survive every forward replacement and failed rollback.
        for name in STABLE:
            need(name in hashes and observed(root,name)[0]==hashes[name],'recovery_entry_change_requires_manual_update')
        need(protection(private/'update-inbox'),'private_protection_not_verified')
        slot.mkdir(mode=0o700); sync_dir(private)
        set_state(slot,version,checksum,'preparing')
        need(protection(slot),'private_protection_not_verified')
        backup=slot/'backup'; backup.mkdir(mode=0o700); sync_dir(slot)
        need(protection(backup),'private_protection_not_verified')
        files={}; absent=set(); total=0
        for name,new in sorted(hashes.items()):
            p=target(root,name); old=mode=None
            if os.path.lexists(p):
                raw,mode=read_file(p); old=sha(raw)
                if name in GUARDS: new=old
                if name in (*ANCHORS,*STABLE): need(old==new,'protected_source_drift')
                if old!=new:
                    total+=len(raw); need(total<=TOTAL,'backup_expansion_limit')
                    atomic(backup/backup_name(name),raw,0o600,slot)
            else:
                for parent in p.parents:
                    if parent==root: break
                    if not os.path.lexists(parent): absent.add(parent.relative_to(root).as_posix())
            files[name]=[old,new,mode]
        st=root.stat(); plan={'schema':1,'root_identity':[st.st_dev,st.st_ino],'version':version,'checksum':checksum,'files':files,'absent_dirs':sorted(absent)}
        raw=encoded(plan); need(len(raw)<=JOURNAL_LIMIT,'journal_expansion_limit')
        atomic(slot/'plan.json',raw,0o600,slot); ph=sha(raw)
        check_backups(slot,plan); check_files(root,plan,'old')
        state=set_state(slot,version,checksum,'prepared',ph)
        need(load_plan(root,slot,state)==plan,'journal_readback_failed')
        if fault: fault('prepared',None)
        # Incoming bytes are the exact previously validated in-memory archives.
        # Install the website identity manifest last; it is not a commit marker.
        with ZipFile(io.BytesIO(archives[0])) as a, ZipFile(io.BytesIO(archives[1])) as b:
            for name,row in sorted(files.items(),key=lambda x:(x[0]=='backend/DEPLOYMENT-ID.txt',x[0])):
                if row[0]==row[1]: continue
                need(observed(root,name)==(row[0],row[2]),'destination_drift')
                data=(a if name in a.NameToInfo else b).read(name)
                need(sha(data)==row[1],'incoming_digest_mismatch')
                atomic(target(root,name,True),data,expected_mode(row),slot)
                if fault: fault('replaced',name)
        check_files(root,plan,'new')
        set_state(slot,version,checksum,'applied',ph)
        return result('update-applied-review-pending',target_version=version,target_build_id=info['target_build_id'],verified_files=len(files),update_applied=True)


def rollback(root,version,checksum,*,maintenance=False,fault=None):
    reference(version,checksum); need(maintenance is True,'owner_maintenance_required')
    with locked(root) as private:
        slot=private/PENDING; state=load_state(slot,version,checksum)
        need(state['phase'] in ('prepared','applied','rolling-back'),'rollback_not_admitted')
        plan=load_plan(root,slot,state); backup=check_backups(slot,plan)
        check_files(root,plan,'mixed')  # validate everything before any restore
        set_state(slot,version,checksum,'rolling-back',state['plan_sha256'])
        for name,row in sorted(plan['files'].items(),key=lambda x:(x[0]=='backend/DEPLOYMENT-ID.txt',x[0])):
            old,new,mode=row
            if old==new or observed(root,name)==(old,mode): continue
            need(observed(root,name)==(new,expected_mode(row)),'destination_drift')
            p=target(root,name)
            if old is None: p.unlink(); sync_dir(p.parent)
            else:
                raw,_=read_file(backup/backup_name(name),private=True)
                need(sha(raw)==old,'backup_digest_mismatch')
                atomic(p,raw,mode,slot)
            if fault: fault('restored',name)
        for name in sorted(plan['absent_dirs'],key=lambda n:(-n.count('/'),n)):
            p=target(root,name)
            if os.path.lexists(p):
                directory(p)
                if not any(p.iterdir()): p.rmdir(); sync_dir(p.parent)
        check_files(root,plan,'old')
        set_state(slot,version,checksum,'rolled-back',state['plan_sha256'])
        return result('update-rolled-back-review-pending',target_version=version,update_applied=False)


def status(root,version,checksum):
    reference(version,checksum)
    with locked(root) as private:
        slot=private/PENDING
        if not os.path.lexists(slot): return result('no-update-transaction')
        if not os.path.lexists(slot/'state.json'):
            return result('update-preparation-incomplete',requires_owner_review=True)
        state=load_state(slot,version,checksum)
        if state['phase']!='preparing': load_plan(root,slot,state)
        return result('update-'+state['phase'],target_version=version,requires_owner_review=True)


def close(root,version,checksum,*,served_review=False):
    """Owner separately confirms served identity/denials; no HTTP acceptance inferred."""
    reference(version,checksum); need(served_review is True,'owner_served_review_required')
    with locked(root) as private:
        slot=private/PENDING; state=load_state(slot,version,checksum)
        need(state['phase'] in ('applied','rolled-back','accepted'),'close_not_admitted')
        plan=load_plan(root,slot,state); check_backups(slot,plan)
        check_files(root,plan,'old' if state['phase']=='rolled-back' else 'new')
        dest=private/('update-history-'+version+'-'+checksum)
        need(not os.path.lexists(dest),'history_already_exists')
        if state['phase']=='applied': set_state(slot,version,checksum,'accepted',state['plan_sha256'])
        os.rename(slot,dest); sync_dir(private)
        return result('update-transaction-closed',target_version=version)


def abandon(root,version,checksum,*,maintenance=False):
    """Close only pre-mutation preparation, preserving all private evidence."""
    reference(version,checksum); need(maintenance is True,'owner_maintenance_required')
    with locked(root) as private:
        slot=private/PENDING; state=load_state(slot,version,checksum)
        need(state['phase']=='preparing','abandon_not_admitted')
        dest=private/('update-history-'+version+'-'+checksum)
        need(not os.path.lexists(dest),'history_already_exists')
        os.rename(slot,dest); sync_dir(private)
        return result('update-preparation-abandoned',target_version=version,update_applied=False)
