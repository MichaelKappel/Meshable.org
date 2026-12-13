"""Internal controller preparation. No CLI, SDK acquisition or web caller.

Recompute the canonical native input digest rather than accepting supplied
metadata as truth. The native workshop remains offline-only and unchanged.
"""
import hashlib
import json
import sys
import re
from build_native_idf import ROOT, inventory


def source_identity():
    # Same canonical encoding as the existing repeat-build workshop.
    from app.deployment import inspect_identity, read_expected
    backend = ROOT / 'backend'
    expected = read_expected(backend)
    if not expected:
        raise ValueError('Missing deployment manifest')
    version = re.findall(r'project\(Meshable VERSION ([0-9.]+) LANGUAGES CXX\)', (ROOT/'CMakeLists.txt').read_text())
    if version != [expected['project_version']]:
        raise ValueError('Source version mismatch')
    identity, details = inspect_identity(backend, version[0])
    if not identity['package_match'] or details['layout'] != 'complete_project':
        raise ValueError('Unaccepted source identity')
    inputs = inventory()
    return identity['build_id'], hashlib.sha256(json.dumps(inputs, sort_keys=True,
               separators=(',', ':')).encode()).hexdigest()


def local_preflight(lease, job_id, build_id, inventory_sha256, *, authorized=False):
    from app.application.build_supervisor import run_prerequisite
    if lease.root != ROOT or sys.platform != 'linux':
        raise ValueError('Canonical root required')
    return run_prerequisite(lease, job_id, build_id, inventory_sha256,
                            revalidate=source_identity, authorized=authorized)
