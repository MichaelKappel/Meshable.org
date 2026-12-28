"""Compile-only flash file inventory from pinned IDF output; never writes hardware."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"backend"))
from app.domain.flash_validation import program_places, validate_image

TARGET = 'lilygo-tlora-pager-lr1121'
CLASSIFICATION = 'compile-only; not approved for flashing'
LIMIT = 16 * 1024 * 1024
FILES = {'bootloader/bootloader.bin': 'bootloader.bin',
         'partition_table/partition-table.bin': 'partition-table.bin',
         'meshable_native_probe.bin': 'meshable_native_probe.bin'}
# ESP-IDF adds it for a layout with two program places. An erased chip already
# holds what is in it, so it is checked and left out.
BLANK_RECORD = 'ota_data_initial.bin'


def unique(pairs):
    result = {}
    for k, v in pairs:
        if k in result:
            raise ValueError('Duplicate JSON key: ' + k)
        result[k] = v
    return result


def regular(base, rel, limit):
    p = base / rel
    if p.resolve() != p or not p.is_file() or not 0 < p.stat().st_size <= limit:
        raise ValueError('Missing, unsafe or oversized build file: ' + rel)
    return p


def inspect(build, config):
    build = Path(build).resolve()
    raw = regular(build, 'flasher_args.json', 65536).read_text()
    obj = json.loads(raw, object_pairs_hook=unique)
    settings = obj['flash_settings']
    if set(settings) != {'flash_mode','flash_size','flash_freq'}:
        raise ValueError('Unexpected flash settings fields')
    if (obj['extra_esptool_args']['chip'] != 'esp32s3' or settings['flash_size'] != '16MB' or
        settings['flash_mode'] not in ('qio','qout','dio','dout') or settings['flash_freq'] not in ('20m','26m','40m','80m')):
        raise ValueError('Unexpected chip or flash settings')
    args = ['--flash_mode', settings['flash_mode'], '--flash_size', settings['flash_size'], '--flash_freq', settings['flash_freq']]
    if obj['write_flash_args'] != args:
        raise ValueError('Unexpected write-flash options')
    files = obj['flash_files']
    if not isinstance(files,dict) or len(set(files.values())) != len(files) or set(files.values())-{BLANK_RECORD} != set(FILES):
        raise ValueError('Expected only bootloader, partition table, native probe app and a blank record')
    parts = []
    blank = None
    content = {}
    for key, rel in files.items():
        if not re.fullmatch(r'0x[0-9a-fA-F]{1,8}', key):
            raise ValueError('Invalid offset')
        offset = int(key,16)
        data = regular(build, rel, LIMIT).read_bytes()
        if offset % 4096 or offset+len(data)>LIMIT:
            raise ValueError('Unaligned or out-of-flash extent')
        if rel == BLANK_RECORD:
            if data.strip(b'\xff'):
                raise ValueError('The record of which program starts is not blank')
            blank = (offset, len(data))
            continue
        if rel != 'partition_table/partition-table.bin':
            validate_image(data)
        content[rel] = (offset, data)
        parts.append({'file':FILES[rel], 'offset':offset, 'bytes':len(data), 'sha256':hashlib.sha256(data).hexdigest()})
    parts.sort(key=lambda p:p['offset'])
    if any((a['offset']+a['bytes']+4095)//4096*4096 > b['offset'] for a,b in zip(parts,parts[1:])):
        raise ValueError('Overlapping flash erase sectors')
    table_offset, table = content['partition_table/partition-table.bin']
    offsets = re.findall(r'^CONFIG_PARTITION_TABLE_OFFSET=(0x[0-9a-fA-F]+)$', Path(config).read_text(), re.M)
    if len(offsets)!=1 or int(offsets[0],16)!=table_offset or content['bootloader/bootloader.bin'][0]!=0 or table_offset < 4096:
        raise ValueError('Bootloader or partition offset mismatch')
    places, record = program_places(table, table_offset)
    app_offset, app_size = places[0]
    actual, app = content['meshable_native_probe.bin']
    if actual != app_offset or len(app)>app_size:
        raise ValueError('Application not within its partition')
    if blank != record:
        raise ValueError('The blank record does not match the partition table')
    return {'schema':1,'classification':CLASSIFICATION,'device':('lilygo-t-deck-plus-915' if Path(config).parent.parent.name.startswith('build-deck-v') else TARGET),'chip':'ESP32-S3',
            'flash_bytes':LIMIT,'settings':settings,'parts':parts}


def stage(evidence, output, *, hosted=False, historical=False):
    from verify_native_receipt import verify_receipt
    from build_native_idf import ROOT
    evidence=Path(evidence).resolve(); output=Path(output).resolve()
    if hosted:
        from hosted_native_paths import hosted_work, checked_directory
        hosted_work(ROOT,evidence,leaf='first')
        candidate=hosted_work(ROOT,output.parent,leaf='candidate')
        if output!=candidate/'files' or candidate.parent!=evidence.parent:
            raise ValueError('Hosted staging must use same fixed candidate slot')
        checked_directory(output)
    if not output.is_dir() or (not hosted and output.is_relative_to(ROOT)) or output.is_relative_to(evidence) or any(output.iterdir()):
        raise ValueError('Use an existing empty private output directory outside source and evidence')
    if os.name=='posix' and output.stat().st_mode & 0o077:
        raise ValueError('Restrict staging directory to mode 700')
    receipt=verify_receipt(evidence,historical=historical)
    plan=inspect(evidence/'build',evidence/'sdkconfig')
    for rel,name in FILES.items():
        data=regular(evidence/'build',rel,LIMIT).read_bytes()
        part=next(p for p in plan['parts'] if p['file']==name)
        artifact=receipt['artifacts'][rel]
        if hashlib.sha256(data).hexdigest()!=part['sha256'] or artifact != {'sha256':part['sha256'],'bytes':part['bytes']}:
            raise ValueError('Build changed during staging')
        with (output/name).open('xb') as f: f.write(data)
    if verify_receipt(evidence,historical=historical)!=receipt or inspect(evidence/'build',evidence/'sdkconfig')!=plan:
        raise ValueError('Build receipt or layout changed during staging')
    with (output/'flash-plan.json').open('x') as f:
        f.write(json.dumps(plan, indent=2, sort_keys=True)+'\n')
    print('Private candidate files prepared. NOT authorized for flashing, boot or publication.')
    return plan


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('evidence',type=Path); p.add_argument('output',type=Path)
    a=p.parse_args()
    try: stage(a.evidence,a.output); return 0
    except (OSError,ValueError,TypeError,KeyError,AttributeError) as exc:
        print('Candidate rejected:',exc,file=sys.stderr); return 1

if __name__=='__main__': sys.exit(main())
