"""Automatic, current-build-only exposure of a genuine experimental runtime.

No publication HTTP mutation, upload promotion, manual approval file or copy job.
The completed foreground build's atomic terminal record is the publication event.
The existing detached probe must never satisfy the runtime image contract.
"""
import hashlib
import io
import os
import re
from zipfile import ZipFile
from app.domain.candidate_review import bounded_file, inspect_bundle, MAX_BUNDLE
from app.domain.flash_validation import NAMES
from app.application.hosted_native_status import read_record, safe_dir

DEVICE = 'lilygo-tlora-pager-lr1121'
# Contract for the actual physical runtime entry, not the detached diagnostic.
# This marker must be compiled into the installable application by that entry.
RUNTIME_MARKER = b'MESHABLE_PAGER_RUNTIME_LR1121_EXPERIMENTAL_V1'
DECK_DEVICE = 'lilygo-t-deck-plus-915'
DECK_MARKER = b'MESHABLE_TDECK_PLUS_915_EXPERIMENTAL_V1'
def profile(deck):
    return 'tdeck-plus-915-experimental-v1' if deck else 'pager-runtime-lr1121-experimental-v1'
PREFIX = '/api/v1/experimental/'
HEX = re.compile(r'[0-9a-f]{64}')


def inspect_runtime(raw, expected_digest, deck=False):
    details = inspect_bundle(raw)
    if details['sha256'] != expected_digest:
        raise ValueError('Candidate digest changed')
    with ZipFile(io.BytesIO(raw)) as bundle:
        parts = {name: bundle.read(name) for name in NAMES}
    image=parts['meshable_native_probe.bin']
    if (details['plan']['device'] != (DECK_DEVICE if deck else DEVICE)
            or (DECK_MARKER if deck else RUNTIME_MARKER) not in image
            or (RUNTIME_MARKER if deck else DECK_MARKER) in image):
        return None
    return details['plan'], parts


def describe(slot, result):
    """Called under the exclusive foreground lock after successful verification."""
    if result.get('status') != 'complete' or result.get('state') != 'candidate-review-pending':
        raise ValueError('Incomplete build')
    raw = bounded_file(safe_dir(slot/'candidate')/'meshable-candidate.zip', MAX_BUNDLE)
    deck=slot.name.startswith('build-deck-v')
    runtime = inspect_runtime(raw, result['candidate_sha256'],deck)
    if runtime is None:
        return None
    return {'profile': profile(deck),
            'bundle_sha256': result['candidate_sha256']}


def current(root, version, build_id, *, deck=False):
    """Return only current, terminal, verified runtime bytes. Fail closed."""
    if not re.fullmatch(r'0\.1\.[0-9]{3}', version) or not HEX.fullmatch(build_id):
        return None
    try:
        root = safe_dir(root, private=False)
        base = safe_dir(safe_dir(root/'meshable-private')/'hosted-native')
        revision=('deck-v' if deck else 'v')+version.rsplit('.',1)[1]
        slot = safe_dir(base/('build-'+revision))
        if os.path.lexists(slot/'failure.json') or os.path.lexists(base.parent/'update-transaction'):
            return None
        result = read_record(slot/'result.json')
        if (result['identity'][0] != build_id or result.get('status') != 'complete'
                or result.get('state') != 'candidate-review-pending'
                or result.get('sdk_commit') != '880a203ae603d08a94d06aa01e0d6761958e5e9e'
                or result.get('source_inventory_sha256') != result['identity'][1]):
            return None
        release = result.get('experimental_release')
        if release != {'profile':profile(deck),
                       'bundle_sha256':result.get('candidate_sha256')}:
            return None
        from app.application.hosted_native_status import revision_build_status
        observation = revision_build_status(base, build_id, active=False, revision=revision)
        if observation.get('state') != 'candidate-review-pending':
            return None
        digest = release['bundle_sha256']
        if not isinstance(digest, str) or not HEX.fullmatch(digest):
            return None
        raw = bounded_file(safe_dir(slot/'candidate')/'meshable-candidate.zip', MAX_BUNDLE)
        runtime = inspect_runtime(raw, digest,deck)
        if runtime is None:
            return None
        plan, parts = runtime
        path = PREFIX+('deck/' if deck else '')+digest+'/'
        # Offsets and parts are reconstructed from the validated build plan.
        manifest = {'name':'Meshable OS experimental — T-Deck Plus 915' if deck else 'Meshable OS experimental — LR1121', 'version':version,
                    'new_install_prompt_erase':True,
                    'builds':[{'chipFamily':'ESP32-S3', 'improv':False,
                        'parts':[{'path':path+p['file'], 'offset':p['offset'],
                                  'bytes':p['bytes'], 'sha256':p['sha256'],
                                  # ESP ROM readback checksum only. SHA-256 binds the download.
                                  'md5':hashlib.md5(parts[p['file']],usedforsecurity=False).hexdigest()}
                                 for p in plan['parts']]}]}
        public = {'version':version, 'device':DECK_DEVICE if deck else DEVICE, 'channel':'experimental',
                  'build_id':build_id,'manifest':path+'manifest.json',
                  'parts':plan['parts']}
        return public, manifest, parts
    except (OSError, ValueError, TypeError, KeyError, AttributeError, RecursionError):
        return None
