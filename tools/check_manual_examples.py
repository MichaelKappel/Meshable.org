"""Execute published manual's command blocks against the real host simulator.
No hardware, RF, network connection or real data. Use a disposable workspace.
"""
import argparse
from html.parser import HTMLParser
from pathlib import Path
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]


class Blocks(HTMLParser):
    def __init__(self, html):
        super().__init__(); self.active = False; self.blocks = []; self.feed(html)
    def handle_starttag(self, tag, attrs):
        if tag == 'pre': self.active = True; self.blocks.append('')
    def handle_endtag(self, tag):
        if tag == 'pre': self.active = False
    def handle_data(self, data):
        if self.active: self.blocks[-1] += data


def block(chapter, index):
    path = ROOT / 'backend/app/templates' / f'doc-{chapter}.html'
    return Blocks(path.read_text(encoding='utf-8')).blocks[index].strip()


def check(executable):
    with tempfile.TemporaryDirectory(prefix='meshable-manual-') as workspace:
        def simulate(args, commands):
            return subprocess.run([str(executable), *args], input=commands+'\nquit\n', text=True,
                                  capture_output=True, check=True, timeout=15)

        def saved(directory, pattern):
            return {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in directory.glob(pattern)}

        def folder(name):
            path = Path(workspace)/name
            path.mkdir(mode=0o700)
            return path
        label_dir = folder("label")
        history_dir = folder("sender-history")
        contact_dir = folder("contact-conversation")
        draft_dir = folder("conversation-draft")
        shelf_dir = folder("archive-page")
        loss_dir = folder("storage-loss")
        reload_dir = folder("workspace-reload")
        settings_dir = folder("settings-review")
        selective_dir = folder("selective-history")
        executor_dir = folder("task-return")
        scenarios = (
            ('contextual reply', block('messaging', -1), (), ('Locked recipient', 'Queued #1 (not delivered)', 'Sender history | retained, not delivery proof', 'Queue/discard returns to source view', 'On my way')),
            ('network triage', block('messaging', -2), (), ('View network: Meshtastic', 'View network: MeshCore', 'Meshtastic | Find:', 'MeshCore | Find:', '1/1 | Meshtastic | RX', 'Contacts | network-qualified')),
            ('queued public fixture', block('messaging', -3), (), ('Public MT queue fixture admitted | local #1 | request 16909060', 'Awaiting public MT fixture routing', 'Public MT queue fixture report staged; no delivery proof', 'Public MT fixture negative response', 'Adapter accepted; delivery unknown')),
            ('adapter reports', block('messaging', -4), (), ('Awaiting adapter report', 'SIMULATED report staged; no delivery proof', 'Adapter response; not delivery proof', 'Adapter accepted; delivery unknown')),
            ('task return', block('storage', 8), ('--state-dir', str(executor_dir)), ('executor-owned | join required', 'Storage executor joined; publication remains explicit', 'Workspace snapshot saved; newer RAM edits retained', 'Workspace saved and read back', 'SIMULATED tone start MeshCore accepted', 'History 2 | Contacts 0')),
            ('selective history', block('messaging', 10), ('--state-dir', str(selective_dir)), ('Copy selected inbox message to RAM history?', 'Keep inbox only (safe)', 'Remove ONE reviewed history entry', 'Remove one from RAM', 'Workspace saved and read back', 'History 1 | Contacts 0')),
            ('settings reload review', block('storage', 7), ('--state-dir', str(settings_dir)), ('Replace unsaved settings from SD?', 'Keep RAM (safe)', 'Brightness: 25%', 'Unsaved changes', 'Brightness: 100%', 'Loaded')),
            ('workspace reload', block('storage', 6), ('--state-dir', str(reload_dir)), ('Workspace saved and read back', 'Workspace reloaded; no disk write', 'Contact MeshCore public Demo', 'History 0 | Contacts 1')),
            ('receive health', block('controls', 1), (), ('Meshtastic RX | runtime RAM counts', 'MeshCore RX | runtime RAM counts', 'Inbox retained: 1 | Missed: 0', 'Inbox retained: 2 | Missed: 0', 'RAM history: 2 | Of missed: 0', 'Not RF loss, durable save or audible proof', 'Alert queue | runtime RAM counts', 'Accepted: 3 | Pending:', 'RX + timer requests; not audible proof')),
            ('tx hold', block('messaging', 9), (), ('TX HOLD', 'TX held; no submission attempted', 'Runtime TX held; no submission attempted', 'SIMULATED alert request MeshCore accepted', 'Keep held (safe)', 'Adapter accepted; delivery unknown')),
            ('tx results', block('messaging', 8), (), ('Busy deferrals: 1 | R: results', 'Adapter accepted; delivery unknown', 'Acceptance uncertain; no replay', 'TX results | 2/2 | RAM only')),
            ('compose', block('messaging', 0), (), ('Queued #1 (not delivered)', 'Outcome #1: submitted; not delivered')),
            ('inbox', block('messaging', 1) + '\nback', (), ('Unread MT:1 MC:1', 'Meshtastic from peer: hello [Unread]')),
            ('paused draft', block('messaging', 2), (), ('Draft paused (RAM only)', 'Meshtastic from other: Incoming while paused', 'Draft MeshCore to peer', 'Keep this draft', 'Discard unsent RAM draft?', 'Keep draft (safe)')),
            ('edit queued', block('messaging', 3), (), ('Queued #1 (not delivered)', 'Return queued message to draft?', 'Keep queued (safe)', 'Compose | MeshCore', 'Corrected message', 'Review before queueing | MeshCore')),
            ('read cleanup', block('messaging', 4), (), ('Review cleanup | already-read RAM only', '1 read matches in current view', 'Keep all (safe)', 'Unread MT:1 MC:0 (RAM)', 'unread arrival')),
            ('saver', block('controls', 0), (), ('ENERGY SAVER ON | Screen off', 'Unread MT:1 MC:0')),
            ('workspace', block('storage', 1), ('--state-dir', workspace), ('Workspace saved and read back', 'History 1 | Contacts 1')),
            ('sender history', block('messaging', 5), ('--state-dir', str(history_dir)), ('Sender history | retained, not delivery proof', '1/1 | MeshCore | RX', 'Sender view | 1/1 matches', 'Inbox | 1/2 matches')),
            ('contact conversation', block('messaging', 6), ('--state-dir', str(contact_dir)), ('Contact history | retained, not delivery proof', '1/1 | MeshCore | RX', 'Contacts | network-qualified', 'Find: Tr', 'Compose | MeshCore')),
            ('conversation draft', block('messaging', 7), ('--state-dir', str(draft_dir)), ('Open saved draft for this conversation?', 'Cancel (safe)', 'Open saved draft', 'Compose | MeshCore', 'Finish later', 'Workspace saved and read back')),
            ('archive page', block('storage', 3), ('--state-dir', str(shelf_dir)), ('2/2 | Meshtastic | RX', 'Archive seal: verified', 'Segments 1/8 | Entries 2 | Matches 2 | Page 1', 'Segments 1/8 | Entries 2 | Matches 1 | Page 1', 'History 2 | Contacts 0')),
            ('storage loss', block('storage', 4), ('--state-dir', str(loss_dir)), ('Workspace saved and read back', 'SIMULATED storage loss', 'Storage worker: retired', 'ENERGY SAVER ON | Screen off', 'Workspace disk: unavailable', 'History 3 | Contacts 0')),
            ('sender label', block('storage', 2), ('--state-dir', str(label_dir)), ('Inbox 1/2 | Local: Trail', 'Local label (unverified): Trail', 'Workspace saved and read back', 'History 2 | Contacts 1')),
        )
        for name, commands, args, expected in scenarios:
            result = simulate(args, commands)
            if 'Rejected or not due' in result.stdout or any(item not in result.stdout for item in expected):
                raise RuntimeError(f'Manual scenario {name} failed:\n{result.stdout}\n{result.stderr}')
            if name == 'contextual reply' and (result.stdout.count('Queued #') != 1 or 'SIMULATED adapter accepted' in result.stdout):
                raise RuntimeError('Contextual workflow must queue exactly once without adapter submission')
            if name == 'task return':
                restarted = simulate(args, 'history\nworkspace-status')
                if (result.stdout.count('Storage executor launched') != 2 or result.stdout.count('Storage executor joined') != 2 or
                        'Archived RX MeshCore peer: baseline' not in restarted.stdout or 'Archived RX MeshCore peer: while-saving' not in restarted.stdout or
                        'History 2 | Contacts 0' not in restarted.stdout or 'Queued #' in result.stdout+restarted.stdout or 'Rejected or not due' in restarted.stdout):
                    raise RuntimeError('Persistent task workflow or restart failed: '+restarted.stdout)
            if name == 'selective history':
                restarted = simulate(args, 'history\nworkspace-status')
                if ('Keep this' not in restarted.stdout or 'Remove this' in restarted.stdout or 'History 1 | Contacts 0' not in restarted.stdout or
                        'Queued #' in result.stdout+restarted.stdout or 'SIMULATED adapter accepted' in result.stdout+restarted.stdout or 'Rejected or not due' in restarted.stdout):
                    raise RuntimeError('Selective history restart/no-replay contract failed: '+restarted.stdout)
            if name == 'settings reload review':
                before = saved(settings_dir, 'meshable-prefs-*.bin')
                reviewed = simulate(args, 'settings\nselect\nreload\nframe\nnext\nselect\nframe')
                after = saved(settings_dir, 'meshable-prefs-*.bin')
                if not before or before != after or 'Rejected or not due' in reviewed.stdout or 'Brightness: 100%' not in reviewed.stdout or 'Keep RAM (safe)' not in reviewed.stdout:
                    raise RuntimeError('Settings read-only review contract failed: '+reviewed.stdout)
            if name == 'workspace reload':
                before = saved(reload_dir, 'meshable-workspace-*.bin')
                restarted = simulate(args, 'workspace\nworkspace-reload\ncontacts')
                after = saved(reload_dir, 'meshable-workspace-*.bin')
                if not before or before != after or 'Workspace reloaded; no disk write' not in restarted.stdout or 'Contact MeshCore public Demo' not in restarted.stdout or 'Rejected or not due' in restarted.stdout or 'Queued #' in result.stdout+restarted.stdout:
                    raise RuntimeError('Reload read-only/restart contract failed: '+restarted.stdout)
            if name == 'queued public fixture':
                if result.stdout.count('Public MT queue fixture admitted') != 1 or result.stdout.count('Public MT queue fixture report staged') != 1 or 'SIMULATED adapter accepted' in result.stdout or 'SIMULATED tone start' in result.stdout:
                    raise RuntimeError('Public queue fixture provenance/no replay contract failed: '+result.stdout)
            if name == 'adapter reports':
                if result.stdout.count('SIMULATED adapter accepted')!=1 or result.stdout.count('Queued #')!=1 or 'Adapter reported timeout' in result.stdout or result.stdout.count('Adapter response; not delivery proof')!=2:
                    raise RuntimeError('Report duplicate or no replay contract failed: '+result.stdout)
            if name == 'tx hold':
                before, _, after = result.stdout.partition('Keep held (safe)')
                if 'SIMULATED adapter accepted' in before or after.count('SIMULATED adapter accepted') != 1 or 'Outcome #0' in result.stdout:
                    raise RuntimeError('Held queue attempted submission or fabricated an outcome: ' + result.stdout)
            if name == 'paused draft'  and ('Queued #' in result.stdout or 'SIMULATED adapter accepted' in result.stdout):
                raise RuntimeError('Paused draft scenario unexpectedly queued or submitted a message')
            if name == 'edit queued' and (result.stdout.count('Queued #') != 1 or 'SIMULATED adapter accepted' in result.stdout):
                raise RuntimeError('Return-to-draft unexpectedly requeued or submitted')
            if name in ('sender history', 'contact conversation', 'conversation draft') and ('Queued #' in result.stdout or 'SIMULATED adapter accepted' in result.stdout):
                raise RuntimeError('History visit unexpectedly queued or submitted a message')
            if name == 'conversation draft':
                restarted = simulate(args, 'contacts-view\nconfirm\nnext\nselect\nresume\nnext\nselect\nframe')
                if 'Rejected or not due' in restarted.stdout or 'Compose | MeshCore' not in restarted.stdout or 'Finish later' not in restarted.stdout or 'Queued #' in restarted.stdout or 'SIMULATED adapter accepted' in restarted.stdout:
                    raise RuntimeError('Persisted conversation draft or no-replay contract failed: ' + restarted.stdout)
            if name == 'archive page':
                restarted = simulate(args, 'archive-find mt 1 BETA\nworkspace-status')
                if 'Rejected or not due' in restarted.stdout or 'Segments 1/8 | Entries 2 | Matches 1 | Page 1' not in restarted.stdout or 'History 0 | Contacts 0' not in restarted.stdout or 'Queued #' in result.stdout+restarted.stdout or 'SIMULATED adapter accepted' in result.stdout+restarted.stdout:
                    raise RuntimeError('Archive restart or no-replay contract failed: '+restarted.stdout)
            if name == 'storage loss':
                restarted = simulate(args, 'workspace-status')
                if 'History 1 | Contacts 0' not in restarted.stdout or 'Queued #' in result.stdout+restarted.stdout or result.stdout.count('Workspace saved and read back') != 1:
                    raise RuntimeError('Media-loss restart or no automatic write contract failed: '+restarted.stdout)
            if name == 'sender label':
                if 'Queued #' in result.stdout or 'SIMULATED adapter accepted' in result.stdout:
                    raise RuntimeError('Label workflow unexpectedly queued or submitted a message')
                restarted = simulate(args, 'contacts\nhistory-view\ntype T\ntype r\nframe')
                if 'Rejected or not due' in restarted.stdout or any(item not in restarted.stdout for item in ('Contact MeshCore same Trail', 'Local label (unverified): Trail', '1/1 | MeshCore')) or 'Queued #' in restarted.stdout:
                    raise RuntimeError('Persisted label/history lookup or no-replay contract failed: ' + restarted.stdout)
            print(f'{name}: published commands and expected observations passed')

        # Negative workflow: exactly one stale review must be rejected, then
        # a fresh resume and an authorization loss during submit retire one ID.
        grant = subprocess.run([str(executable)],input=block('messaging',11)+'\nquit\n',text=True,capture_output=True,check=True,timeout=15)
        if (grant.stdout.count('Rejected or not due')!=1 or grant.stdout.count('SIMULATED grant changed during submission')!=1 or
                grant.stdout.count('Outcome #1: uncertain; not retried')!=1 or 'Queue, network or TX grant changed' not in grant.stdout or
                'Acceptance uncertain; no replay' not in grant.stdout or 'SIMULATED adapter accepted' in grant.stdout or
                'TX RESULTS | OFFLINE' not in grant.stdout):
            raise RuntimeError('TX grant continuity scenario failed: '+grant.stdout)
        print('tx grant continuity: stale review and exact uncertain retirement passed')

        # An isolated synthetic two-slot workspace, never an actual user file.
        # Create both records using the real simulator, then inject a CRC-valid
        # malformed newest record into the disposable copy while no writer runs.
        recovery_dir = Path(workspace)/"semantic-recovery"
        recovery_dir.mkdir(mode=0o700)
        args = [str(executable), '--state-dir', str(recovery_dir)]
        prepared = subprocess.run(args, input='archive-on\nreceive mc peer Older\nworkspace-save\nreceive mc peer Newer\nworkspace-save\nquit\n', text=True, capture_output=True, check=True, timeout=15)
        if prepared.stdout.count('Workspace saved and read back') != 2 or 'Rejected or not due' in prepared.stdout:
            raise RuntimeError('Semantic recovery fixture preparation failed: ' + prepared.stdout)
        older = recovery_dir/'meshable-workspace-a.bin'
        newest = recovery_dir/'meshable-workspace-b.bin'
        original = older.read_bytes()
        invalid = bytearray(newest.read_bytes())
        invalid[-5] = 1
        invalid[-4:] = zlib.crc32(invalid[:-4]).to_bytes(4, 'little')
        newest.write_bytes(invalid)
        inspected = subprocess.run(args, input=block('storage', 5)+'\nquit\n', text=True, capture_output=True, check=True, timeout=15)
        for expected in ('Workspace disk: recovered; writes locked', 'Archive OFF | History 1 | Contacts 0', 'Archived RX MeshCore peer: Older'):
            if expected not in inspected.stdout:
                raise RuntimeError('Semantic recovery inspection failed: ' + inspected.stdout)
        if ('Rejected or not due' in inspected.stdout or 'Archived RX MeshCore peer: Newer' in inspected.stdout or 'Queued #' in inspected.stdout or 'SIMULATED adapter accepted' in inspected.stdout or older.read_bytes()!=original or newest.read_bytes()!=invalid):
            raise RuntimeError('Semantic recovery changed state or exposed malformed data: ' + inspected.stdout)
        print('semantic recovery: published read-only inspection of CRC-valid damaged peer passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('simulator', type=Path)
    check(parser.parse_args().simulator.resolve())
