"""Run complete local baseline in an isolated build directory; optional real compile.
No dependency installation, device access, publication, or web deployment.
"""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def run(args, cwd=ROOT, **kwargs):
    print('+', ' '.join(str(x) for x in args), flush=True)
    return subprocess.run([str(x) for x in args], cwd=cwd, check=True, timeout=1800, **kwargs)  # the asan build alone takes 9 minutes on two cores


# Linux CI baseline: additions welcome, removals require explicit reviewed changes.
REQUIRED_LINUX_TESTS = frozenset("""
identity_store_contract
startup_contract
clock_contract
message_times
device_check
places_and_sharing
meeting_points_and_home
maps_from_the_card
time_zones
idf_time_contract
codec_limits
messaging_contract
ui_foundation
ui_gallery_smoke
ui_screens_published
pager_tools_pages
pager_chords
sound_contract
invitation_contract
mesh_relay_contract
core_relay_contract
passing_on_devices
trace_route
show_way
private_channels
radio_trouble
one_person
kept_chats
update_from_older
long_run
idf_boot_log
qr_codes
pki_crypto
meshtastic_core
contacts_join_lora
inbox_contract
bringup_host_contract
charger_probe_host_contract
fuel_gauge_host_contract
power_monitor_host_contract
wire_power_host_contract
pager_shell_host_contract
energy_runtime_host_contract
pager_io_host_contract
quadrature_host_contract
button_debounce_host_contract
sd_settings_host_contract
workspace_host_contract
workspace_lifecycle_integration
storage_worker_integration
storage_revalidation_integration
storage_task_handoff_integration
archive_shelf_integration
archive_browser_contract
archive_task_integration
archive_seal_task_integration
network_controls_integration
ingress_provenance_integration
model_workspace_properties
sd_initialize_host_contract
native_idf_portable_contract
native_entry_stub_contract
native_entry_invalid_clock_stub_contract
native_config_negative_stub_contract
native_bus_media_host_contract
idf_spi_stub_contract
idf_raw_sd_stub_contract
idf_sd_session_stub_contract
idf_offline_sd_board_stub_contract
idf_sd_detect_stub_contract
native_idf_prepared_sd_platform_stub_contract
native_mounted_fat_stub_integration
mounted_vfs_fault_injection
mounted_directory_integration
wire_frame_contract
mt_plaintext_data_contract
mt_pki_fixture_contract
pki_replay_file_integration
fixture_vault_integration
fixture_vault_codec_contract
sealed_workspace_integration
native_sealed_workspace_stub_integration
native_nvs_checkpoint_stub_contract
native_qualified_entropy_stub_contract
native_hmac_vault_stub_integration
mc_group_fixture_contract
fixture_scheduler_integration
direct_fixture_session_integration
fixture_dispatch_outcome_integration
outgoing_id_file_integration
idf_keyboard_stub_contract
idf_pager_runtime_stub_integration
pager_panel_startup_stub_contract
idf_pager_board_stub_integration
portable_profile_stub_contract
tdeck_plus_stub_contract
stock_pager_power_stub_contract
stock_pager_entry_stub_integration
idf_pager_i2c_bus_stub_contract
idf_clock_stub_contract
idf_power_stub_contract
idf_board_review_stub_integration
regional_admission_synthetic_contract
model_inbox_properties
model_countdown_properties
model_airtime_properties
storage_record_mutation_contract
""".split())

def verify_test_inventory(data):
    tests = data["tests"]
    names = [test["name"] for test in tests]
    if not names or len(names) != len(set(names)):
        raise ValueError("Empty or duplicate CTest inventory")
    if sys.platform.startswith("linux") and not REQUIRED_LINUX_TESTS <= set(names):
        raise ValueError("Missing required CTest cases: " + str(sorted(REQUIRED_LINUX_TESTS - set(names))))
    for test in tests:
        props = {p["name"]: p["value"] for p in test.get("properties", [])}
        if props.get("DISABLED") or "SKIP_RETURN_CODE" in props or "SKIP_REGULAR_EXPRESSION" in props:
            raise ValueError("Disabled or skippable CTest case: " + test["name"])
    print(f"Verified CTest inventory: {len(names)} cases")

def binary(build, name):
    suffix = '.exe' if sys.platform == 'win32' else ''
    for candidate in (build / 'Release' / (name + suffix), build / (name + suffix)):
        if candidate.is_file():
            return candidate
    raise ValueError('Missing native executable: ' + name)


def check_wire_inspector(executable):
    for network, fixture, expected in (
        ('mc', '0945aabbccddeeff0011223344', 'Path bytes 10'),
        ('mt', '78563412efcdab9004030201bb123456aa', 'Packet ID 16909060'),
    ):
        result = run([executable, network, fixture], capture_output=True, text=True)
        if expected not in result.stdout or 'payload unverified; no TX authority' not in result.stdout:
            raise ValueError('Wire fixture inspector mismatch')
    for network, fixture in (('mc', 'ff'), ('mt', '00'), ('unknown', '0100aa'), ('mc', '0g')):
        result = subprocess.run([executable, network, fixture], capture_output=True, text=True, timeout=5)
        if result.returncode != 1 or 'Rejected:' not in result.stderr or result.stdout:
            raise ValueError('Wire fixture rejection mismatch')
    result = run([executable, 'mt-data', '0801120548656c6c6f3d04030201488001'], capture_output=True, text=True)
    if 'Text bytes 5 | Canonical Data bytes 17 | Reply ID 16909060 | Plaintext text budget 226' not in result.stdout or 'unauthenticated; no TX authority' not in result.stdout or 'Hello' in result.stdout:
        raise ValueError('Plaintext fixture inspector mismatch')
    for fixture in ('08011200', '08011201ff', '08011201411801', '08011201410801', '0801120141488000'):
        result = subprocess.run([executable, 'mt-data', fixture], capture_output=True, text=True, timeout=5)
        if result.returncode != 1 or result.stdout or 'Rejected:' not in result.stderr:
            raise ValueError('Plaintext fixture rejection mismatch')
    result = run([executable, 'mt-routing', '0805120218003504030201'], capture_output=True, text=True)
    if 'Request ID 16909060 | Reported reason 0' not in result.stdout or 'not a delivery receipt' not in result.stdout:
        raise ValueError('Routing fixture inspector mismatch')
    for fixture in ('080512003504030201', '08051202180a3504030201', '0805120218003500000000', '080512021800', '0801120141'):
        result = subprocess.run([executable, 'mt-routing', fixture], capture_output=True, text=True, timeout=5)
        if result.returncode != 1 or result.stdout or 'Rejected:' not in result.stderr:
            raise ValueError('Routing fixture rejection mismatch')
    print('Offline wire, text and routing fixture inspector passed; no RF or message publication.')


def check_simulator(executable):
    # All synthetic. Test terminal renderer as well as app behavior and state.
    commands = ('networks\nmc\ncompose mt\nto peer\ntext hello\nconfirm\nreview\nconfirm\n'
                'pump\nnetworks\nstop-fail mc\nmt\nstop-fail mc\noffline\nmt\npump\n'
                'receive mc peer synthetic-reply\ninbox\ndismiss\nframe\nnext\nselect\nframe\ndismiss\nnext\nnext\nconfirm\npower\nadvance 5000\n'
                'gauge-fail\npoll\ngauge-fail\nadvance 1000\npoll\nquit\n')
    out = run([executable], input=commands, capture_output=True, text=True).stdout
    expected = ['Queued #1 (not delivered)', 'RADIO RELEASE PENDING',
                'SIMULATED adapter accepted Meshtastic #1', 'Outcome #1: submitted; not delivered',
                'MeshCore from peer: synthetic-reply', 'Inbox actions | RAM only | Body preview', 'Mark read (local only)', 'Unread MT:0 MC:0 (RAM)', 'Inbox empty', 'Battery unknown',
                'Gauge unavailable or expired', 'Synthetic gauge: 3900 mV, -100 mA']
    if any(item not in out for item in expected) or out.count('Queued #1 (not delivered)') != 1 or \
            out.count('SIMULATED adapter accepted') != 1 or 'SIMULATED adapter accepted MeshCore' in out:
        raise ValueError('Pager simulator integration scenario failed')
    print('Pager simulator end-to-end scenario passed (synthetic data only).')
    energy = ('networks\nmt\ncompose mt\nto peer\ntext test\nreview\nconfirm\nsaver\nframe\nscreen-off\n'
              'receive mt peer screen-off-reply\ntick\nframe\nconfirm\nwake\nsaver\nframe\ninbox\nquit\n')
    out = run([executable], input=energy, capture_output=True, text=True).stdout
    expected = ['ENERGY SAVER ON | Screen on', 'ENERGY SAVER ON | Screen off',
                'SIMULATED alert request Meshtastic accepted', 'SIMULATED tone start Meshtastic accepted',
                'Runtime TX #1: submitted; not delivered', '[SCREEN OFF]', 'Screen off: wake first',
                'Energy Saver OFF | Screen on', 'Meshtastic from peer: screen-off-reply']
    if any(item not in out for item in expected) or out.count('Queued #1 (not delivered)') != 1 or out.count('SIMULATED tone start') != 1:
        raise ValueError('Pager screen-off and Energy Saver scenario failed')
    print('Screen-off/Energy Saver end-to-end scenario passed (synthetic data only).')
    countdown = ('networks\nmc\ntimer\nselect\ntick\nsaver\nscreen-off\nadvance 60000\n'
                 'receive mc peer timer-rx\ntick\ntick\ntick\nwake\nframe\nconfirm\nframe\nquit\n')
    out=run([executable],input=countdown,capture_output=True,text=True).stdout
    if (out.count('SIMULATED timer tone accepted')!=1 or 'TIMER EXPIRED' not in out or
            'SIMULATED alert request MeshCore accepted' not in out or 'ENERGY SAVER ON | Screen off' not in out or
            'Wheel: duration | Select: start' not in out):
        raise ValueError('Countdown screen-off, RX and acknowledgment scenario failed')
    print('Countdown, screen-off RX, separate tone and acknowledgment passed (synthetic only).')
    tx = ('networks\nmc\ncompose mc\nto peer\ntext first\nreview\nconfirm\n'
          'compose mc\nto peer\ntext second\nreview\nconfirm\n'
          'tx-busy mc\nscreen-off\ntick\nreceive mc peer during-deferral\n'
          'tx-uncertain mc\nstop-fail mc\ntick\ntick\nwake\ndiagnostics\nframe\n'
          'networks\nmt\nstop-fail mc\noffline\nmc\npump\nquit\n')
    out=run([executable],input=tx,capture_output=True,text=True).stdout
    expected=['Runtime TX #1: deferred; not accepted','Runtime TX #1: uncertain; not retried',
              'Last TX #1: uncertain; not retried','Check destination before sending again',
              'RADIO RELEASE PENDING','SIMULATED alert request MeshCore accepted',
              'SIMULATED adapter accepted MeshCore #2','Outcome #2: submitted; not delivered']
    if any(x not in out for x in expected) or out.count('SIMULATED adapter accepted')!=1:
        raise ValueError('TX backpressure/uncertainty scenario failed')
    print('TX deferral, uncertainty, release lock, continued RX and explicit recovery passed (synthetic only).')
    outbox=('compose mt\nto p\ntext first\nreview\nconfirm\n'
            'compose mc\nto q\ntext second\nreview\nconfirm\n'
            'outbox\nselect\nframe\nback\nnext\nselect\nconfirm\nframe\nquit\n')
    out=run([executable],input=outbox,capture_output=True,text=True).stdout
    if any(x not in out for x in ('Queued outbox | 1/2 | RAM only','Cancel review: queue only; TX may proceed',
                                  'Queued outbox | 0/1 | RAM only','Selected item gone; rotate to select')) or 'SIMULATED adapter accepted' in out:
        raise ValueError('Queue-only outbox cancellation scenario failed')
    print('Queued outbox browse, review/cancel and no-transmit scenario passed (synthetic only).')
    correction=('networks\nmt\ncompose mt\nto p\ntext may depart\nreview\nconfirm\n'
                'compose mc\nto q\ntext correct me\nreview\nconfirm\noutbox\ndismiss\nnext\n'
                'receive mt peer during-review\ntick\nframe\nselect\nnext\ndismiss\nnext\nselect\nframe\n'
                'text corrected\nreview\nframe\nquit\n')
    out=run([executable],input=correction,capture_output=True,text=True).stdout
    expected=('Return queued message to draft?', 'Runtime TX #1: submitted; not delivered',
              'Queue changed; cancel and reopen', 'Rejected or not due', 'SIMULATED alert request Meshtastic accepted',
              'Compose | MeshCore', 'correct me', 'Review before queueing | MeshCore', 'corrected')
    if any(x not in out for x in expected) or out.count('SIMULATED adapter accepted')!=1 or out.count('Queued #')!=2 or out.count('Rejected or not due')!=1:
        raise ValueError('Reviewed return-to-draft and live queue advance scenario failed')
    print('Exact queued-to-draft review, stale ID rejection, continued RX and explicit new review passed.')
    browse = ('receive mt peer first\nreceive mc peer second\ninbox\nnext\n'
              'receive mt new third\nframe\ntype C\ntype O\ntype R\ntype E\nframe\nselect\nframe\nquit\n')
    out = run([executable], input=browse, capture_output=True, text=True).stdout
    expected = ['MeshCore from peer: second', 'Matches 2/3', 'Inbox | 1/1 matches', 'Draft MeshCore to peer']
    if any(item not in out for item in expected) or 'Queued #' in out or 'SIMULATED adapter accepted' in out:
        raise ValueError('Unified inbox browsing/filter/reply scenario failed')
    print('Cross-network inbox browsing, filter and reply-to-draft scenario passed (synthetic data only).')
    scope = ('receive mt same first\nreceive mc same second\nreceive mc same third\n'
             'inbox\nnext\nconfirm\nframe\nnext\nframe\nback\nframe\nquit\n')
    out = run([executable], input=scope, capture_output=True, text=True).stdout
    if any(x not in out for x in ('Sender view | 1/2 matches','Sender view | 2/2 matches','Inbox | 2/3 matches','Sender unverified')) or 'Queued #' in out or 'SIMULATED adapter accepted' in out:
        raise ValueError('Sender scope and Back restoration scenario failed')
    archive = ('archive-on\nreceive mt same camp\nreceive mc same ridge\n'
               'history-view\ntype C\ntype O\ntype R\ntype E\nframe\nselect\nconfirm\nquit\n')
    out = run([executable], input=archive, capture_output=True, text=True).stdout
    if any(x not in out for x in ('Find: CORE','1/1 | MeshCore | RX','ridge','Rejected or not due')) or 'Queued #' in out or 'SIMULATED adapter accepted' in out:
        raise ValueError('Read-only loaded archive filter scenario failed')
    print('Sender scope and read-only loaded archive filtering scenarios passed.')
    if sys.platform.startswith('linux'):
        from backup_state import backup, directory_claim
        with tempfile.TemporaryDirectory(prefix='meshable-owned-state-') as state, tempfile.TemporaryDirectory(prefix='meshable-owned-backup-') as dest:
            args = [executable, '--state-dir', state]
            # Hold the exact same directory flock used by the simulator and backup tools.
            with directory_claim(Path(state)):
                blocked = subprocess.run([str(x) for x in args], input='quit\n', capture_output=True, text=True, timeout=10)
                if blocked.returncode != 2 or 'ownership unavailable' not in blocked.stderr:
                    raise ValueError('Concurrent simulator did not fail closed')
            with subprocess.Popen([str(x) for x in args], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True) as proc:
                try:
                    # A verified slot file is the readiness handshake; stdin stays open.
                    proc.stdin.write('settings\nsave\nframe\n'); proc.stdin.flush()
                    import time
                    deadline = time.monotonic()+10
                    while not (Path(state)/'meshable-prefs-a.bin').exists() and proc.poll() is None and time.monotonic()<deadline:
                        time.sleep(.01)
                    if not (Path(state)/'meshable-prefs-a.bin').is_file():
                        raise ValueError('Live simulator did not reach save path')
                    blocked = subprocess.run([str(x) for x in args], input='quit\n', capture_output=True, text=True, timeout=10)
                    if blocked.returncode != 2:
                        raise ValueError('Second live simulator acquired state')
                    try:
                        backup(Path(state), Path(dest))
                    except ValueError as exc:
                        if 'busy' not in str(exc): raise
                    else:
                        raise ValueError('Backup ran against live simulator')
                    if any(Path(dest).iterdir()): raise ValueError('Busy backup wrote files')
                finally:
                    proc.stdin.write('quit\n'); proc.stdin.close()
                    try: proc.wait(timeout=10)
                    except subprocess.TimeoutExpired: proc.kill(); proc.wait(); raise
                if proc.returncode != 0: raise ValueError('Owner simulator failed')
            if backup(Path(state), Path(dest)) != 1: raise ValueError('Stopped-owner backup failed')
        print('Mounted state ownership: second process and backup denied while live; stopped-owner backup passed.')
        # A live pathname swap cannot revive the old session or redirect writes.
        # Keep RX active and preserve both live preference and workspace changes.
        with tempfile.TemporaryDirectory(prefix='meshable-media-change-') as tmp:
            root = Path(tmp)/'state'; root.mkdir(); old = Path(tmp)/'old'
            args = [executable, '--state-dir', root]
            with (Path(tmp)/'stdout.log').open('w') as output, subprocess.Popen([str(x) for x in args], stdin=subprocess.PIPE, stdout=output, stderr=subprocess.PIPE, text=True) as proc:
                try:
                    proc.stdin.write('settings\nsave\nframe\n'); proc.stdin.flush()
                    import time
                    deadline = time.monotonic()+10
                    while proc.poll() is None and time.monotonic()<deadline:
                        if 'Saved and read back' in (Path(tmp)/'stdout.log').read_text(): break
                        time.sleep(.01)
                    else: raise ValueError('Media-change initial save not verified')
                    root.rename(old); root.mkdir()
                    _, err = proc.communicate('archive-on\nmc\nreceive mc peer after-media-loss\nsettings\nselect\nsave\nframe\nworkspace-save\nworkspace-status\nquit\n',timeout=10)
                    out=(Path(tmp)/'stdout.log').read_text()
                    expected = ['State directory inhibited','Storage session retired; inspect and restart','Live settings remain in RAM','Storage session retired; RAM retained; disk outcome may be uncertain','Workspace disk: unavailable','SIMULATED alert request MeshCore accepted']
                    if proc.returncode or any(x not in out for x in expected) or any(root.iterdir()): raise ValueError('Media-loss UI, RAM/RX or no-write invariant failed: '+repr([x for x in expected if x not in out]))
                finally:
                    if proc.poll() is None: proc.kill(); proc.communicate()
        print('Mounted state pathname replacement: live RX, unsaved RAM, unavailable UI and no redirected writes passed.')

    # Real host filesystem persistence across separate process lifetimes; no device.
    with tempfile.TemporaryDirectory(prefix='meshable-state-') as state:
        args = [executable, '--state-dir', state]
        commands = 'settings\nselect\nnext\nselect\nnext\nselect\nnext\nselect\nsaver\nsave\nframe\nquit\n'
        out = run(args, input=commands, capture_output=True, text=True).stdout
        if 'Saved and read back' not in out:
            raise ValueError('SD-surrogate save failed')
        out = run(args, input='settings\nframe\nquit\n', capture_output=True, text=True).stdout
        expected = ['Brightness: 100%', 'Alert volume: 80%', 'Keyboard light: OFF',
                    'Explicit mute: ON', 'ENERGY SAVER ON', 'Loaded', 'OFFLINE']
        if any(item not in out for item in expected):
            raise ValueError('SD-surrogate restart restore failed')
        out = run(args, input='settings\nsaver\nsave\nframe\nquit\n', capture_output=True, text=True).stdout
        if 'Saved and read back' not in out or len(list(Path(state).glob('meshable-prefs-*.bin'))) != 2:
            raise ValueError('SD-surrogate alternate slot failed')
        (Path(state)/'meshable-prefs-b.bin').write_bytes(b'torn record')
        out = run(args, input='settings\nframe\nquit\n', capture_output=True, text=True).stdout
        if 'Recovered an older copy; save again' not in out or 'ENERGY SAVER ON' not in out:
            raise ValueError('SD-surrogate interrupted save recovery failed')
        print('SD-surrogate separate-process save/restore and recovery passed.')
    # Same owner and real journal files: pause logical worker phases without
    # blocking on simulated I/O, receive in between, and verify on restart.
    with tempfile.TemporaryDirectory(prefix='meshable-storage-worker-') as state:
        args=[executable,'--state-dir',state];root=Path(state)
        commands=('storage-hold\nsettings\nselect\nsave\nstorage-status\nstorage-step\nselect\nstorage-step\n'
                  'save\nstorage-step\nstorage-step\narchive-on\nworkspace-save\nstorage-status\nstorage-step\n'
                  'screen-off\nreceive mc peer after-snapshot\ntick\nstorage-step\nwake\nworkspace-save\nstorage-step\nstorage-step\nquit\n')
        out=run(args,input=commands,capture_output=True,text=True).stdout
        expected=('Storage worker: captured | held','Storage completion stale; live RAM retained',
                  'Workspace snapshot saved; newer RAM edits retained','Workspace saved and read back','SIMULATED tone start MeshCore accepted')
        if any(x not in out for x in expected):raise ValueError('Storage-worker interleaving failed')
        out=run(args,input='settings\nframe\nworkspace-status\nhistory\nquit\n',capture_output=True,text=True).stdout
        if any(x not in out for x in ('Brightness: 25%','Archived RX MeshCore peer: after-snapshot','History 1')):raise ValueError('Storage-worker restart failed')
        # Both unknown schemas preserve original bytes and refuse to publish a stale valid peer.
        import zlib
        for stem in ('prefs','workspace'):
            path=root/f'meshable-{stem}-b.bin';data=bytearray(path.read_bytes());data[3]=3
            data[-4:]=zlib.crc32(data[:-4]).to_bytes(4,'little');path.write_bytes(data)
        before={p.name:p.read_bytes() for p in root.glob('meshable-*.bin')}
        out=run(args,input='settings\nframe\nworkspace-status\nworkspace\nframe\nsave\nworkspace-save\nquit\n',capture_output=True,text=True).stdout
        if any(x not in out for x in ('Unsupported settings schema; writes locked','unsupported schema; writes locked','Unsupported workspace schema; writes locked','History 0','Workspace not saved; RAM data retained')) or before!={p.name:p.read_bytes() for p in root.glob('meshable-*.bin')}:
            raise ValueError('Unknown intact schema publication/write guard failed')
        print('Storage worker interleaving/restart and unsupported intact schema guards passed.')
    # Explicit task handoff uses the same journal owner and ordinary simulator
    # controls. Commands while the executor owns media may not touch it.
    # Explicit synthetic media-loss notification may race executor acquisition.
    # No stale success may be shown; the disk may contain either owned snapshot.
    with tempfile.TemporaryDirectory(prefix='meshable-storage-loss-task-') as state:
        args=[executable,'--state-dir',state]
        commands=('archive-on\nreceive mc peer baseline\nworkspace-save\nstorage-hold\nreceive mc peer pending\n'
                  'workspace-save\nstorage-launch\nstorage-loss\nscreen-off\nreceive mc peer background\n'
                  'storage-join\nwake\nstorage-status\nworkspace-status\nquit\n')
        out=run(args,input=commands,capture_output=True,text=True).stdout
        expected=('Storage executor launched','SIMULATED storage loss','Storage executor joined','Storage worker: retired',
                  'Workspace disk: unavailable','History 3','SIMULATED alert request MeshCore accepted')
        if any(x not in out for x in expected) or out.count('Workspace saved and read back')!=1 or 'Queued #' in out:
            raise ValueError('Storage loss during handoff leaked an acknowledgment or lost RAM')
        out=run(args,input='workspace-status\nquit\n',capture_output=True,text=True).stdout
        if not ('History 1 |' in out or 'History 2 |' in out) or 'Queued #' in out:
            raise ValueError('Unexpected post-loss disk snapshot or replay')
        print('Synthetic media loss during executor handoff: no stale publication, background RX, inspected restart passed.')
    with tempfile.TemporaryDirectory(prefix='meshable-storage-task-') as state:
        args=[executable,'--state-dir',state]
        commands=('storage-hold\narchive-on\nworkspace-save\nstorage-launch\nstorage-status\n'
                  'sd-demo error\nstorage-step\nvault-status\npki-ledger-status\nscreen-off\nreceive mc peer during-executor\ntick\n'
                  'storage-join\nstorage-step\nwake\nworkspace-save\nstorage-step\nstorage-step\nquit\n')
        out=run(args,input=commands,capture_output=True,text=True).stdout
        for marker in ('Storage executor launched','executor-owned | join required','Storage executor owns media; join first',
                       'Storage executor joined','Workspace snapshot saved; newer RAM edits retained',
                       'Workspace saved and read back','SIMULATED tone start MeshCore accepted'):
            if marker not in out:raise ValueError('Storage task handoff missing '+marker)
        out=run(args,input='history\nworkspace-status\nquit\n',capture_output=True,text=True).stdout
        if 'Archived RX MeshCore peer: during-executor' not in out or 'History 1' not in out:raise ValueError('Storage task restart failed')
        # Opt-in automatic task mode uses ordinary save/reload and workspace
        # commands; an explicit join is an allowed maintenance/test barrier.
        out=run(args,input='storage-task-on\nsettings\nselect\nsave\nstorage-join\nreload\nstorage-join\narchive-off\nworkspace-save\nstorage-join\nstorage-task-off\nquit\n',capture_output=True,text=True).stdout
        if any(x not in out for x in ('Storage task mode enabled','Settings storage operation verified','Workspace saved and read back','Storage cooperative mode enabled')):raise ValueError('Automatic storage task mode failed')
        out=run(args,input='settings\nframe\nworkspace-status\nquit\n',capture_output=True,text=True).stdout
        if 'Brightness: 100%' not in out or 'Archive OFF' not in out:raise ValueError('Automatic storage task restart failed')
        out=run(args,input='storage-hold\narchive-on\nworkspace-save\nstorage-launch\nquit\n',capture_output=True,text=True).stdout
        if 'Storage executor drained on exit; completion not published' not in out:raise ValueError('Storage task shutdown drain missing')
        out=run(args,input='workspace-status\nquit\n',capture_output=True,text=True).stdout
        if 'Archive ON' not in out or 'History 1' not in out:raise ValueError('Storage task drained snapshot missing after restart')
        print('Storage task handoff, media exclusion, screen-off service and restart passed.')
    # Revalidation is read-only and does not clear RAM edits. Exercise real
    # files through the exact threaded ticket and UI selection paths.
    with tempfile.TemporaryDirectory(prefix='meshable-baseline-recheck-') as state:
        args=[executable,'--state-dir',state];root=Path(state)
        out=run(args,input='settings\nselect\nsave\narchive-on\nworkspace-save\nquit\n',capture_output=True,text=True).stdout
        if 'Settings storage operation verified' not in out or 'Workspace saved and read back' not in out:
            raise ValueError('Baseline scenario seed failed')
        before={p.name:p.read_bytes() for p in root.glob('meshable-*.bin')}
        settings=('storage-hold\nsettings\nreload\nstorage-step\nselect\nstorage-step\n'
                  'save\nstorage-step\nstorage-step\nsettings-recheck\nstorage-launch\nstorage-join\nstorage-step\nframe\n')
        work=('workspace-recheck\nstorage-step\nscreen-off\nreceive mc peer recheck-rx\ntick\nstorage-step\nwake\n'
              'workspace-save\nstorage-step\nstorage-step\nworkspace-recheck\nstorage-launch\nstorage-join\nstorage-step\nworkspace\nframe\n')
        out=run(args,input=settings+work+'quit\n',capture_output=True,text=True).stdout
        markers=('Storage completion stale; live RAM retained','Settings storage operation not applied','Baseline matched; RAM kept; save separately',
                 'Brightness: 25%','Workspace not saved; RAM data retained','RAM changes; explicit SD save required','SIMULATED tone start MeshCore accepted')
        if any(x not in out for x in markers) or before!={p.name:p.read_bytes() for p in root.glob('meshable-*.bin')}:
            raise ValueError('Read-only recheck/dirty RAM workflow failed: '+repr([x for x in markers if x not in out]))
        # Explicit saves alone persist the newer RAM snapshots.
        out=run(args,input=settings+work+'save\nstorage-step\nstorage-step\nworkspace-save\nstorage-step\nstorage-step\nquit\n',capture_output=True,text=True).stdout
        if 'Workspace saved and read back' not in out or 'Settings storage operation verified' not in out:
            raise ValueError('Explicit post-recheck save failed')
        out=run(args,input='settings\nframe\nhistory\nworkspace-status\nquit\n',capture_output=True,text=True).stdout
        if any(x not in out for x in ('Brightness: 25%','Archived RX MeshCore peer: recheck-rx','History 1')):
            raise ValueError('Post-recheck restart failed')
        before={p.name:p.read_bytes() for p in root.glob('meshable-*.bin')}
        # Actual handheld menu routes (appended option, original indices remain).
        for screen,row in (('settings','Recheck saved settings'),('workspace','Recheck saved baseline (keep RAM)')):
            out=run(args,input=screen+'\n'+'next\n'*6+'select\nframe\nquit\n',capture_output=True,text=True).stdout
            if row not in out or 'Baseline matched; RAM kept; save separately' not in out:
                raise ValueError('Baseline menu selection failed: '+screen)
        if before!={p.name:p.read_bytes() for p in root.glob('meshable-*.bin')}:
            raise ValueError('Menu recheck modified disk')
        print('Exact baseline recheck, stale load/recheck rejection, threaded and menu paths, explicit save/restart passed.')
    if sys.platform.startswith('linux'):
        # Controlled offline byte replacement in a private test directory while
        # the simulator is paused before dispatch. This is a fault scenario,
        # not an assertion that VFS defends against concurrent hostile writers.
        import time,zlib
        with tempfile.TemporaryDirectory(prefix='meshable-recheck-conflict-') as tmp:
            root=Path(tmp)/'state';root.mkdir();args=[executable,'--state-dir',root]
            run(args,input='settings\nsave\nquit\n',capture_output=True,text=True)
            path=root/'meshable-prefs-a.bin';original=path.read_bytes();changed=bytearray(original)
            changed[5]=20 if changed[5]!=20 else 40
            changed[12:16]=zlib.crc32(changed[:12]).to_bytes(4,'little')
            changed[20:24]=zlib.crc32(changed[:20]).to_bytes(4,'little')
            log=Path(tmp)/'stdout.log'
            with log.open('w') as output,subprocess.Popen([str(x) for x in args],stdin=subprocess.PIPE,stdout=output,stderr=subprocess.PIPE,text=True) as proc:
                try:
                    proc.stdin.write('storage-hold\nsettings\nreload\nframe\n');proc.stdin.flush()
                    deadline=time.monotonic()+10
                    while proc.poll() is None and time.monotonic()<deadline:
                        if 'Reload requested' in log.read_text():break
                        time.sleep(.01)
                    else:raise ValueError('Recheck conflict readiness failed')
                    path.write_bytes(changed)
                    proc.communicate('storage-step\nselect\nstorage-step\nsettings-recheck\nstorage-step\nstorage-step\nframe\nsave\nstorage-step\nstorage-step\nquit\n',timeout=10)
                    out=log.read_text()
                    if proc.returncode or any(x not in out for x in ('Storage completion stale; live RAM retained','Disk changed; writes locked; RAM kept','Brightness: 100%','Alert volume: 60%','Settings storage operation not applied')) or path.read_bytes()!=changed or len(list(root.glob('meshable-prefs-*.bin')))!=1:
                        raise ValueError('Changed same-generation disk baseline not rejected')
                finally:
                    if proc.poll() is None:proc.kill();proc.communicate()
        print('Real-file changed same-generation tentative reload refused without overwriting either RAM or disk.')

    with tempfile.TemporaryDirectory(prefix='meshable-workspace-') as state:
        args = [executable, '--state-dir', state]
        commands = ('archive-on\ncontact mt peer Field team\ncontact mc peer Other network\n'
                    'saver\nscreen-off\nreceive mc peer archived-reply\ntick\nwake\n'
                    'compose mt\nto peer\ntext queued-only\nreview\nconfirm\n'
                    'compose mc\nto peer\ntext recoverable-draft\ndraft-save\nworkspace-save\nquit\n')
        out = run(args, input=commands, capture_output=True, text=True).stdout
        if 'Workspace saved and read back' not in out or 'SIMULATED tone start MeshCore accepted' not in out:
            raise ValueError('Workspace save or screen-off sound failed')
        out = run(args, input='workspace-status\nhistory\ncontacts\ndraft-open\nconfirm\nquit\n', capture_output=True, text=True).stdout
        expected = ['OFFLINE', 'History 2', 'Contacts 2', 'Archived RX MeshCore peer: archived-reply',
                    'Archived queued (not delivered) Meshtastic peer: queued-only', 'Contact Meshtastic peer Field team',
                    'Contact MeshCore peer Other network', 'Draft MeshCore to peer', 'recoverable-draft', 'Rejected or not due']
        if any(item not in out for item in expected) or 'Queued #' in out or 'SIMULATED adapter accepted' in out or 'Inbox pending:0' not in out:
            raise ValueError('Workspace restore or no-replay invariant failed')
        out = run(args, input='archive-off\nworkspace-save\nquit\n', capture_output=True, text=True).stdout
        if 'Workspace saved and read back' not in out:
            raise ValueError('Workspace second generation failed')
        (Path(state)/'meshable-workspace-b.bin').write_bytes(b'torn workspace')
        out = run(args, input='workspace-status\nhistory\nworkspace-save\nquit\n', capture_output=True, text=True).stdout
        if 'recovered; writes locked | Archive OFF' not in out or 'Workspace not saved' not in out or 'Archived RX MeshCore peer: archived-reply' not in out:
            raise ValueError('Workspace interrupted write recovery failed')
        print('Workspace separate-process persistence, no replay, and recovery passed.')
        from backup_state import backup, restore
        with tempfile.TemporaryDirectory(prefix='meshable-backup-') as snapshot, tempfile.TemporaryDirectory(prefix='meshable-restored-') as restored:
            backup(Path(state), Path(snapshot))
            restore(Path(snapshot), Path(restored))
            out = run([executable, '--state-dir', restored], input='workspace-status\nhistory\nquit\n', capture_output=True, text=True).stdout
            if 'recovered; writes locked | Archive OFF' not in out or 'Archived RX MeshCore peer: archived-reply' not in out or 'SIMULATED adapter accepted' in out:
                raise ValueError('Restored backup application check failed')
        print('Offline backup and restore followed by application recovery passed.')

    commands = ('sd-demo corrupt\nsd-review\nsd-demo unsupported\nsd-review\nsd-demo unformatted\n'
                'sd-confirm ERASE SD\nsd-review\nscreen-off\nwake\nsd-confirm ERASE SD\n'
                'networks\nmt\nsd-review\nsd-confirm ERASE SD\noffline\nsd-review\nsd-confirm ERASE SD\nquit\n')
    out = run([executable], input=commands, capture_output=True, text=True).stdout
    if out.count('SIMULATED initialization request accepted; no card or files changed') != 1 or 'No initialization offered' not in out or 'erases ALL card data' not in out:
        raise ValueError('SD initialization confirmation scenario failed')
    print('SD initialization offer and explicit confirmation scenario passed (no media changes).')
    commands=('archive-on\nreceive mc peer archive-ui\ncontact mt peer Field team\ncontact mc peer Other network\n'
              'workspace\nselect\nframe\nback\nnext\nselect\nnext\nframe\nselect\ntext reply-draft\ndraft-save-key\ndiscard\nnext\nconfirm\n'
              'home\nnext\nnext\nnext\nnext\nnext\nnext\nnext\nselect\nframe\nquit\n')
    out=run([executable],input=commands,capture_output=True,text=True).stdout
    expected=['History | archived', 'archive-ui', 'Contacts | network-qualified', 'Other network', 'Draft MeshCore to peer', 'Workspace not saved; RAM data retained']
    if any(v not in out for v in expected) or 'SIMULATED adapter accepted' in out or 'Queued #' in out:
        raise ValueError('Native workspace screen scenario failed')
    commands=('sd-demo unsupported\nworkspace\nnext\nnext\nnext\nnext\nnext\nselect\nframe\ntype ERASE SD\nconfirm\nquit\n')
    out=run([executable],input=commands,capture_output=True,text=True).stdout
    if 'ERASES ALL CARD DATA' not in out or out.count('SIMULATED native initialization request; no media changed')!=1:
        raise ValueError('Native SD review scenario failed')
    print('Native workspace navigation and native initialization review scenarios passed.')
    with tempfile.TemporaryDirectory(prefix='meshable-contact-') as state:
        args=[executable,'--state-dir',state]
        create=('contacts-view\nselect\nselect\nnext\ntype p\nnext\ntype L\nconfirm\nframe\ncontacts\n')
        out=run(args,input=create+'quit\n',capture_output=True,text=True).stdout
        if 'Contact MeshCore p L' not in out or 'RAM changes; explicit SD save required' not in out or 'Queued #' in out:
            raise ValueError('Contact creation or explicit-save contract failed')
        out=run(args,input='contacts\nquit\n',capture_output=True,text=True).stdout
        if 'Contact MeshCore p L' in out: raise ValueError('Contact persisted without explicit save')
        out=run(args,input=create+'workspace-save\nquit\n',capture_output=True,text=True).stdout
        if 'Workspace saved and read back' not in out: raise ValueError('Contact save failed')
        out=run(args,input='contacts-view\nconfirm\nprevious\nselect\ntype X\nconfirm\nframe\ncontacts\nworkspace-save\nquit\n',capture_output=True,text=True).stdout
        if 'Contact MeshCore p LX' not in out or 'OFFLINE' not in out or 'Queued #' in out:
            raise ValueError('Contact rename or no replay contract failed')
        out=run(args,input='contacts\nquit\n',capture_output=True,text=True).stdout
        if 'Contact MeshCore p LX' not in out: raise ValueError('Contact rename not persisted')
    print('Standalone contact create/rename, explicit persistence and no-transmit scenarios passed.')
    with tempfile.TemporaryDirectory(prefix='meshable-workspace-lifecycle-') as state:
        args=[executable,'--state-dir',state]
        seed=('archive-on\nreceive mc peer old-history\ncontact mc peer Core\ncontact mt peer Tastic\n'
              'compose mc\nto peer\ntext old-draft\ndraft-save\ndiscard\nnext\nconfirm\nworkspace-save\nquit\n')
        out=run(args,input=seed,capture_output=True,text=True).stdout
        if 'Workspace saved and read back' not in out: raise ValueError('Workspace lifecycle seed failed')
        actions=('contacts-view\ndismiss\nframe\nconfirm\nselect\ndismiss\nnext\nconfirm\n'
                 'history-view\nconfirm\nselect\ntext fresh-draft\ndraft-save\nframe\nselect\n'
                 'draft-save\nnext\nconfirm\ndiscard\nnext\nconfirm\n'
                 'history-clear\nframe\nnext\nconfirm\ndraft-clear\nnext\nconfirm\nworkspace-save\nquit\n')
        out=run(args,input=actions,capture_output=True,text=True).stdout
        expected=['Remove local RAM data | Not secure erase','Cancel (safe)','Replace existing saved draft?',
                  'Cancel (keep both drafts)','Clear ALL 1 archived entries','Workspace saved and read back']
        if any(v not in out for v in expected) or 'Queued #' in out or 'SIMULATED adapter accepted' in out:
            raise ValueError('Workspace lifecycle review/no-replay scenario failed')
        out=run(args,input='contacts\nhistory\ndraft-open\nquit\n',capture_output=True,text=True).stdout
        if ('Contact Meshtastic peer Tastic' not in out or 'Contact MeshCore peer Core' in out or 'Archived RX' in out
                or 'Draft MeshCore to' in out or 'Draft Meshtastic to' in out or 'Queued #' in out or 'Inbox pending:0' not in out):
            raise ValueError('Workspace lifecycle explicit-save restart failed')
    print('Workspace lifecycle removal, draft replacement and restart/no-replay scenarios passed.')
    controls = ('networks\nselect\nframe\nselect\nselect\nnext\nconfirm\n'
                'compose mc\nto peer\ntext live-editor\ncontrol-center\nframe\nselect\nnext\nselect\n'
                'receive mt peer during-mute\ntick\nnext\nnext\nselect\nframe\nnext\nconfirm\n'
                'frame\nback\nframe\nquit\n')
    out=run([executable],input=controls,capture_output=True,text=True).stdout
    expected=['Network transition review','Cancel (safe)','Control Center | Logical controls only',
              'SIMULATED alert request Meshtastic suppressed','Draft MeshCore to peer','live-editor',
              'Network action applied (not RF proof)','ENERGY SAVER ON']
    if any(x not in out for x in expected) or 'Queued #' in out or 'SIMULATED adapter accepted' in out:
        raise ValueError('Network control overlay and editor preservation scenario failed')
    print('Network transition review, control center, mute and editor preservation scenario passed.')
    if sys.platform.startswith('linux'):
        # Checked-in public fixtures, never real keys or private captured packets.
        fixtures = dict(re.findall(r'inline constexpr char (\w+)\[\]="([0-9a-f]+)";',
                                   (ROOT/'firmware/tests/mt_pki_vectors.hpp').read_text()))
        def inject(name):
            return 'pki-fixture '+fixtures[name]+'\n'
        damaged = fixtures['message'][:-1]+('0' if fixtures['message'][-1]!='0' else '1')
        commands = ('pki-fixture '+fixtures['message']+'\nnetworks\nmt\narchive-on\nsaver\nscreen-off\n'
                    'pki-fixture '+damaged+'\n'+inject('message')+inject('routing')+'tick\n'
                    +inject('message')+'tick\n'+inject('routing')+'tick\nwake\ninbox\nhistory\n'
                    +inject('max_ui')+'networks\nmc\nnetworks\nmt\n'+inject('max_ui')+'tick\n'
                    'receive mt PKI-test:55667788 spoof\nquit\n')
        out=run([executable],input=commands,capture_output=True,text=True).stdout
        expected=['PKI fixture: authentication failed','PKI fixture: verified test text',
                  'PKI fixture: fixture replay','PKI fixture: verified test routing (not delivery)',
                  'Request 16909060 | reason 0 | no delivery update',
                  'Meshtastic from PKI-test:55667788: fixture verified',
                  'Archived RX Meshtastic PKI-test:55667788: fixture verified',
                  'ENERGY SAVER ON | Screen off']
        if (any(v not in out for v in expected) or out.count('PKI fixture: verified test text')!=2
                or out.count('PKI fixture: fixture replay')!=2
                or out.count('PKI fixture blocked:')!=2 or out.count('SIMULATED tone start Meshtastic accepted')!=1
                or 'SIMULATED adapter accepted' in out or 'Queued #' in out or 'spoof' in out
                or 'Inbox pending:2' in out or 'Archived RX Meshtastic PKI-test:55667788: B' in out):
            raise ValueError('Public PKI fixture ingress, replay and lifecycle scenario failed')
        print('Public PKI fixture ingress, screen-off runtime, archive, alert, replay, and switch discard passed; no TX.')
        with tempfile.TemporaryDirectory(prefix='meshable-replay-') as td:
            root=Path(td); state=root/'state'; state.mkdir(); copy=root/'backup'; copy.mkdir(); restored=root/'restored'; restored.mkdir()
            leaf=state/'meshable-pki-replay.bin'
            args=[executable,'--state-dir',state]
            def session(commands, path=args):
                return run(path,input=commands+'quit\n',capture_output=True,text=True).stdout
            out=session('networks\nmt\n'+inject('message')+'tick\n')
            if 'fixture replay storage blocked' not in out or leaf.exists():
                raise ValueError('Missing public fixture ledger must not auto-create')
            out=session('pki-provider\npki-ledger-status\npki-ledger-init INITIALIZE PUBLIC FIXTURE\nnetworks\nmt\n'+inject('message')+'tick\n'+inject('routing')+'tick\n')
            if 'persistent fixture ledger ready' not in out or 'PKI fixture: verified test text' not in out or 'PKI fixture: verified test routing (not delivery)' not in out or leaf.stat().st_size!=80 or 'production disabled' not in out:
                raise ValueError('Explicit persistent fixture initialization/commit failed')
            before=leaf.read_bytes()
            # Independent SHA-256 and little-endian packet ID oracle.
            import hashlib
            if before[:8]!=b'MPKIRP01': raise ValueError('Replay format marker mismatch')
            for pos,name in ((8,'message'),(44,'routing')):
                if before[pos:pos+4]!=bytes.fromhex(fixtures[name])[8:12] or hashlib.sha256(before[:pos+4]).digest()!=before[pos+4:pos+36]:
                    raise ValueError('Replay record independent digest/ID mismatch')
            out=session('pki-ledger-init INITIALIZE PUBLIC FIXTURE\nnetworks\nmt\n'+inject('message')+inject('routing')+'tick\n')
            if out.count('PKI fixture: fixture replay')!=2 or leaf.read_bytes()!=before or 'SIMULATED tone start' in out:
                raise ValueError('Persistent replay after process restart failed')
            from backup_state import backup,restore
            backup(state,copy);restore(copy,restored)
            out=session('networks\nmt\n'+inject('message')+'tick\n',[executable,'--state-dir',restored])
            if 'PKI fixture: fixture replay' not in out: raise ValueError('Backup lost public fixture replay state')
            # Commit precedes staging: process exits without tick, ID remains spent.
            out=session('networks\nmt\n'+inject('max_ui'))
            if 'PKI fixture: verified test text' not in out or 'SIMULATED tone start' in out or leaf.stat().st_size!=116:
                raise ValueError('Pre-publication commit ordering failed')
            before=leaf.read_bytes()
            out=session('networks\nmt\n'+inject('max_ui')+'tick\n')
            if 'PKI fixture: fixture replay' not in out or 'SIMULATED tone start' in out:
                raise ValueError('Consumed but unpublished fixture replayed')
            leaf.write_bytes(before+b'x')
            out=session('pki-ledger-init INITIALIZE PUBLIC FIXTURE\nnetworks\nmt\n'+inject('max_ui')+'tick\n')
            if 'fixture replay storage blocked' not in out or leaf.read_bytes()!=before+b'x': raise ValueError('Torn ledger must not reset or publish')
        print('Persistent public fixture ledger: explicit setup, restart, backup/restore, and torn-state rejection passed.')
        with tempfile.TemporaryDirectory(prefix='meshable-vault-') as td:
            root=Path(td); state=root/'state';state.mkdir();snapshot=root/'backup';snapshot.mkdir();restored=root/'restored';restored.mkdir()
            a=state/'meshable-vault-a.bin';b=state/'meshable-vault-b.bin'
            def vault_session(commands,where=state):
                return run([executable,'--state-dir',where],input=commands+'quit\n',capture_output=True,text=True).stdout
            out=vault_session('vault-open PUBLIC FIXTURE\nvault-edit mt 10\nvault-save\nvault-status\n')
            if a.exists() or b.exists() or 'Public vault: locked' not in out:raise ValueError('Missing vault implicitly created')
            out=vault_session('vault-init INITIALIZE PUBLIC VAULT\nvault-open WRONG\nvault-open PUBLIC FIXTURE\nvault-edit mt 11\nvault-edit mc 22\nvault-lock\nvault-status\nvault-save\nvault-lock\nvault-status\n')
            if 'generation 1 | MT fixture 11 | MC fixture 22 | unsaved' not in out or 'Public vault: locked' not in out or not a.exists() or not b.exists() or a.stat().st_size!=140 or b.stat().st_size!=140:raise ValueError('Explicit public vault lifecycle failed')
            before=(a.read_bytes(),b.read_bytes())
            out=vault_session('vault-open PUBLIC FIXTURE\nvault-status\nvault-edit mt 99\nvault-lock DISCARD PUBLIC EDITS\nvault-open PUBLIC FIXTURE\nvault-status\nvault-edit mc 99\nscreen-off\nwake\nvault-status\nvault-open PUBLIC FIXTURE\nnetworks\nmt\nvault-edit mt 33\nvault-save\nvault-status\n')
            if out.count('generation 2 | MT fixture 11 | MC fixture 22 | saved')!=2 or 'Public vault edits discarded on automatic lock' not in out or 'Public vault maintenance requires awake offline' not in out or out.count('Public vault automatically locked')!=2 or (a.read_bytes(),b.read_bytes())!=before or 'Queued #' in out or 'SIMULATED adapter accepted' in out:raise ValueError('Vault restart, discard, sleep or network isolation failed')
            backup(state,snapshot);restore(snapshot,restored)
            out=vault_session('vault-open PUBLIC FIXTURE\nvault-status\nvault-edit mt 44\nvault-save\nvault-status\n',restored)
            if 'generation 2 | MT fixture 11 | MC fixture 22 | saved' not in out or 'generation 3 | MT fixture 44 | MC fixture 22 | saved' not in out:raise ValueError('Vault backup/restore/save failed')
            b.write_bytes(before[1][:-1]);out=vault_session('vault-init INITIALIZE PUBLIC VAULT\nvault-open PUBLIC FIXTURE\nvault-status\nvault-edit mt 77\nvault-save\n')
            if 'Public vault: blocked' not in out or a.read_bytes()!=before[0] or b.read_bytes()!=before[1][:-1]:raise ValueError('Corrupt vault auto-repair or write')
        print('Public encrypted vault: explicit setup, staged edits, restart, lock, network/sleep gating, backup/restore and torn record rejection passed.')
        group = re.search(r'mc_group_vector\[\]="([0-9a-f]+)"', (ROOT/'firmware/tests/mc_group_vector.hpp').read_text()).group(1)
        invalid = group[:4]+('00' if group[4:6]!='00' else '01')+group[6:]
        commands = ('mc-group-fixture '+group+'\nnetworks\nmc\narchive-on\nsaver\nscreen-off\n'
                    'mc-group-fixture '+invalid+'\nmc-group-fixture '+group+'\ntick\nmc-group-fixture '+group+'\ntick\nwake\ninbox\nhistory\n'
                    'mc-group-schedule 100 3 Local: hello\nscreen-off\ntick\nadvance 100\ntick\nwake\n'
                    'mc-group-schedule 100 4 Stale: forbidden\nnetworks\nmt\nnetworks\nmc\nadvance 100\ntick\n'
                    'mc-group-schedule 0 5 Expired: forbidden\nadvance 5000\ntick\n'
                    'mc-group-schedule 100 6 Cancel: forbidden\nmc-group-cancel\nadvance 100\ntick\n'
                    'receive mc public-mc-fixture spoof\nhistory\nmc-group-status\nquit\n')
        out=run([executable],input=commands,capture_output=True,text=True).stdout
        expected=['MC group fixture blocked:', 'MC group fixture: wrong public channel',
                  'MC group fixture: group fixture replay', 'Archived RX MeshCore public-mc-fixture (unverified): Fixture: hello',
                  'Archived RX MeshCore public-mc-fixture (unverified): Local: hello', 'Public MC local loopback admitted #1 | 37 bytes; no RF',
                  'Public MC local loopback canceled on network transition', 'Public MC local loopback canceled or rejected',
                  'volatile | accepted 2/64 | local schedule empty']
        if (any(x not in out for x in expected) or out.count('accepted public group (sender unverified)')!=2 or
            out.count('SIMULATED tone start MeshCore accepted')!=2 or 'SIMULATED adapter accepted' in out or
            'Queued #' in out or 'forbidden' in out or 'spoof' in out):
            raise ValueError('MeshCore public group receive/scheduled loopback lifecycle failed')
        print('Public MeshCore group: active-network receive, replay, screen-off timed local loopback, archive, expiry and transition cancellation passed; no RF.')
        # Actual public outgoing encoder, exact-frame synthetic admission and
        # accepted legacy routing correlation; never touch the application outbox.
        direct_vectors = dict(re.findall(r'char (\w+)\[\]="([0-9a-f]+)"', (ROOT/'firmware/tests/mt_direct_vectors.hpp').read_text()))
        def direct_rx(key): return 'pki-fixture '+direct_vectors[key]+'\n'
        commands=('mt-direct-schedule 0 16909060 X\nnetworks\nmt\narchive-on\n'
                  'mt-direct-schedule 100 16909060 X\n'+direct_rx('early')+'tick\n'
                  'screen-off\nadvance 100\ntick\n'+direct_rx('wrong')+direct_rx('match')+direct_rx('match')+
                  'wake\nmt-direct-status\nmt-direct-schedule 0 16909060 X\n'
                  'advance 2000\nmt-direct-schedule 100 16909061 X\nnetworks\nmc\nnetworks\nmt\nadvance 100\ntick\nmt-direct-status\n'
                  'mt-direct-schedule 0 16909062 X\ntick\nadvance 5000\n'+direct_rx('late')+'mt-direct-status\n'
                  'mt-direct-schedule 100 16909063 X\nmt-direct-cancel\nadvance 100\ntick\nmt-direct-status\nhistory\noutbox\nquit\n')
        out=run([executable],input=commands,capture_output=True,text=True).stdout
        expected=('Public MT encoded fixture: '+direct_vectors['text_1'], 'MT direct fixture: matched fixture routing (not delivery) | request 16909060 | reason 3',
                  'MT direct fixture: canceled | request 16909061', 'MT direct fixture: expired | request 16909062',
                  'MT direct fixture: canceled | request 16909063','PKI fixture: fixture replay')
        if any(x not in out for x in expected) or out.count('Matched public MT fixture routing; no delivery update')!=1 or out.count('Public MT direct fixture admitted | request')!=2 or any(x in out for x in ('SIMULATED adapter accepted','Queued #','SIMULATED tone start','Archived RX')):
            raise ValueError('Public MT outgoing/correlation lifecycle failed: '+repr([x for x in expected if x not in out]))
        # Switching protocols does not reset the shared synthetic charge or
        # overlap guard. A rejected attempt is consumed, never retried.
        commands=('networks\nmt\narchive-on\nmt-direct-schedule 0 1 X\ntick\nnetworks\nmc\n'
                  'mc-group-schedule 0 90 Denied: overlap\ntick\nadvance 1000\ntick\n'
                  'mc-group-schedule 0 91 Allowed: later\ntick\nnetworks\nmt\n'
                  'mt-direct-schedule 0 2 X\ntick\nmt-direct-status\nadvance 1000\nmt-direct-schedule 0 3 X\ntick\nhistory\nquit\n')
        out=run([executable],input=commands,capture_output=True,text=True).stdout
        if out.count('Public MT direct fixture admitted | request')!=2 or out.count('Public MC local loopback admitted #')!=1 or 'MT direct fixture: rejected | request 2' not in out or 'Denied: overlap' in out or 'Allowed: later' not in out:
            raise ValueError('Shared cross-network modeled charge or one-shot guard failed')
        with tempfile.TemporaryDirectory(prefix='meshable-direct-') as state:
            args=[executable,'--state-dir',state]
            init='pki-ledger-init INITIALIZE PUBLIC FIXTURE\nmt-direct-id-init INITIALIZE PUBLIC OUTGOING\nnetworks\nmt\nmt-direct-schedule 0 16909060 X\ntick\n'
            first=run(args,input=init+direct_rx('match')+'mt-direct-status\nquit\n',capture_output=True,text=True).stdout
            ledger=Path(state)/'meshable-pki-replay.bin'; before=ledger.read_bytes()
            second=run(args,input='networks\nmt\nmt-direct-status\n'+direct_rx('match')+'mt-direct-status\nquit\n',capture_output=True,text=True).stdout
            if ('matched fixture routing (not delivery)' not in first or 'PKI fixture: fixture replay' not in second or second.count('MT direct fixture: idle | request 0')!=2 or 'Matched public MT fixture routing' in second or ledger.read_bytes()!=before):
                raise ValueError('Public routing replay/restart isolation failed')
        # Local sink failure consumes the admission attempt and ID without
        # starting a response expectation. Uncertainty inhibits both networks.
        commands=('networks\nmt\nfixture-sink-reject\nmt-direct-schedule 0 16909060 X\ntick\nmt-direct-status\n'+direct_rx('match')+
                  'mt-direct-status\nnetworks\nmc\nmc-group-schedule 0 81 Denied: overlap\ntick\nadvance 1000\n'
                  'fixture-sink-uncertain\nmc-group-schedule 0 82 Uncertain: no publish\ntick\n'
                  'advance 2000\nnetworks\nmt\nmt-direct-schedule 0 16909061 X\ntick\nhistory\noutbox\nquit\n')
        out=run([executable],input=commands,capture_output=True,text=True).stdout
        if (out.count('MT direct fixture: local sink rejected | request 16909060')!=2 or
            'PKI fixture: verified test routing (not delivery)' not in out or 'Public MC local sink uncertain (dispatcher inhibited)' not in out or
            'Matched public MT fixture routing' in out or 'Public MT encoded fixture:' in out or 'Public MC local loopback admitted #' in out or
            'SIMULATED tone start' in out or 'Denied: overlap' in out or 'Uncertain: no publish' in out or 'Queued #' in out):
            raise ValueError('Local sink rejection/uncertainty or response isolation failed')
        # A genuine group duplicate is a local sink rejection, not successful
        # admission publication; no second RX alert or archive entry.
        commands=('networks\nmc\narchive-on\nmc-group-schedule 0 83 Duplicate: body\ntick\nadvance 1000\n'
                  'mc-group-schedule 0 83 Duplicate: body\ntick\nhistory\nquit\n')
        out=run([executable],input=commands,capture_output=True,text=True).stdout
        if (out.count('Public MC local loopback admitted #')!=1 or 'Public MC local sink rejected' not in out or
            'MC group fixture: group fixture replay' not in out or out.count('SIMULATED tone start MeshCore accepted')!=1 or
            out.count('Archived RX MeshCore public-mc-fixture (unverified): Duplicate: body')!=1):
            raise ValueError('Group replay sink refusal was reported as successful dispatch')
        print('Checked local fixture sinks: retained charge, rejected and uncertain outcomes, no false match or second group publication passed.')
        # Outgoing ID reservations persist independently of incoming replay, but
        # never restore a queued frame or response expectation.
        with tempfile.TemporaryDirectory(prefix='meshable-outid-') as state, tempfile.TemporaryDirectory(prefix='meshable-outid-backup-') as snapshot, tempfile.TemporaryDirectory(prefix='meshable-outid-restored-') as restored:
            import hashlib
            from backup_state import backup, restore
            args=[executable,'--state-dir',state]; leaf=Path(state)/'meshable-pki-outgoing.bin'
            def run_ids(commands):
                return run(args,input=commands+'quit\n',capture_output=True,text=True).stdout
            def expected(*ids):
                data=b'MPKITX01'
                for id in ids:
                    data+=id.to_bytes(4,'little');data+=hashlib.sha256(data).digest()
                return data
            out=run_ids('networks\nmt\nmt-direct-next 0 public\ntick\nmt-direct-id-status\n')
            if leaf.exists() or 'Public MT direct fixture admitted | request' in out or 'uninitialized' not in out:
                raise ValueError('Missing outbound ledger must never fall back to volatile IDs')
            out=run_ids('mt-direct-id-init INITIALIZE PUBLIC OUTGOING\nnetworks\nmt\nmt-direct-schedule 100 10 public\nmt-direct-cancel\nmt-direct-next 0 public\nmt-direct-id-status\n')
            if leaf.read_bytes()!=expected(10,11) or 'highest 11 | reserved 2/64 | next 12' not in out or 'Public MT direct fixture admitted | request' in out:
                raise ValueError('Outgoing reservation must commit before dispatch and survive cancel/exit')
            out=run_ids('networks\nmt\nmt-direct-status\ntick\nmt-direct-schedule 0 11 public\nmt-direct-next 0 public\ntick\nmt-direct-id-status\n')
            if leaf.read_bytes()!=expected(10,11,12) or 'MT direct fixture: idle | request 0' not in out or out.count('Public MT direct fixture admitted | request')!=1 or 'admitted | request 12 |' not in out:
                raise ValueError('Outgoing restart must reject reused IDs and not restore pending work')
            if backup(Path(state),Path(snapshot))!=1 or restore(Path(snapshot),Path(restored))!=1 or (Path(restored)/leaf.name).read_bytes()!=leaf.read_bytes():
                raise ValueError('Outgoing ledger exact backup/restore failed')
            out=run([executable,'--state-dir',restored],input='networks\nmt\nmt-direct-next 0 public\ntick\nquit\n',capture_output=True,text=True).stdout
            if 'admitted | request 13 |' not in out or (Path(restored)/leaf.name).read_bytes()!=expected(10,11,12,13):
                raise ValueError('Restored outgoing ledger did not retain high-water mark')
            leaf.write_bytes(expected(10,11,12)+b'X');before=leaf.read_bytes()
            out=run_ids('mt-direct-id-init INITIALIZE PUBLIC OUTGOING\nnetworks\nmt\nmt-direct-next 0 public\ntick\nmt-direct-id-status\n')
            if 'persistent outgoing fixture IDs blocked' not in out or 'Public MT direct fixture admitted | request' in out or leaf.read_bytes()!=before:
                raise ValueError('Torn outgoing ledger must block without repair or emission')
        # Persistent rejection and uncertainty consume the exact outgoing
        # reservation and accepted incoming response independently. Restart
        # retains IDs, but neither an expectation nor a session fault is restored.
        with tempfile.TemporaryDirectory(prefix='meshable-sink-custody-') as state:
            args=[executable,'--state-dir',state]; leaf=Path(state)/'meshable-pki-outgoing.bin'; rx=Path(state)/'meshable-pki-replay.bin'
            commands=('pki-ledger-init INITIALIZE PUBLIC FIXTURE\nmt-direct-id-init INITIALIZE PUBLIC OUTGOING\nnetworks\nmt\n'
                      'fixture-sink-reject\nmt-direct-schedule 0 16909060 X\ntick\n'+direct_rx('match')+
                      'mt-direct-status\nadvance 1000\nfixture-sink-uncertain\nmt-direct-next 0 X\ntick\nmt-direct-status\n'
                      'advance 1000\nnetworks\nmc\nmc-group-schedule 0 84 Denied: uncertain\ntick\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            expected_rx=b'MPKIRP01'+bytes.fromhex(direct_vectors['match'])[8:12];expected_rx+=hashlib.sha256(expected_rx).digest()
            if (leaf.read_bytes()!=expected(16909060,16909061) or rx.read_bytes()!=expected_rx or
                'MT direct fixture: local sink rejected | request 16909060' not in out or
                'MT direct fixture: local sink uncertain (dispatcher inhibited) | request 16909061' not in out or
                'Matched public MT fixture routing' in out or 'Public MT encoded fixture:' in out or 'Public MC local loopback admitted #' in out):
                raise ValueError('Persistent sink failure did not retain exact reservations and inbound replay')
            out=run(args,input='networks\nmt\nmt-direct-status\n'+direct_rx('match')+'mt-direct-next 0 X\ntick\nquit\n',capture_output=True,text=True).stdout
            if (leaf.read_bytes()!=expected(16909060,16909061,16909062) or rx.read_bytes()!=expected_rx or
                'MT direct fixture: idle | request 0' not in out or 'PKI fixture: fixture replay' not in out or
                'Public MT direct fixture admitted | request 16909062' not in out or 'Matched public MT fixture routing' in out):
                raise ValueError('Restart after local sink uncertainty restored work or reused a spent ID')
        with tempfile.TemporaryDirectory(prefix='meshable-outid-exclusion-') as state:
            args=[executable,'--state-dir',state]; leaf=Path(state)/'meshable-pki-outgoing.bin'
            commands=('mt-direct-id-init INITIALIZE PUBLIC OUTGOING\nstorage-hold\nsettings\nsave\nstorage-launch\n'
                      'networks\nmt\nmt-direct-next 0 blocked\nmt-direct-id-status\n'
                      'storage-join\nstorage-step\nmt-direct-id-status\nmt-direct-next 0 allowed\ntick\n'
                      'mt-direct-cancel\nsd-demo error\nmt-direct-next 0 blocked\ntick\nmt-direct-id-status\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            if (out.count('Storage executor owns media; join first')!=2 or 'highest 0 | reserved 0/64 | next 1' not in out or
                    out.count('Public MT direct fixture admitted | request')!=1 or 'admitted | request 1 |' not in out or
                    'persistent outgoing fixture IDs blocked' not in out or leaf.read_bytes()!=expected(1)):
                raise ValueError('Outgoing ledger owner exclusion/media invalidation failed')
        print('Public MT outgoing reservations: explicit init, independent Python digest, cancel/exit/restart, exact backup/restore and torn rejection passed.')
        print('Public MT direct outgoing, exact admitted bytes, early/wrong/duplicate/late routing, lifecycle cancellation and persistent receive replay passed; no RF or delivery.')
        # Both protocol sources share typed provenance through the real mounted
        # workspace, across process restart and exact backup/restore. Legacy
        # ordinary-only records keep v1; typed records require v2.
        with tempfile.TemporaryDirectory(prefix='meshable-origin-') as state, tempfile.TemporaryDirectory(prefix='meshable-origin-backup-') as snapshot, tempfile.TemporaryDirectory(prefix='meshable-origin-restored-') as restored:
            args=[executable,'--state-dir',state]
            seed='archive-on\nreceive mc peer ordinary\nworkspace-save\nquit\n'
            out=run(args,input=seed,capture_output=True,text=True).stdout
            a=Path(state)/'meshable-workspace-a.bin';b=Path(state)/'meshable-workspace-b.bin'
            if 'Workspace saved and read back' not in out or a.read_bytes()[3]!=1:raise ValueError('Ordinary-only archive must remain v1')
            commands=('pki-ledger-init INITIALIZE PUBLIC FIXTURE\nnetworks\nmt\n'+inject('message')+'tick\nnetworks\nmc\nmc-group-fixture '+group+'\ntick\ninbox\nframe\nselect\nnext\nframe\nselect\nframe\nworkspace-save\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            if any(x not in out for x in ('Public PKI test','No reply','Workspace saved and read back')) or b.read_bytes()[3]!=2 or 'Queued #' in out:raise ValueError('Typed archive save or live reply isolation failed')
            backup(Path(state),Path(snapshot));restore(Path(snapshot),Path(restored))
            commands='history\nhistory-view\nnext\nframe\nselect\nnext\nframe\nselect\nframe\nquit\n'
            for dest in (state,restored):
                out=run([executable,'--state-dir',dest],input=commands,capture_output=True,text=True).stdout
                if any(x not in out for x in ('Archive origin: Public PKI test; no trust | no reply','Archive origin: Public group; sender unverified | no reply','Public PKI test','Public group','No reply','Inbox pending:0')) or 'Draft ' in out or 'Queued #' in out or 'SIMULATED tone start' in out:raise ValueError('Typed archive restart/backup isolation failed')
            if (Path(restored)/b.name).read_bytes()!=b.read_bytes():raise ValueError('Typed archive backup changed record bytes')
            # Offline archive shelf extends retention beyond the 16-entry live window.
            # It copies only history, never contacts/drafts or TX intent. Verify
            # the exact MSA envelope independently and clear only via old review.
            leaf=Path(state)/'meshable-archive-0.bin'
            commands=('contact mt peer not-in-export\narchive-seal WRONG\narchive-find all 1\n'
                      'networks\nmt\narchive-seal SEAL HISTORY\noffline\n'
                      'storage-hold\nworkspace-save\narchive-seal SEAL HISTORY\nstorage-run\n'
                      'archive-seal SEAL HISTORY\narchive-seal SEAL HISTORY\n'
                      'archive-find mt 1 VERIFIED\narchive-find mc 1\nworkspace-status\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            expected=('Archive shelf: empty shelf','Archive shelf requires awake offline idle mounted owner',
                      'Archive seal: verified','Archive seal: duplicate snapshot','Segments 1/8 | Entries 3 | Matches 1 | Page 1',
                      'Shelf 1:2 Meshtastic Public PKI test; no trust | PKI-test:55667788: fixture verified',
                      'Shelf 1:3 MeshCore Public group; sender unverified | public-mc-fixture (unverified): Fixture: hello',
                      'History 3 | Contacts 1')
            if any(x not in out for x in expected) or out.count('Archive seal: verified')!=1 or out.count('Archive shelf requires awake offline idle mounted owner')!=2 or 'SIMULATED adapter accepted' in out:
                raise ValueError('Archive seal, ownership exclusion, duplicate and typed search scenario failed')
            import zlib
            data=leaf.read_bytes()
            if len(data)!=5087 or data[:8]!=b'MSA\x02\x00\x03\x00\x00' or int.from_bytes(data[8:12],'little')!=1 or zlib.crc32(data[:-4])!=int.from_bytes(data[-4:],'little') or b'not-in-export' in data:
                raise ValueError('Archive independent format oracle failed')
            out=run(args,input='history-clear\nconfirm\nworkspace-status\nhistory-clear\nnext\nconfirm\nworkspace-save\narchive-find all 1\nworkspace-status\nquit\n',capture_output=True,text=True).stdout
            if any(x not in out for x in ('History 3 | Contacts 1','History 0 | Contacts 1','Workspace saved and read back','Segments 1/8 | Entries 3 | Matches 3 | Page 1')) or leaf.read_bytes()!=data:
                raise ValueError('Cancel-first clear and independent archive retention failed')
            with tempfile.TemporaryDirectory(prefix='meshable-shelf-backup-') as copy, tempfile.TemporaryDirectory(prefix='meshable-shelf-restored-') as recovered:
                backup(Path(state),Path(copy));restore(Path(copy),Path(recovered))
                for dest in (state,recovered):
                    out=run([executable,'--state-dir',dest],input='workspace-status\narchive-find all 1\narchive-find all 2\narchive-find all 17\nquit\n',capture_output=True,text=True).stdout
                    if any(x not in out for x in ('History 0 | Contacts 1','Segments 1/8 | Entries 3 | Matches 3 | Page 1','Segments 1/8 | Entries 3 | Matches 3 | Page 2','Archive shelf: invalid query','Public PKI test; no trust','Public group; sender unverified')) or 'Queued #' in out or 'SIMULATED tone start' in out or (Path(dest)/leaf.name).read_bytes()!=data:
                        raise ValueError('Archive restart and backup search/no replay failed')
            # Open via the actual workspace menu (eight items only when mounted),
            # then browse without disk I/O. Close on sleep/network/media change.
            commands=('workspace\nframe\n'+'next\n'*7+'select\nframe\nnext\nframe\nconfirm\nframe\n'
                      'type v\nframe\nback\nframe\nback\nframe\n'
                      'archive-browse\nselect\nframe\ndismiss\nframe\nscreen-off\nframe\nwake\nframe\n'
                      'archive-browse\nnetworks\nmt\narchive-browse\noffline\narchive-browse\nframe\n'
                      'sd-demo absent\nframe\nworkspace-status\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            expected=('Browse disk shelf (public test)','Archive snapshot: verified','Disk shelf snapshot | read-only, public test',
                      'All | 1/3 matches | 3 entries','All | 2/3 matches | 3 entries','Exact scope | 1/1 matches | 3 entries',
                      'Find: v','Public PKI test; no trust','Meshtastic | 1/1 matches | 3 entries',
                      'No reply or delete','[SCREEN OFF]','Archive shelf requires awake offline idle mounted owner','History 0 | Contacts 1')
            if any(x not in out for x in expected) or out.count('Archive snapshot: verified')!=4 or 'Draft Meshtastic to' in out or 'SIMULATED adapter accepted' in out or leaf.read_bytes()!=data:
                raise ValueError('Archive snapshot menu/filter/scope/lifecycle isolation failed: '+repr([x for x in expected if x not in out]))
            # Held capture is the same mailbox as settings/workspace, not a
            # second executor. Explicit join then publish; away/back, sleep,
            # and media-client exclusion must not expose a stale browser.
            commands=('workspace\nstorage-hold\narchive-browse\nframe\nstorage-launch\n'
                      'archive-find all 1\narchive-seal SEAL HISTORY\n'
                      'home\nworkspace\nstorage-join\nstorage-step\nframe\n'
                      'archive-browse\nstorage-launch\nstorage-join\nstorage-step\nframe\nback\n'
                      'archive-browse\nstorage-launch\nscreen-off\ntick\nstorage-join\nstorage-step\nwake\nframe\n'
                      'storage-run\nstorage-task-on\narchive-browse\nstorage-join\nframe\nback\nstorage-task-off\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            expected=('Disk shelf capture pending; navigate to cancel','Archive snapshot: stale; discarded',
                      'Archive snapshot: verified','Storage executor owns media; join first',
                      'Storage task mode enabled','Disk shelf snapshot | read-only, public test')
            if (any(x not in out for x in expected) or out.count('Archive snapshot: verified')!=2 or
                    out.count('Archive snapshot: stale; discarded')!=2 or
                    out.count('Storage executor owns media; join first')!=2 or leaf.read_bytes()!=data or
                    'SIMULATED adapter accepted' in out):
                raise ValueError('Threaded archive capture/revocation/exclusion scenario failed: '+repr([x for x in expected if x not in out]))
            out=run(args,input='storage-hold\narchive-browse\nstorage-launch\nquit\n',capture_output=True,text=True).stdout
            if 'Storage executor drained on exit; completion not published' not in out or 'Archive snapshot: verified' in out or leaf.read_bytes()!=data:
                raise ValueError('Archive capture exit drain published a result or changed disk')
            leaf.write_bytes(data[:-1])
            out=run(args,input='archive-find all 1\narchive-browse\nframe\narchive-seal SEAL HISTORY\nquit\n',capture_output=True,text=True).stdout
            if 'Archive shelf: invalid shelf' not in out or 'Archive snapshot: invalid shelf' not in out or 'Disk shelf snapshot | read-only' in out or 'Shelf 1:' in out or leaf.read_bytes()!=data[:-1]:
                raise ValueError('Torn archive must not expose partial results or repair')
        # Sealing follows the same mailbox as browsing and journals. Review is
        # cancel-first; after authorization, an immutable copy may commit even
        # when screen/navigation changes. No implicit live workspace save.
        with tempfile.TemporaryDirectory(prefix='meshable-seal-task-') as state:
            args=[executable,'--state-dir',state]
            root=Path(state);first=root/'meshable-archive-0.bin';second=root/'meshable-archive-1.bin'
            out=run(args,input=('archive-on\nreceive mc peer original\ncontact mc contact never-export\nworkspace\n'+'next\n'*7+
                'confirm\nframe\nconfirm\nselect\nconfirm\nframe\nnext\nconfirm\nframe\narchive-find all 1\nworkspace-status\nquit\n'),capture_output=True,text=True).stdout
            expected=('Seal history | plaintext diagnostic export','Cancel (safe)','Last seal: verified','Archive seal: verified','History 1 | Contacts 1','Shelf 1:1 MeshCore')
            if any(x not in out for x in expected) or out.count('Archive seal: verified')!=1 or not first.is_file() or b'never-export' in first.read_bytes() or b'original' not in first.read_bytes() or (root/'meshable-workspace-a.bin').exists():
                raise ValueError('Reviewed archive seal/unchanged RAM workflow failed: '+repr([x for x in expected if x not in out]))
            old=first.read_bytes()
            commands=('archive-on\nreceive mc peer captured\nstorage-hold\narchive-seal SEAL HISTORY\nreceive mc peer changed-before-dispatch\nstorage-step\nstorage-step\n'
                      'archive-seal SEAL HISTORY\nstorage-launch\narchive-find all 1\nreceive mc peer changed-after-launch\nscreen-off\ntick\nstorage-join\nstorage-step\nwake\n'
                      'archive-find all 1\nworkspace-status\nquit\n')
            out=run(args,input=commands,capture_output=True,text=True).stdout
            expected=('Archive seal: canceled before dispatch','Archive seal: verified | RAM unchanged; plaintext diagnostic copy | original request no longer current','Storage executor owns media; join first','History 3 | Contacts 0','Segments 2/8 | Entries 3')
            if any(x not in out for x in expected) or not second.is_file() or first.read_bytes()!=old or b'changed-before-dispatch' not in second.read_bytes() or b'changed-after-launch' in second.read_bytes() or (root/'meshable-workspace-a.bin').exists():
                raise ValueError('Threaded immutable archive seal/ownership failed: '+repr([x for x in expected if x not in out]))
            saved=second.read_bytes()
            out=run(args,input='archive-on\nreceive mt peer exit-snapshot\nstorage-hold\narchive-seal SEAL HISTORY\nstorage-launch\nquit\n',capture_output=True,text=True).stdout
            if 'Storage executor drained on exit; completion not published' not in out or 'Archive seal: verified' in out or not (root/'meshable-archive-2.bin').is_file() or first.read_bytes()!=old or second.read_bytes()!=saved:
                raise ValueError('Seal exit drain failed')
            out=run(args,input='archive-find all 1\nworkspace-status\nquit\n',capture_output=True,text=True).stdout
            if 'Segments 3/8 | Entries 4' not in out or 'History 0 | Contacts 0' not in out or 'exit-snapshot' not in out or 'SIMULATED adapter accepted' in out:
                raise ValueError('Seal exit/restart retention failed')
        print('Archive seal task: cancel-first review, stale predispatch, history-only owned snapshot, threaded completion and exit/restart passed.')
        print('Typed dual-protocol provenance: v1/v2 persistence, restart, exact backup and no-reply/no-replay passed.')
        print('Offline immutable archive shelf: verified history-only seal, separate reviewed clear, paged search, restart/backup and torn rejection passed.')
        print('Archive snapshot: capability menu, exact scope/filter, read-only navigation, sleep/network/media closure and corrupt capture rejection passed.')
        print('Archive task: shared ticketed capture, held/automatic modes, away/back and sleep discard, media exclusion and exit drain passed.')









def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--embedded', action='store_true', help='Require actual compile after native checks; no upload')
    parser.add_argument('--evidence-dir', type=Path, help='Existing private directory outside source for NEW receipt/app files; requires --embedded')
    parser.add_argument('--browser', action='store_true', help='Require optional real Chromium smoke test')
    parser.add_argument('--profile', choices=('release', 'ubsan', 'asan', 'coverage'), default='release',
                        help='Host-only CMake test instrumentation profile')
    args = parser.parse_args()
    try:
        if args.evidence_dir and not args.embedded:
            raise ValueError('--evidence-dir requires --embedded')
        if args.evidence_dir:
            dest = args.evidence_dir.resolve()
            if not dest.is_dir() or dest.is_relative_to(ROOT):
                raise ValueError('Evidence directory must exist outside source tree')
            receipt, app = dest/'meshable-receipt.json', dest/'meshable-diagnostic.bin'
            if any(p.exists() or p.is_symlink() for p in (receipt, app)):
                raise ValueError('Evidence files must not already exist')
        for tool in ('cmake', 'ctest', 'node'):
            if not shutil.which(tool):
                raise ValueError('Missing local check dependency: '+tool)
        # C++ layout (v0.1.238): skipped with a note where clang-format 18 is not installed.
        run([sys.executable, ROOT/'tools/format_cpp.py', '--check'])
        with tempfile.TemporaryDirectory(prefix='meshable-check-') as temp:
            build = Path(temp)/'build'
            run(['cmake', '-S', ROOT, '-B', build, '-DCMAKE_BUILD_TYPE=Release', '-DMESHABLE_TEST_PROFILE='+args.profile])
            run(['cmake', '--build', build, '--config', 'Release', '--parallel', str(max(2, os.cpu_count() or 2))])
            inventory = run(['ctest', '--test-dir', build, '-C', 'Release', '--show-only=json-v1'], capture_output=True, text=True)
            verify_test_inventory(json.loads(inventory.stdout))
            run(['ctest', '--test-dir', build, '-C', 'Release', '--no-tests=error', '--output-on-failure'])
            run([binary(build, 'dualmesh_simulator')])
            check_simulator(binary(build, 'meshable_pager_simulator'))
            if sys.platform.startswith('linux'):
                run([sys.executable, ROOT/'tools/check_queued_fixture.py', binary(build, 'meshable_pager_simulator')])
                for target in ('test_sealed_workspace', 'test_native_sealed_workspace'):
                    run([sys.executable, ROOT/'tools/check_checkpoint_oracle.py', binary(build, target)])
            check_wire_inspector(binary(build, 'meshable_frame_inspector'))
            run([sys.executable, ROOT/'tools/check_manual_examples.py', binary(build, 'meshable_pager_simulator')])
            run([sys.executable, ROOT/'tools/check_tour.py', binary(build, 'meshable_pager_simulator')])
            if args.profile == 'coverage':
                run([sys.executable, ROOT/'tools/coverage_report.py', build])
                run([sys.executable, ROOT/'tools/coverage_report.py', build, '--simulator'])
        run([sys.executable, '-m', 'unittest', 'discover', '-s', 'tests', '-v'], ROOT/'backend')
        run([sys.executable, '-m', 'unittest', 'discover', '-s', 'tools', '-p', 'test_*.py', '-v'])
        # All of them: until v0.1.245 seven were not in the list and never ran.
        for script in sorted((ROOT/'backend/tests').glob('check_*.js')):
            run(['node', script])
        run([sys.executable, ROOT/'tools/verify_handoff.py'])
        if args.browser:
            run([sys.executable, ROOT/'tools/check_browser.py'])
        else:
            print('NOT RUN: full browser test (use --browser where available).')
        if args.embedded:
            cmd = [sys.executable, ROOT/'tools/compile_probe.py']
            if args.evidence_dir:
                cmd.extend(['--receipt', receipt, '--application', app])
            run(cmd)
            if args.evidence_dir:
                run([sys.executable, ROOT/'tools/verify_compile_receipt.py', receipt, '--application', app])
        else:
            print('NOT RUN: actual ESP32 compilation (use --embedded on an SDK host).')
        print('Requested checks passed. No hardware safety or release approval implied.')
        return 0
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        print('Check failed or blocked:', exc, file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
