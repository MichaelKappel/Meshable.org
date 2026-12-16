"""Disposable foreground overlay, real filesystem and interruption tests."""
import fcntl
import os
from pathlib import Path
import stat
import subprocess
import sys
import unittest
from unittest.mock import patch

import test_hosted_update_preflight as fixtures
import hosted_update_transaction as txn
from hosted_update_preflight import preflight, Blocked


class TransactionTests(unittest.TestCase):
    def setUp(self):
        fixture=fixtures.PreflightTests('test_success_no_writes_and_preserve_guards')
        fixture.setUp(); self.addCleanup(fixture.doCleanups)
        self.f=fixture; self.root=fixture.root; self.private=self.root/'meshable-private'
        self.slot=self.private/txn.PENDING
        source=Path(__file__).resolve().parents[1]
        for name in txn.STABLE:
            data=(source/name).read_bytes(); p=self.root/name
            p.parent.mkdir(exist_ok=True,parents=True); p.write_bytes(data)
            self.f.entries[name]=data
        # Real existing public bytes and preserved host/private extras.
        (self.root/'AGENTS.md').write_bytes(b'previous rules'); (self.root/'AGENTS.md').chmod(0o640)
        (self.root/'README.md').write_bytes(b'previous readme')
        (self.root/'docs').mkdir(); (self.root/'docs/untracked.md').write_bytes(b'keep')
        (self.private/'old-candidate').write_bytes(b'private evidence')
        self.f.entries['docs/new/sub/file.md']=b'new file'
        # Keep the fixture website manifest in sync after adding stable launcher.
        import json
        entries=self.f.entries
        web={n.removeprefix('backend/'):txn.sha(b) for n,b in entries.items() if n.startswith('backend/') and n!='backend/DEPLOYMENT-ID.txt'}
        entries['backend/DEPLOYMENT-ID.txt']=json.dumps({'schema':1,'project_version':self.f.version,'build_id':txn.sha(json.dumps(web,sort_keys=True,separators=(',',':')).encode('ascii')),'files':web}).encode()
        self.f.write_release(); self.version=self.f.version; self.expected=self.f.expected
        self.before=self.snapshot()

    def snapshot(self):
        return {p.relative_to(self.root).as_posix():(p.read_bytes(),stat.S_IMODE(p.stat().st_mode))
                for p in self.root.rglob('*') if p.is_file() and not p.is_relative_to(self.private/txn.PENDING) and not any(x.startswith('update-history-') for x in p.parts)}

    def apply(self,**kw):return txn.apply(self.root,self.version,self.expected,maintenance=True,protection=lambda _:True,**kw)
    def rollback(self,**kw):return txn.rollback(self.root,self.version,self.expected,maintenance=True,**kw)
    def status(self):return txn.status(self.root,self.version,self.expected)['state']
    def close(self):return txn.close(self.root,self.version,self.expected,served_review=True)

    def test_apply_and_explicit_rollback_preserve_exact_prior_bytes_and_modes(self):
        self.assertEqual(self.apply()['state'],'update-applied-review-pending')
        self.assertEqual(self.status(),'update-applied')
        self.assertEqual((self.root/'AGENTS.md').read_bytes(),self.f.entries['AGENTS.md'])
        self.assertEqual(stat.S_IMODE((self.root/'AGENTS.md').stat().st_mode),0o640)
        for n in txn.GUARDS+txn.ANCHORS+txn.STABLE:
            self.assertEqual((self.root/n).read_bytes(),self.before[n][0])
        self.assertEqual((self.private/'old-candidate').read_bytes(),b'private evidence')
        self.assertEqual(self.rollback()['state'],'update-rolled-back-review-pending')
        self.assertEqual(self.snapshot(),self.before)
        self.assertFalse((self.root/'docs/new').exists())
        self.assertEqual(self.close()['state'],'update-transaction-closed')
        self.assertEqual(self.status(),'no-update-transaction')
        self.assertEqual(self.snapshot(),self.before)
        with self.assertRaisesRegex(txn.TransactionBlocked,'reference_already_used'):self.apply()

    def test_successful_accept_requires_explicit_review_and_rechecks_files(self):
        self.apply()
        with self.assertRaisesRegex(txn.TransactionBlocked,'served_review_required'):
            txn.close(self.root,self.version,self.expected)
        (self.root/'README.md').write_bytes(b'unexpected change')
        with self.assertRaisesRegex(txn.TransactionBlocked,'destination_drift'):self.close()
        (self.root/'README.md').write_bytes(self.f.entries['README.md'])
        self.close(); self.assertEqual(self.status(),'no-update-transaction')
        self.assertEqual((self.root/'README.md').read_bytes(),self.f.entries['README.md'])

    def test_owner_confirmation_and_failed_protection(self):
        with self.assertRaisesRegex(txn.TransactionBlocked,'maintenance'):
            txn.apply(self.root,self.version,self.expected,protection=lambda _:True)
        with self.assertRaisesRegex(txn.TransactionBlocked,'private_protection'):
            txn.apply(self.root,self.version,self.expected,maintenance=True,protection=lambda p:p.name=='update-inbox')
        self.assertEqual(self.status(),'update-preparing'); self.assertEqual(self.snapshot(),self.before)
        with self.assertRaisesRegex(txn.TransactionBlocked,'rollback_not_admitted'):self.rollback()
        txn.abandon(self.root,self.version,self.expected,maintenance=True)
        self.assertEqual(self.snapshot(),self.before)

    def test_abrupt_exit_and_rollback_without_incoming_archives(self):
        # Kill the actual child after a replacement; no exception unwind or cleanup.
        pid=os.fork()
        if pid==0:
            try:self.apply(fault=lambda step,name:os._exit(73) if step=='replaced' else None)
            except BaseException:os._exit(74)
            os._exit(75)
        _,rc=os.waitpid(pid,0); self.assertEqual(os.waitstatus_to_exitcode(rc),73)
        self.assertEqual(self.status(),'update-prepared')
        self.assertNotEqual(self.snapshot(),self.before)
        with self.assertRaisesRegex(txn.TransactionBlocked,'transaction_pending'):self.apply()
        with self.assertRaisesRegex(Blocked,'transaction_pending'):preflight(self.root,self.version,self.expected)
        # Rollback never needs release ZIPs or a working current app import.
        for p in self.f.inbox.glob('*.zip'):p.unlink()
        self.before={k:v for k,v in self.before.items() if not k.endswith('.zip')}
        self.rollback();self.assertEqual(self.snapshot(),self.before)

    def test_interrupted_rollback_can_be_explicitly_retried(self):
        self.apply()
        def cut(step,name):raise InterruptedError() if step=='restored' else AssertionError()
        with self.assertRaises(InterruptedError):self.rollback(fault=cut)
        self.assertEqual(self.status(),'update-rolling-back');self.rollback()
        self.assertEqual(self.snapshot(),self.before)

    def test_precheck_rejects_damaged_backup_and_unexpected_destination_without_writes(self):
        self.apply(); after=self.snapshot()
        p=self.slot/'backup'/txn.backup_name('AGENTS.md');original=p.read_bytes();p.write_bytes(b'bad')
        with self.assertRaisesRegex(txn.TransactionBlocked,'backup_digest'):self.rollback()
        self.assertEqual(self.snapshot(),after);p.write_bytes(original)
        (self.root/'README.md').write_bytes(b'unknown third version');after=self.snapshot()
        with self.assertRaisesRegex(txn.TransactionBlocked,'destination_drift'):self.rollback()
        self.assertEqual(self.snapshot(),after)

    def test_pending_blocks_build_lock_and_wrong_reference(self):
        import hosted_native_build
        self.apply()
        with self.assertRaisesRegex(ValueError,'Pending source update'):
            with hosted_native_build.exclusive(self.f.base):self.fail('lock admitted')
        with self.assertRaisesRegex(txn.TransactionBlocked,'transaction_identity'):
            txn.status(self.root,self.version,'0'*64)
        fd=os.open(self.f.base,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            with self.assertRaises(BlockingIOError):self.rollback()
        finally:os.close(fd)

    def test_recovery_entry_change_blocked_before_backup(self):
        (self.root/'tools/hosted_update_transaction.py').write_bytes(b'changed recovery module')
        with self.assertRaisesRegex(txn.TransactionBlocked,'recovery_entry_change'):self.apply()
        self.assertFalse(self.slot.exists())

    def test_symlink_and_unknown_files_in_new_directory(self):
        self.apply()
        p=self.root/'docs/new/sub/owner-note.md';p.write_bytes(b'unknown')
        self.rollback()
        self.assertEqual(p.read_bytes(),b'unknown')
        self.assertFalse((self.root/'docs/new/sub/file.md').exists())

    def test_journal_drift_blocks_recovery(self):
        self.apply(); after=self.snapshot();p=self.slot/'plan.json';p.write_bytes(p.read_bytes()+b' ')
        with self.assertRaisesRegex(txn.TransactionBlocked,'journal_digest'):self.rollback()
        self.assertEqual(self.snapshot(),after)

    @unittest.skipIf(os.geteuid()==0,'Unprivileged panel entry required')
    def test_real_panel_recovery_entry_survives_unimportable_app(self):
        self.apply()
        # Fixture app files are not an importable application. Recovery must not bootstrap them.
        args=[sys.executable,str(self.root/'backend/run_verify_site.py')]
        import json
        def panel(op,*extra):
            r=subprocess.run([*args,op,self.version,self.expected,*extra],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr);return json.loads(r.stdout)
        self.assertEqual(panel('update-status')['state'],'update-applied')
        self.assertEqual(panel('update-rollback','maintenance-confirmed')['state'],'update-rolled-back-review-pending')
        self.assertEqual(self.snapshot(),self.before)


if __name__=='__main__':unittest.main()
