"""Check a compile-only receipt against this checkout; never grant release approval."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

from native_flash_plan import strict_json
from compile_probe import APP_LIMIT, CORE, FQBN, source_hashes

MAX_RECEIPT_BYTES = 64 * 1024
FIELDS = frozenset(('schema', 'kind', 'core_version', 'fqbn', 'source_sha256',
                    'application_bytes', 'application_sha256', 'physical_tested',
                    'release_approved'))


def valid_digest(value):
    return isinstance(value, str) and re.fullmatch(r'[0-9a-f]{64}', value) is not None


def read_receipt(path):
    if not path.is_file():
        raise ValueError('Receipt must be a regular file')
    with path.open('rb') as stream:
        data = stream.read(MAX_RECEIPT_BYTES + 1)
    if not data or len(data) > MAX_RECEIPT_BYTES:
        raise ValueError('Receipt empty or exceeds 64 KiB')
    try:
        return strict_json.loads(data.decode('utf-8'))
    except (UnicodeError, json.JSONDecodeError, RecursionError):
        raise ValueError('Invalid receipt JSON') from None


def verify(receipt, application=None):
    """Verify shape and current source identity, optionally hash a local app file."""
    if not isinstance(receipt, dict) or receipt.keys() != FIELDS:
        raise ValueError('Unexpected receipt fields')
    if type(receipt['schema']) is not int or receipt['schema'] != 1 or receipt['kind'] != 'compile-only-diagnostic':
        raise ValueError('Unsupported receipt schema or kind')
    if receipt['core_version'] != CORE or receipt['fqbn'] != FQBN:
        raise ValueError('SDK or board configuration mismatch')
    if receipt['physical_tested'] is not False or receipt['release_approved'] is not False:
        raise ValueError('Compile-only receipt cannot claim hardware test or release approval')
    size = receipt['application_bytes']
    digest = receipt['application_sha256']
    if type(size) is not int or not 0 < size <= APP_LIMIT or not valid_digest(digest):
        raise ValueError('Invalid application size or digest')
    expected = source_hashes()
    actual = receipt['source_sha256']
    if not isinstance(actual, dict) or actual.keys() != expected.keys():
        raise ValueError('Source file inventory differs from this checkout')
    if any(not valid_digest(value) for value in actual.values()) or actual != expected:
        raise ValueError('Source digest mismatch; rebuild from this checkout')
    if application is not None:
        if not application.is_file():
            raise ValueError('Application must be a regular file')
        with application.open('rb') as stream:
            data = stream.read(APP_LIMIT + 1)
        if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError('Local application size or digest mismatch')
    return len(expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('receipt', type=Path)
    parser.add_argument('--application', type=Path, help='Optional separately retained application binary for local hash comparison only')
    args = parser.parse_args()
    try:
        count = verify(read_receipt(args.receipt), args.application)
    except (OSError, ValueError) as exc:
        # Do not echo paths, arbitrary receipt values or raw JSON from intake.
        message = 'Unable to read local evidence' if isinstance(exc, OSError) else str(exc)
        print(f'REJECTED: {message}', file=sys.stderr)
        return 1
    print(f'CONSISTENT: {count} source files; SDK and board settings match.')
    print('Local application hash matched.' if args.application else 'Application bytes not provided; artifact digest not independently checked.')
    print('Self-reported evidence only; no proof of actual compilation, hardware safety or release approval.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
