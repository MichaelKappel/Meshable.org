"""Runs the T1000-E's real program on an emulated nRF52840 (Renode 1.16).

    python3 -B tools/check_tracker.py --renode DIR --build DIR [--peer DIR] [--only start,pair]

`--build` is the folder of tools/build_tracker.py, `--peer` the one of the same
tool with `--main tools/tracker_board/peer.cpp`: a second chip that does what a
Pager does with a new tracker. The parts around the chip, and what Renode lacks
of it, are in tools/tracker_board. Radio waves, the satellites, the sound and the
two chips' encryption are played, so a pass here is not a pass on a device.
The scene `meet` pairs anew `--times` times: up to v264 one in four failed,
because Bluetooth locked itself out, and one good pairing told nothing of it.
"""
import argparse
import functools
import os
from pathlib import Path
import random
import re
import struct
import subprocess
import sys
import tempfile

BOARD = Path(__file__).resolve().parent / 'tracker_board'
LOG = 3072  # log.cpp
RAM, RAM_SIZE = 0x20000000, 0x40000
LEAST_STACK, LEAST_HEAP = 256, 8192  # what must be left at the worst moment
WALK = 'sysbus.motion Walks true'


def nmea(second):
    """What the receiver writes for one second of a walk north."""
    def line(text):
        total = 0
        for c in text:
            total ^= ord(c)
        return f'${text}*{total:02X}\r\n'
    clock = f'{18 + second // 3600:02}{second // 60 % 60:02}{second % 60:02}.00'
    north = f'4304.{2000 + second * 20:04},N,08924.0000,W'
    return (line(f'GNGGA,{clock},{north},1,09,0.9,260.0,M,-33.0,M,,') +
            line(f'GNRMC,{clock},A,{north},2.5,0.0,301226,,,A'))


@functools.lru_cache
def names(build):
    return subprocess.run(['arm-none-eabi-nm', '-C', str(build / 'tracker.elf')],
                          capture_output=True, text=True, check=True).stdout.splitlines()


def symbol(build, ending):
    return next(line.split()[0] for line in names(build) if line.endswith(' ' + ending))


def machine(name, build, address):
    start = struct.unpack('<2I', (build / 'tracker.bin').read_bytes()[:8])[1]
    return f'''mach create "{name}"
machine LoadPlatformDescription @{BOARD}/board.repl
sysbus Tag <0x100000a4, 0x100000a7> "DEVICEADDR[0]" {address}
connector Connect sysbus.radio air
macro reset
"""
sysbus LoadBinary @{build}/tracker.bin 0x27000
cpu VectorTableOffset 0x27000
cpu SP 0x20040000
cpu PC {start:#x}
"""
sysbus WriteDoubleWord 0x20007F00 0
runMacro $reset
logLevel 3
logLevel 1 sysbus.power
logLevel 1 sysbus.spi2.lora
'''


def read_log(name, build):
    room = symbol(build, 'meshable::device_log_lines::(anonymous namespace)::room')
    return f'mach set "{name}"\nsysbus ReadBytes 0x{room} {LOG}\n'


def margins(build, ram):
    """How much of its stack each task never used, and the heap at its fullest."""
    def words(at, n=1):
        return struct.unpack_from(f'<{n}I', ram, at - RAM)

    def there(name):
        return int(symbol(build, name), 16)
    lists = [there('pxReadyTasksLists') + 20 * i for i in range(5)]
    lists += map(there, ('xDelayedTaskList1', 'xDelayedTaskList2', 'xSuspendedTaskList',
                         'xPendingReadyList'))
    left = {}
    for head in lists:
        node = words(head + 12)[0]
        for _ in range(words(head)[0]):
            _, node, _, task = words(node, 4)
            stack = ram[words(task + 48)[0] - RAM:]
            name = ram[task + 52 - RAM:task + 60 - RAM].split(b'\0')[0].decode()
            left[name] = len(stack) - len(stack.lstrip(b'\xa5'))
    return left, words(there('xMinimumEverFreeBytesRemaining'))[0]


def run(renode, script, seconds):
    with tempfile.TemporaryDirectory() as folder:
        file = Path(folder) / 'run.resc'
        file.write_text(script + 'q\n')
        # Its monitor leaves as soon as nobody can type any more.
        keyboard, hands = os.pipe()
        out = subprocess.run([str(renode / 'renode'), '--disable-xwt', '--console', '-e',
                              f'include @{file}'], cwd=renode, capture_output=True, text=True,
                             errors='replace', timeout=seconds, stdin=keyboard).stdout
        os.close(keyboard)
        os.close(hands)
    out = re.sub(r'\x1b\[[0-9;]*m|\r', '', out)
    (Path(tempfile.gettempdir()) / 'tracker-last.txt').write_text(out)
    logs = [bytes(int(b, 16) for b in re.findall('0x([0-9A-F]{2})', part[:part.find(']')]))
            for part in out.split('[\n')[1:]]
    ram = next((x for x in logs if len(x) == RAM_SIZE), b'')
    text = '\n'.join(x.replace(b'\0', b'').decode(errors='replace')
                     for x in logs if len(x) != RAM_SIZE)
    return out, text, ram


# How many instructions it needs while nothing happens: they cost its battery.
COUNT = 'echo "COUNTED"\nsysbus.cpu ExecutedInstructions\n'
REST, MOST_AT_REST = 10, 2_000_000  # seconds; a second, 3 % of the processor
# Name, what happens after the start, and what must be read afterwards.
SCENES = {
    'start': (f'emulation RunFor "15"\n{COUNT}emulation RunFor "{REST}"\n{COUNT}sysbus.power Starts\n',
              ('started by power on, 0 bad starts', 'Movement sensor: there', 'Bluetooth on',
               '0x00000000')),
    'foreign': ('emulation RunFor "6"\n', ('Bluetooth on',)),
    'cable': ('emulation RunFor "3"\nsysbus.power Cable true\nemulation RunFor "9"\n'
              'sysbus.usb Shown\n', ('Bluetooth on', 'True')),
    'button': ('emulation RunFor "3"\nsysbus.gpio0 OnGPIO 6 true\nemulation RunFor "0.2"\n'
               'sysbus.power Cable true\nemulation RunFor "1.5"\n', ('MESHABLE drive wanted',)),
    'restarts': ('emulation RunFor "2"\nmachine Reset\n' * 4 + 'emulation RunFor "1"\n',
                 ('MESHABLE drive wanted',)),
    'stuck': ('emulation RunFor "20"\nsysbus WriteByte BEAT 1\nemulation RunFor "45"\n',
              ('started by Bluetooth:1',)),
    'empty': ('sysbus.adc Millivolts 3000\nemulation RunFor "44"\n', ('MESHABLE off',)),
}
PAIRED = ('paired with T1000-E', 'model 3', 'battery ', 'warm 8', 'every 60 s, region 1', 'rings 1', 'route of ',
          'goes for it: 1', 'file begins HTTP/1.1 200 OK', 'file of ',
          'news 1, place 1')
# Its button, five times in a second: help.
FIVE = ''.join(f'sysbus.gpio0 OnGPIO 6 {down}\nemulation RunFor "0.1"\n'
               for _ in range(5) for down in ('true', 'false'))


def scene(name, a):
    script = f'include @{BOARD}/board.cs\nemulation CreateBLEMedium "air"\n'
    script += machine('tag', a.build, '0xAABBCCDD')
    if name in ('pair', 'meet'):
        lines = ''
        for second in range(5 if name == 'meet' else a.seconds):
            if second >= 5:
                lines += WALK + '\n'
                lines += ''.join(f'sysbus.uart0 WriteChar {ord(c)}\n' for c in nmea(second))
            lines += FIVE if second == 49 else 'emulation RunFor "1"\n'
        script += (machine('pager', a.peer, '0x01020304') +
                   'emulation SetGlobalQuantum "0.00001"\nmach set "tag"\n' + lines +
                   'sysbus.spi2.lora Sent\n' + read_log('pager', a.peer))
        wanted = PAIRED[:1] if name == 'meet' else PAIRED
    else:
        if name == 'foreign':
            # Another maker's program lay where the places and records go.
            junk = Path(a.build) / 'junk.bin'
            junk.write_bytes(random.Random(1).randbytes(0x4C000))
            script += f'sysbus LoadBinary @{junk.resolve()} 0xA0000\n'
        more, wanted = SCENES[name]
        # An event that is marked as waiting, but is in no queue: nobody answers.
        script += more.replace('BEAT', '0x' + symbol(a.build, 'beat'))
    out, log, ram = run(a.renode, script + read_log('tag', a.build) +
                        f'sysbus ReadBytes {RAM:#x} {RAM_SIZE:#x}\n', 9000)
    missing = [w for w in wanted if w not in out + log]
    counts = [int(n, 16) for n in re.findall(r'^COUNTED\s+(0x[0-9A-F]+)$', out, re.M)]
    if len(counts) == 2:
        each = (counts[1] - counts[0]) // REST
        print(f'  at rest: {each} instructions a second, {each / 640000:.1f} % of its time')
        if each > MOST_AT_REST:
            missing.append(f'at most {MOST_AT_REST} instructions a second at rest')
    left, heap = margins(a.build, ram)
    missing += [f'{LEAST_STACK} bytes left in {task} ({n})'
                for task, n in left.items() if n < LEAST_STACK]
    if heap < LEAST_HEAP:
        missing.append(f'{LEAST_HEAP} bytes left in the heap ({heap})')
    if 'started by' in log and 'started by power on' not in log and name not in (
            'restarts', 'empty', 'stuck'):
        missing.append('no restart')
    print(f'{name}: {"passed" if not missing else "FAILED, not seen: " + "; ".join(missing)}')
    print('  left at the worst moment: heap', heap,
          *(f'{task} {n}' for task, n in sorted(left.items())))
    if missing or a.log:
        said = [x for x in out.splitlines() if 'MESHABLE' in x or 'rror' in x]
        print(log, '\n'.join(said or out.splitlines()[-12:])[-3000:])
    return not missing


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    p.add_argument('--renode', type=Path, required=True)
    p.add_argument('--build', type=Path, required=True)
    p.add_argument('--peer', type=Path)
    p.add_argument('--only', default='')
    p.add_argument('--seconds', type=int, default=58, help='how long the two walk')
    p.add_argument('--times', type=int, default=12, help='how often they meet anew')
    p.add_argument('--log', action='store_true')
    a = p.parse_args()
    for folder in ('renode', 'build', 'peer'):
        if getattr(a, folder):
            setattr(a, folder, getattr(a, folder).resolve())
    names = a.only.split(',') if a.only else [*SCENES, *(['pair', 'meet'] if a.peer else [])]
    names = [n for name in names for n in [name] * (a.times if name == 'meet' else 1)]
    return 0 if all([scene(name, a) for name in names]) else 1


if __name__ == '__main__':
    sys.exit(main())
