"""Private offline diagnostics of an existing verified native receipt.
Invokes SDK esptool image-info only on local files, plus selected toolchain nm.
No serial access, physical acceptance, runtime crypto or builder attestation.
"""
import argparse
import importlib.metadata
import importlib.util
import json
import os
from pathlib import Path
import re
import sys
import subprocess

from build_native_idf import digest, run, selected_paths
from native_flash_plan import regular
from verify_native_receipt import verify_receipt, unique_object

IMAGES = ('bootloader/bootloader.bin', 'meshable_native_probe.bin')
SYMBOLS = ('mbedtls_hkdf', 'mbedtls_gcm_setkey', 'mbedtls_gcm_crypt_and_tag', 'mbedtls_gcm_auth_decrypt')
LOGS = ('offline-image-info.log', 'offline-symbols.log', 'offline-symbols.txt')
CLASSIFICATION = 'offline tool observations only; no runtime, hardware or release approval'


def image_command(version, image):
    if not re.fullmatch(r'[45]\.[0-9]+\.[0-9]+', version):
        raise ValueError('Unreviewed esptool version; review command compatibility')
    action = 'image_info' if version.startswith('4.') else 'image-info'
    return [sys.executable, '-m', 'esptool', '--chip', 'esp32s3', action, *(['--version','2'] if action=='image_info' else []), image]


def selected_nm(base, receipt):
    cache = regular(base/'build', 'CMakeCache.txt', 4*1024*1024)
    raw_compiler = selected_paths(cache,names=('cxx',))['cxx']
    compiler = raw_compiler.resolve(strict=True)
    if digest(compiler) != receipt['tools']['cxx']['sha256']:
        raise ValueError('Selected target compiler changed')
    if not re.fullmatch(r'xtensa-(?:esp|esp32s3)-elf-g\+\+', raw_compiler.name):
        raise ValueError('Unrecognized Xtensa compiler name; inspect toolchain privately')
    # Derive from the selected compiler, not an arbitrary PATH nm.
    nm = raw_compiler.with_name(raw_compiler.name[:-3]+'nm').resolve(strict=True)
    if not nm.is_file(): raise ValueError('Missing selected toolchain nm')
    return nm


def symbol_observations(text):
    defined = {line.split()[-1] for line in text.splitlines() if re.fullmatch(r'[0-9a-fA-F]+\s+[A-Za-z]\s+\S+',line.strip())}
    return {name:name in defined for name in SYMBOLS}


def inspect(directory, *, historical=False, on_step=None):
    def step(name):
        if on_step is not None:
            on_step(name)
    step('receipt-validation')
    base = Path(directory).resolve()
    if os.name=='posix' and base.stat().st_mode & 0o077:
        raise ValueError('Keep raw diagnostics in a private evidence directory')
    receipt = verify_receipt(base,historical=historical)
    rhash = digest(base/'native-receipt.json')
    paths = [base/name for name in (*LOGS,'offline-inspection.json')]
    if any(p.exists() or p.is_symlink() for p in paths):
        raise ValueError('Preserve existing diagnostic observations; use a new evidence run')
    step('esptool-selection')
    version = importlib.metadata.version('esptool')
    spec = importlib.util.find_spec('esptool')
    if spec is None or not spec.origin:
        raise ValueError('Missing exported SDK esptool module')
    module = Path(spec.origin).resolve(strict=True)
    module_hash = digest(module)
    step('nm-selection')
    nm = selected_nm(base,receipt); nm_hash = digest(nm)
    for name, phase in zip(IMAGES, ('bootloader-image-info','application-image-info')):
        step(phase)
        path = regular(base/'build',name,16*1024*1024)
        # Return status alone is not validation; retain raw text for review.
        run(image_command(version,path),log=paths[0])
    step('nm-version')
    run([nm,'--version'],log=paths[1])
    step('nm-symbols')
    symbols = run([nm,'--defined-only',base/'build/meshable_native_probe.elf'],log=paths[1])
    with paths[2].open('x') as f: f.write(symbols+'\n')
    step('output-consistency')
    if verify_receipt(base,historical=historical)!=receipt or digest(base/'native-receipt.json')!=rhash or digest(nm)!=nm_hash or digest(module)!=module_hash or selected_nm(base,receipt)!=nm:
        raise ValueError('Receipt or observed tools changed during offline inspection')
    report = {'schema':1,'classification':CLASSIFICATION,'receipt_sha256':rhash,
              'esptool_version':version,'esptool_module_sha256':module_hash,'nm_sha256':nm_hash,
              'images':{name:receipt['artifacts'][name]['sha256'] for name in IMAGES},
              'defined_crypto_symbols':symbol_observations(symbols),
              'logs':{name:digest(regular(base,name,64*1024*1024)) for name in LOGS}}
    step('report-write')
    with paths[3].open('x') as f:
        json.dump(report,f,sort_keys=True,indent=2);f.write('\n')
    return report


def verify_inspection(directory, *, historical=False):
    """Verify local diagnostic binding/inventory, not independent tool authenticity."""
    base = Path(directory).resolve(); receipt = verify_receipt(base,historical=historical)
    report = json.loads(regular(base,'offline-inspection.json',64*1024).read_text(), object_pairs_hook=unique_object)
    if (not isinstance(report,dict) or set(report)!={'schema','classification','receipt_sha256','esptool_version','esptool_module_sha256','nm_sha256','images','defined_crypto_symbols','logs'} or
        type(report['schema']) is not int or report['schema']!=1 or report['classification']!=CLASSIFICATION or report['receipt_sha256']!=digest(base/'native-receipt.json') or
        report['images']!={name:receipt['artifacts'][name]['sha256'] for name in IMAGES} or
        report['logs']!={name:digest(regular(base,name,64*1024*1024)) for name in LOGS}):
        raise ValueError('Offline diagnostics differ from verified receipt or logs')
    image_command(report['esptool_version'],'unused')
    for key in ('esptool_module_sha256','nm_sha256'):
        if not isinstance(report[key],str) or not re.fullmatch(r'[a-f0-9]{64}',report[key]): raise ValueError('Invalid observed tool hash')
    symbols = report['defined_crypto_symbols']
    if not isinstance(symbols,dict) or set(symbols)!=set(SYMBOLS) or any(type(v) is not bool for v in symbols.values()) or symbols!=symbol_observations(regular(base,'offline-symbols.txt',64*1024*1024).read_text()):
        raise ValueError('Invalid symbol observation inventory')
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('directory',type=Path);p.add_argument('--verify',action='store_true')
    a=p.parse_args()
    try:
        report=(verify_inspection if a.verify else inspect)(a.directory)
    except (OSError,ValueError,TypeError,KeyError,AttributeError,subprocess.SubprocessError,importlib.metadata.PackageNotFoundError):
        print('Offline inspection failed; preserve and review private evidence.',file=sys.stderr);return 1
    print('Offline diagnostics recorded/verified; review raw outputs and symbol observations, not runtime crypto proof.')
    if not all(report['defined_crypto_symbols'].values()): print('One or more exact crypto symbols not observed; investigate linker/map before claiming linkage.')
    return 0


if __name__=='__main__':sys.exit(main())
