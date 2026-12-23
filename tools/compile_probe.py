"""Compile the USB diagnostic with the pinned Arduino core; never upload."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from version import project_version

ROOT = Path(__file__).resolve().parents[1]
CORE = '3.3.0'
FQBN = ('esp32:esp32:tlora_pager:Revision=Radio_LR1121,CDCOnBoot=default,'
        'USBMode=hwcdc,PartitionScheme=app3M_fat9M_16MB,EraseFlash=none')
SKETCH = ROOT / 'firmware/boards/lilygo/tlora-pager-lr1121/bringup'
CORE_ROOT = ROOT / 'firmware/core'
BOARD_ROOT = SKETCH.parent
APP_LIMIT = 3 * 1024 * 1024


def core_sources():
    """Enumerate the canonical files used by both compilation and receipt checks."""
    for base in ('include', 'src'):
        for path in sorted((CORE_ROOT / base).rglob('*')):
            if path.suffix in ('.h', '.hpp', '.cpp') and path.is_file():
                yield base, path


def board_sources():
    yield BOARD_ROOT / 'PagerApp.h'
    for directory in ('app', 'bus', 'power', 'display', 'audio', 'input', 'storage'):
        for path in sorted((BOARD_ROOT / directory).rglob('*')):
            if path.suffix in ('.h', '.hpp', '.cpp') and path.is_file():
                yield path


def source_hashes():
    paths = [path for _, path in core_sources()] + list(board_sources()) + [SKETCH / 'bringup.ino']
    return {path.relative_to(ROOT).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in paths}


def stage_core(library):
    """Stage the canonical core as an Arduino library; no tracked duplicate source."""
    src = library / 'src'
    src.mkdir(parents=True)
    hashes = {}
    for base, path in core_sources():
        target = src / path.relative_to(CORE_ROOT / base)
        if target.exists():
            raise ValueError('Conflicting canonical Arduino library paths')
        target.parent.mkdir(parents=True, exist_ok=True)
        data = path.read_bytes()
        target.write_bytes(data)
        hashes[path.relative_to(ROOT).as_posix()] = hashlib.sha256(data).hexdigest()
    for path in board_sources():
        target = src / path.relative_to(BOARD_ROOT)
        if target.exists():
            raise ValueError('Conflicting board library paths')
        target.parent.mkdir(parents=True, exist_ok=True)
        data = path.read_bytes()
        target.write_bytes(data)
        hashes[path.relative_to(ROOT).as_posix()] = hashlib.sha256(data).hexdigest()
    (library / 'library.properties').write_text(
        'name=DualMeshCore\nversion=' + project_version() + '\nauthor=Meshable project\n'
        'maintainer=Meshable project\nsentence=Portable messaging core.\n'
        'paragraph=Local diagnostic build only.\ncategory=Communication\n'
        'url=https://meshable.org\narchitectures=esp32\nincludes=DualMeshCore.h,PagerApp.h\n', encoding='utf-8')
    return hashes


def compile_probe(cli, run=subprocess.run, application=None):
    def invoke(*args):
        return run([cli, *args], check=True, capture_output=True, text=True, timeout=600)

    print(invoke('version').stdout.strip())
    cores = invoke('core', 'list').stdout
    if not re.search(r'^esp32:esp32\s+' + re.escape(CORE) + r'(?:\s|$)', cores, re.M):
        raise ValueError(f'Install Espressif Arduino core {CORE} locally before compiling.')
    with tempfile.TemporaryDirectory(prefix='dualmesh-probe-') as temp:
        work = Path(temp)
        library = work / 'DualMeshCore'
        hashes = stage_core(library)
        sketch = work / 'bringup'
        sketch.mkdir()
        sketch_file = SKETCH / 'bringup.ino'
        data = sketch_file.read_bytes()
        (sketch / sketch_file.name).write_bytes(data)
        hashes[sketch_file.relative_to(ROOT).as_posix()] = hashlib.sha256(data).hexdigest()
        build = work / 'build'
        print('Compile-only diagnostic:', FQBN, flush=True)
        result = invoke('compile', '--fqbn', FQBN, '--build-path', str(build),
                        '--library', str(library), str(sketch))
        print(result.stdout)
        if result.stderr:
            print(result.stderr, file=sys.stderr)
        binary = build / 'bringup.ino.bin'
        if not binary.is_file() or not 0 < binary.stat().st_size <= APP_LIMIT:
            raise ValueError('Missing, empty or oversized diagnostic application binary')
        data = binary.read_bytes()
        receipt = {'schema': 1, 'kind': 'compile-only-diagnostic', 'core_version': CORE,
                   'fqbn': FQBN, 'source_sha256': hashes,
                   'application_bytes': len(data),
                   'application_sha256': hashlib.sha256(data).hexdigest(),
                   'physical_tested': False, 'release_approved': False}
        if application is not None:
            validate_output(application, 'Application')
            with application.open('xb') as output:
                output.write(data)
    print('Compile completed. No device accessed. Application-only output is not a flash package.')
    return receipt


def validate_output(path, label):
    if path.resolve().is_relative_to(ROOT) or path.exists() or path.is_symlink():
        raise ValueError(f'{label} must be a new file outside the source tree')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--receipt', type=Path, help='Optional new JSON file outside the source tree; no raw logs')
    parser.add_argument('--application', type=Path, help='Retain app-only binary outside source tree for inspection; requires --receipt; NOT a flash package')
    args = parser.parse_args()
    cli = shutil.which('arduino-cli')
    if not cli:
        print('BLOCKED: arduino-cli not installed; see the board guide.', file=sys.stderr)
        return 2
    try:
        if args.receipt:
            validate_output(args.receipt, 'Receipt')
        if args.application:
            if not args.receipt or args.receipt.resolve() == args.application.resolve():
                raise ValueError('--application requires a distinct --receipt output')
            validate_output(args.application, 'Application')
        receipt = compile_probe(cli, application=args.application)
        if args.receipt:
            with args.receipt.open('x', encoding='utf-8') as output:
                json.dump(receipt, output, indent=2, sort_keys=True)
                output.write('\n')
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        print(f'Compile blocked or failed: {exc}', file=sys.stderr)
        if isinstance(exc, subprocess.CalledProcessError):
            print(exc.stdout or '', file=sys.stderr)
            print(exc.stderr or '', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
