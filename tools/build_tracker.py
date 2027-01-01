"""Builds the T1000-E's program (firmware/native-nrf52) as one UF2 file.

Needs arm-none-eabi-gcc 13 with its C++ library, and git once, to get the four
libraries at the commits below. Nothing is flashed: the owner copies the file
onto the drive that the device's bootloader shows.

    python3 -B tools/build_tracker.py --sources DIR --publish
    python3 -B tools/build_tracker.py --sources DIR --output tracker.uf2

--publish writes the file that the website offers, the licences beside it, and
what it was built from (firmware/native-nrf52/built-from.txt). When one of those
files has changed since, tools/test_build_tracker.py says so.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from version import project_version

ROOT = Path(__file__).resolve().parents[1]
OURS = ROOT / 'firmware/native-nrf52'
IDF = ROOT / 'firmware/native-idf/main'
GITHUB = 'https://github.com/'
SOURCES = {  # name: where, commit, licence
    'nimble': ('h2zero/NimBLE-Arduino', '34780eba02c4541c94c57ea6bf7100a0a218b752', 'Apache-2.0'),
    'freertos': ('FreeRTOS/FreeRTOS-Kernel', '0218bddf1ed7eee464ebfa432f73781d2030312d', 'MIT'),
    'nrfx': ('NordicSemiconductor/nrfx', '5822caf07442042310103c391dd91cbcaaaa1beb', 'BSD-3-Clause'),
    'cmsis': ('ARM-software/CMSIS_5', '55b19837f5703e418ca37894d5745b1dc05e4c91', 'Apache-2.0'),
    'tinyusb': ('hathach/tinyusb', 'f13b33e5fa944b170e356d1d599fbd494aaba7be', 'MIT'),
}
PUBLISHED = ROOT / 'backend/app/static/meshable-t1000e.uf2'
LICENCES = PUBLISHED.with_name('t1000e-licenses.txt')
RECORD = OURS / 'built-from.txt'
FLASH, FLASH_END = 0x27000, 0xA0000
FAMILY = 0xADA52840  # the bootloader of the T1000-E for Meshtastic; the LoRaWAN one has another
CPU = '-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16'.split()
COMMON = [*CPU, '-Os', '-g', '-ffunction-sections', '-fdata-sections', '-fno-strict-aliasing',
          '-DNRF52840_XXAA', '-DMESHABLE_ONE_LANE=1', '-DNRF_SKIP_FICR_NS_COPY_TO_RAM', '-DNRF52_SERIES', '-DFREERTOS',
          f'-ffile-prefix-map={ROOT}=.', '-include', str(OURS / 'main/nimble_settings.h')]
STRICT = ['-Wall', '-Wextra', '-Wshadow', '-Werror', '-Wno-missing-field-initializers']


def run(args, **more):
    done = subprocess.run([str(a) for a in args], capture_output=True, text=True, **more)
    if done.returncode:
        sys.exit(f'{" ".join(map(str, args[:1] + args[-3:]))}\n{done.stdout}{done.stderr}')
    return done.stdout


def fetch(folder):
    """Each library at its commit; one that is there already is only checked."""
    for name, (where, commit, _) in SOURCES.items():
        to = folder / name
        if not to.exists():
            to.mkdir(parents=True)
            run(['git', 'init', '-q', to])
            run(['git', '-C', to, 'fetch', '-q', '--depth', '1', f'{GITHUB}{where}.git', commit])
            run(['git', '-C', to, 'checkout', '-q', 'FETCH_HEAD'])
        if run(['git', '-C', to, 'rev-parse', 'HEAD']).strip() != commit:
            sys.exit(f'{to} is not at {commit}')
        if run(['git', '-C', to, 'status', '--porcelain', '--untracked-files=no']).strip():
            sys.exit(f'{to} has been changed')


def licences(folder):
    """What the file contains of others, with their terms."""
    texts = {'nimble': ('LICENSE', 'NOTICE', 'src/nimble/ext/tinycrypt/LICENSE'),
             'freertos': ('LICENSE.md',), 'nrfx': ('LICENSE',), 'cmsis': (), 'tinyusb': ('LICENSE',)}
    out = ['Licences of what meshable-t1000e.uf2 contains besides Meshable OS itself, which\n'
           'is under the licence of this project (https://github.com/MichaelKappel/Meshable).\n'
           'Built by tools/build_tracker.py from these sources, unchanged:\n']
    out += [f'  https://github.com/{where}, commit {commit}, {terms}'
            for where, commit, terms in SOURCES.values()]
    out += ['\nThe C and C++ libraries of the GNU Arm toolchain: newlib, under permissive terms\n'
            '(https://sourceware.org/newlib/COPYING.NEWLIB), and libstdc++ and libgcc, under the\n'
            'GPL version 3 with the GCC Runtime Library Exception.\nCMSIS is under the same '
            'Apache License 2.0 as NimBLE.\nFreeRTOS: Copyright (C) 2021 Amazon.com, Inc. or its affiliates.']
    for name, files_ in texts.items():
        for f in files_:
            out.append(f'\n==== {SOURCES[name][0]}: {f} ====\n\n' +
                       (folder / name / f).read_text(encoding='utf-8', errors='replace').strip())
    return '\n'.join(out) + '\n'


def includes(s):
    n, mdk = s / 'nimble/src/nimble', s / 'nrfx/bsp/stable/mdk'
    libraries = [
        n.parent, n / 'porting/nimble/include', n / 'porting/npl/freertos/include',
        *(n / 'nimble' / p for p in ('include', 'host/include', 'host/util/include',
                                     'host/services/gap/include', 'host/services/gatt/include',
                                     'host/store/config/include', 'host/store/config/src',
                                     'controller/include', 'transport/include',
                                     'drivers/nrf5x/include')),
        n / 'ext/tinycrypt/include', s / 'freertos/include', s / 'freertos/portable/GCC/ARM_CM4F',
        s / 'nrfx', s / 'nrfx/hal', s / 'nrfx/bsp/stable', mdk, mdk / 'nrf52', mdk / 'nrf52/nrf52840',
        s / 'cmsis/CMSIS/Core/Include', s / 'tinyusb/src']
    ours = [OURS / 'shim', OURS / 'main', ROOT / 'firmware/core/include', IDF,
            ROOT / 'firmware/boards/lilygo/tlora-pager-lr1121']
    return [f'-I{p}' for p in ours] + [x for p in libraries for x in ('-isystem', str(p))]


def files(s, main):
    n, usb = s / 'nimble/src/nimble', s / 'tinyusb/src'
    foreign = [f for p in ('nimble/controller/src', 'nimble/drivers/nrf5x/src',
                           'nimble/drivers/nrf5x/src/nrf52', 'nimble/transport/src',
                           'nimble/host/src', 'nimble/host/util/src', 'nimble/host/services/gap/src',
                           'nimble/host/services/gatt/src', 'porting/nimble/src',
                           'porting/npl/freertos/src', 'ext/tinycrypt/src')
               for f in sorted((n / p).glob('*.c'))]
    foreign += [n / 'nimble/host/store/config/src/ble_store_config.c',
                *(s / 'freertos' / f for f in ('tasks.c', 'queue.c', 'list.c', 'timers.c',
                                               'portable/MemMang/heap_4.c')),
                s / 'nrfx/bsp/stable/mdk/nrf52/nrf52840/system_nrf52840.c',
                usb / 'tusb.c', usb / 'common/tusb_fifo.c', usb / 'device/usbd.c',
                usb / 'class/msc/msc_device.c', usb / 'class/cdc/cdc_device.c']
    ours = [main, *sorted(f for f in (OURS / 'main').glob('*.c*') if f.name != 'main.cpp'), IDF / 'idf_bluetooth.cpp']
    return [(f, False) for f in foreign] + [(f, True) for f in ours]


def compile_all(sources, main_file, build, version):
    paths = includes(sources)

    def one(job):
        number, (file, ours) = job
        cpp = file.suffix == '.cpp'
        to = build / f'{number:03}-{file.stem}.o'
        how = ['arm-none-eabi-g++', '-std=c++17', '-fno-exceptions', '-fno-rtti',
               '-fno-threadsafe-statics', '-fno-use-cxa-atexit',
               f'-DMESHABLE_PROJECT_VERSION="{version}"'] if cpp else [
                   'arm-none-eabi-gcc', '-std=gnu11']
        run([*how, *COMMON, *(STRICT if ours and cpp else ['-w', '-DARDUINO_ARCH_NRF5']), '-fstack-usage', '-MMD', *paths,
             '-c', file, '-o', to])
        return to

    with ThreadPoolExecutor(os.cpu_count()) as pool:
        return list(pool.map(one, enumerate(files(sources, main_file))))


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def record(build, version, file):
    """The file, and every file of this project that the compiler read for it."""
    read = {OURS / 'memory.ld', Path(__file__).resolve()}
    for d in build.glob('*.d'):
        for word in d.read_text().replace('\\\n', ' ').split(':', 1)[1].split():
            path = Path(word).resolve()
            if path.is_relative_to(ROOT):
                read.add(path)
    lines = [f'{digest(p)}  {p.relative_to(ROOT).as_posix()}' for p in sorted({file, *read})]
    return f'Meshable {version}\n' + '\n'.join(lines) + '\n'


def uf2(image):
    """The blocks that the bootloader takes: 256 bytes each, with their address."""
    parts = [image[i:i + 256].ljust(256, b'\xff') for i in range(0, len(image), 256)]
    out = bytearray()
    for i, part in enumerate(parts):
        head = struct.pack('<8I', 0x0A324655, 0x9E5D5157, 0x2000, FLASH + i * 256, 256, i,
                           len(parts), FAMILY)
        out += head + part + bytes(476 - 256) + struct.pack('<I', 0x0AB16F30)
    return bytes(out)


def check_image(image):
    """That the bootloader can start it, and that it stays out of what is behind it."""
    stack, reset = struct.unpack_from('<2I', image)
    if stack != 0x20040000 or not reset & 1 or not FLASH < reset < FLASH + len(image):
        raise ValueError('its first words do not start a program')
    if FLASH + len(image) > FLASH_END:
        raise ValueError('it is too large')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    p.add_argument('--sources', type=Path, required=True, help='folder for the libraries')
    p.add_argument('--build', type=Path, help='new folder for what comes between')
    p.add_argument('--main', type=Path, default=OURS / 'main/main.cpp',
                   help='another program with the same drivers, for the emulator')
    where = p.add_mutually_exclusive_group(required=True)
    where.add_argument('--output', type=Path)
    where.add_argument('--publish', action='store_true')
    a = p.parse_args()
    fetch(a.sources)
    output = PUBLISHED if a.publish else a.output
    build = a.build or Path(tempfile.mkdtemp())
    build.mkdir(parents=True, exist_ok=not a.build)
    version = project_version()
    objects = compile_all(a.sources, a.main.resolve(), build, version)
    elf, image = build / 'tracker.elf', build / 'tracker.bin'
    run(['arm-none-eabi-g++', *CPU, '-nostartfiles', '--specs=nano.specs', '--specs=nosys.specs',
         '-Wl,--gc-sections', '-Wl,--no-warn-rwx-segments',
         *(f'-Wl,--wrap={f}' for f in ('malloc', 'free', '_malloc_r', '_free_r', '_realloc_r')),
         f'-Wl,-Map={build / "tracker.map"}', '-T', OURS / 'memory.ld',
         *objects, '-o', elf])
    run(['arm-none-eabi-objcopy', '-O', 'binary', elf, image])
    check_image(image.read_bytes())
    output.write_bytes(uf2(image.read_bytes()))
    if a.publish:
        LICENCES.write_text(licences(a.sources), encoding='utf-8')
        RECORD.write_text(record(build, version, output), encoding='utf-8')
    print(run(['arm-none-eabi-size', '-A', elf]))
    print(f'{output}: Meshable {version}, {image.stat().st_size} bytes')


if __name__ == '__main__':
    main()
