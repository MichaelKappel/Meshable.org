"""Emit an allowlisted summary of two verified compile-only receipts.
No raw logs, paths, tool banners, binaries, credentials or release authority.
Run only with exclusive trusted custody of both evidence directories.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

from build_native_idf import ROOT, SDK_COMMIT, SDK_VERSION, MAP, digest, stack_summary
from verify_native_receipt import compare_receipts, verify_receipt
from native_flash_plan import FILES


def summarize(first, second, *, historical=False):
    first, second = Path(first).resolve(), Path(second).resolve()
    comparison = compare_receipts(first, second,historical=historical)
    left, right = verify_receipt(first,historical=historical), verify_receipt(second,historical=historical)
    hashes = [digest(p/'native-receipt.json') for p in (first, second)]
    if hashes != comparison['receipt_sha256']:
        raise ValueError('Receipt changed during summary')
    version = re.fullmatch(r'\d+\.\d+\.\d+', re.search(
        r'project\(Meshable VERSION ([0-9.]+) LANGUAGES CXX\)',
        (ROOT/'CMakeLists.txt').read_text()).group(1))
    if version is None:
        raise ValueError('Invalid canonical project version')
    required = sorted(set(FILES) | {'sdkconfig'})
    def records(receipt, names):
        return {name: {k: receipt['artifacts'][name][k] for k in ('bytes', 'sha256')}
                for name in names}
    source_hash = hashlib.sha256(json.dumps(left['sources'], sort_keys=True,
                                            separators=(',', ':')).encode()).hexdigest()
    return {'schema': 2, 'project_version': '0.1.186' if historical else version.group(), 'sdk_version': SDK_VERSION,
            'sdk_commit': SDK_COMMIT, 'target': 'esp32s3',
            'classification': 'Local receipt consistency only; not independent builder authentication, physical approval or release authorization.',
            'source_inventory_sha256': source_hash, 'receipt_sha256': hashes,
            'matching_required_artifacts': records(left, required),
            'first_diagnostics': records(left, [MAP, 'meshable_native_probe.elf']),
            'second_diagnostics': records(right, [MAP, 'meshable_native_probe.elf']),
            'map_identical': comparison['map_identical'], 'elf_identical': comparison['elf_identical'],
            'flasher_json_identical': comparison['flasher_json_identical'],
            'stack_summary_identical': comparison['stack_summary_identical'],
            'stack_usage_classification': 'Project component individual function reports only; unbounded dynamic maxima are not upper bounds; no call-chain or runtime proof.',
            'first_stack_usage': stack_summary(left['stack_usage']),
            'second_stack_usage': stack_summary(right['stack_usage'])}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('first', type=Path)
    p.add_argument('second', type=Path)
    args = p.parse_args()
    try:
        print(json.dumps(summarize(args.first, args.second), sort_keys=True, indent=2))
    except (OSError, ValueError, TypeError, KeyError, AttributeError):
        # Do not echo exceptions that can contain arbitrary local paths or SDK output.
        print('Native summary rejected; inspect the original evidence privately.', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
