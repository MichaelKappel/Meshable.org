"""Prepare a minimal, review-only source bundle; never write to GitHub or dispatch CI.

This is intentionally distinct from the complete private engineering handoff.
Excluded historical material stays intact in that handoff. A selection policy is
not a rights audit, secret-detection guarantee, or authorization to publish.
"""
import argparse
import hashlib
from pathlib import Path
import re
from zipfile import ZipFile, ZIP_DEFLATED, ZipInfo

import package

ROOT = Path(__file__).resolve().parents[1]
FIXED = frozenset(('CMakeLists.txt', 'LICENSE', 'LICENSING.md', 'THIRD_PARTY_NOTICES.md',
                   'TRADEMARKS.md', 'CODE_OF_CONDUCT.md', 'SECURITY.md', 'CONTRIBUTING.md',
                   'GOVERNANCE.md', '.gitignore', '.gitattributes'))
TOOLS = frozenset(('build_native_idf.py', 'verify_native_receipt.py', 'native_flash_plan.py',
                   'prepare_native_candidate.py', 'public_native_summary.py', 'compile_probe.py',
                   'native_build_host.py', 'inspect_native_artifacts.py', 'hosted_worker_preflight.py',
                   'attached_tree_supervisor.py', 'hosted_native_build.py', 'hosted_native_paths.py', 'hosted_native_process.py', 'review_native_linkage.py', 'hosted_update_preflight.py', 'hosted_update_transaction.py', 'package.py',
                   'check_mbedcrypto_host_primitives.py', 'check_sealed_workspace_oracle.py',
                   'inspect_checkpoint.py', 'check_checkpoint_oracle.py',
                   'verify_compile_receipt.py', 'backup_state.py', 'check_project.py',
                   'check_manual_examples.py', 'check_tour.py', 'check_browser.py', 'coverage_report.py',
                   'check_public_source.py', 'review_public_overlay.py'))
CODE = frozenset(('.cpp', '.hpp', '.h', '.ino', '.py', '.js', '.html', '.css', '.cmake'))
BUILD_FILES = frozenset(('CMakeLists.txt', 'sdkconfig.defaults', 'sdkconfig.deck'))


def selected(relative):
    p = Path(relative)
    if p.is_absolute() or '..' in p.parts or any(x.startswith('.') for x in p.parts[:-1]):
        return False
    if relative in FIXED or relative == 'backend/.htaccess':
        return True
    if p.name.startswith('.'):
        return False
    if len(p.parts) == 2 and p.parts[0] == 'tools':
        return p.name in TOOLS
    if p.parts and p.parts[0] in {'firmware', 'simulator'}:
        return p.suffix in CODE or p.name in BUILD_FILES
    if p.parts and p.parts[0] == 'backend':
        if relative.removeprefix('backend/') in package.BRAND_ASSETS:
            return True
        return (len(p.parts) == 2 and p.name in package.WEB_FIXED) or (
            len(p.parts) > 2 and p.parts[1] in {'app', 'tests'} and p.suffix in CODE)
    return False


def digest(data):
    return hashlib.sha256(data).hexdigest()


def payload():
    # Use the stricter complete-handoff classification and credential screening first.
    result = {}
    for p, name in package.source_files():
        rel = name.removeprefix('meshable-os/')
        if selected(rel):
            result['Meshable/' + rel] = package.check_file(p)
    for p, name in package.web_files():
        result['Meshable-Web/' + name] = package.check_file(p)
    result['.github/workflows/meshable-native-compile.yml'] = package.check_file(ROOT/'tools/public-native-workflow.txt')
    # Require every native receipt source, not merely a count of selected paths.
    from build_native_idf import inventory
    for rel, expected in inventory().items():
        if digest(result.get('Meshable/' + rel, b'')) != expected:
            raise ValueError('Missing or changed native build input: ' + rel)
    version = re.search(r'project\(Meshable VERSION (\d+\.\d+\.\d+) LANGUAGES CXX\)',
                        result['Meshable/CMakeLists.txt'].decode()).group(1)
    package.verify_website_identity(version)
    http = result['Meshable/backend/app/interfaces/http.py'].decode()
    if f'SOURCE_VERSION = "{version}"' not in http or 'PREVIEW_VERSION = SOURCE_VERSION' not in http:
        raise ValueError('Project version mismatch')
    for name, data in result.items():
        if name.startswith('Meshable-Web/') and result.get('Meshable/backend/' + name.removeprefix('Meshable-Web/')) != data:
            raise ValueError('Website export differs: ' + name)
    result.update(package.project_documents(version))
    package.verify_project_documents(result, version)
    result['SOURCE-REVIEW.md'] = f'''# Meshable {version} — source review candidate

Public community project, pre-alpha. This **review-only** export is not a release,
rights clearance or instruction to upload. It includes selected buildable software,
website and a manual-only compile proposal, not the engineering memory or original
research corpus. The complete handoff remains the separate archival source of truth.
Do not overlay this archive and assume previously tracked material was removed.
Review existing tracked paths and history, third-party rights, credentials and the
exact diff independently before any publication. No remote action is performed.

- `Meshable/`: native and host source, tests and selected tools.
- `Meshable-Web/`: identical deployable website files; owner deploys separately.
- `.github/workflows/`: manual-only native compile proposal; owner authorization required.
- `REVIEW-SHA256SUMS.txt`: exact review payload checksums, not a signature.

From the extracted root verify `sha256sum -c REVIEW-SHA256SUMS.txt`, then from
`Meshable/` run `python tools/check_public_source.py` on Linux with CMake, a C++17
compiler, OpenSSL 3 development headers, Python 3.10+ and Node installed. This checks
host, website and executable manual examples, not the absent private handoff ledger.
Some retained code and legal notices point to engineering documents not exported here.
Before integrating into an existing clean local checkout, run the read-only
`python tools/review_public_overlay.py /absolute/checkout /absolute/review.zip --sha256 EXPECTED_SHA256`
from this extracted Meshable directory, using the independently obtained archive digest.
Review added, replaced, unchanged, conflicting and retained paths and the base commit;
no changes, deletion or publication are performed. Keep path-level output private.
See https://meshable.org/build-readiness for the owner approval and native build path.

For the native compile-only path use ESP-IDF 5.5.6, exact commit
`880a203ae603d08a94d06aa01e0d6761958e5e9e`, exported on a trusted device-free host.
Create three empty mode-700 evidence directories outside the source tree and run
`python tools/build_native_idf.py --preflight-only --evidence-dir FIRST_DIR`, then
`python tools/build_native_idf.py --evidence-dir SECOND_DIR` and the same command
with THIRD_DIR. Compare with `python tools/public_native_summary.py SECOND_DIR THIRD_DIR`.
Keep raw evidence private. The installer is locked; no device boot, RF or flashing.
See https://meshable.org and https://github.com/MichaelKappel/Meshable/issues/1.
'''.encode()
    result['REVIEW-SHA256SUMS.txt'] = ''.join(f'{digest(data)}  {name}\n' for name, data in sorted(result.items())).encode()
    return version, result


def write_review(output):
    version, files = payload()
    output = Path(output).resolve()
    if output.is_relative_to(ROOT) or not output.is_dir():
        raise ValueError('Use an existing directory outside source')
    path = output / f'Meshable-v{version}-Public-Source-Review.zip'
    with path.open('xb') as stream, ZipFile(stream, 'w', ZIP_DEFLATED) as archive:
        for name, data in sorted(files.items()):
            info = ZipInfo(name, package.entry_date(data))
            info.compress_type = ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)
    verify_review(path)
    return path


def verify_review(path):
    _, expected = payload()
    with ZipFile(path) as archive:
        if archive.testzip() is not None or archive.namelist() != sorted(expected):
            raise ValueError('Review archive inventory or CRC mismatch')
        if any(archive.read(name) != data for name, data in expected.items()):
            raise ValueError('Review archive payload changed')
    return len(expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--output', type=Path)
    group.add_argument('--verify', type=Path)
    args = parser.parse_args()
    if args.output:
        print(write_review(args.output))
    else:
        print(f'{verify_review(args.verify)} exact review members verified; publication not authorized')


if __name__ == '__main__':
    main()
