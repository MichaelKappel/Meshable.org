"""Owner-invoked read-only deployment preflight. No extraction, install or HTTP action."""
import fcntl
import hashlib
import io
import json
import os
from pathlib import Path
import re
import stat
from zipfile import ZipFile, ZIP_STORED, ZIP_DEFLATED

from hosted_native_paths import checked_directory, hosted_base
from package import SOURCE_DIRS, SOURCE_FIXED, SOURCE_SUFFIXES, BRAND_ASSETS, PRIVATE_SOURCE, check_public_root_name

HEX = re.compile(r'[0-9a-f]{64}')
VERSION = re.compile(r'(?:0|[1-9][0-9]{0,8})(?:\.(?:0|[1-9][0-9]{0,8})){2}')
ARCHIVE_LIMIT = 64 * 1024**2
ENTRY_LIMIT = 16 * 1024**2
TOTAL_LIMIT = 256 * 1024**2
COUNT_LIMIT = 10000


class Blocked(ValueError):
    """Fixed, non-sensitive reason code suitable for owner output."""


def require(ok, reason):
    if not ok:
        raise Blocked(reason)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_private(path, limit):
    # Open without following a symlink, check the actual open object, and bound reads.
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, 'rb') as f:
        a = os.fstat(f.fileno())
        require(stat.S_ISREG(a.st_mode) and a.st_uid == os.geteuid() and a.st_nlink == 1
                and stat.S_IMODE(a.st_mode) == 0o600 and 0 < a.st_size <= limit, 'unsafe_inbox_file')
        data = f.read(limit + 1)
        b = os.fstat(f.fileno())
        require(len(data) == a.st_size and (a.st_size, a.st_mtime_ns, a.st_ctime_ns) ==
                (b.st_size, b.st_mtime_ns, b.st_ctime_ns), 'inbox_file_changed')
    return data


def valid_source(name):
    parts = name.split('/')
    require(len(name) <= 512 and all(p and p not in ('.', '..') and not any(ord(c) < 32 or c in ':\\' or ord(c) == 127 for c in p) for p in parts), 'unsafe_archive_path')
    restricted = {'meshable-private', 'meshable-diagnostics', 'admin-access.txt', 'query-reviewed.txt', '.git', '__pycache__', '.venv', '.pytest_cache', '.pio', 'build', 'exports'}
    require(not any(p.casefold() in restricted or '.private' in p.casefold() or p.casefold().startswith(('.access-', 'meshable-probe-')) for p in parts)
            and name.casefold() != PRIVATE_SOURCE.casefold(), 'restricted_archive_path')
    try: check_public_root_name(name)
    except ValueError: raise Blocked('restricted_archive_path') from None
    p = Path(name)
    allowed = name in SOURCE_FIXED or name in {'backend/' + n for n in BRAND_ASSETS} or (
        parts[0] in SOURCE_DIRS and len(parts) > 1 and (p.suffix in SOURCE_SUFFIXES or p.name == '.gitkeep' or name in ('firmware/native-idf/sdkconfig.defaults','firmware/native-idf/sdkconfig.deck')))
    require(allowed, 'unreviewed_archive_path')
    require(parts[0] != 'agent-file-handoff' or p.name == '.gitkeep', 'nonempty_intake_not_admitted')
    return parts


def parse_sums(raw, version):
    prefix = f'Meshable-v{version}-'
    allowed = {prefix + s for s in ('Part-1-of-2.zip', 'Part-2-of-2.zip', 'Combined-File-Manifest.tsv', 'Suggested-Next-Prompt.md', 'Verification.md', 'Deploy.py')}
    rows = {}
    for line in raw.decode('ascii').splitlines():
        m = re.fullmatch(r'([0-9a-f]{64}) [ *](\S+)', line)
        require(m and m[2] in allowed and m[2] not in rows, 'invalid_or_mixed_checksum_list')
        rows[m[2]] = m[1]
    mandatory = [prefix + s for s in ('Part-1-of-2.zip', 'Part-2-of-2.zip', 'Combined-File-Manifest.tsv')]
    require(all(n in rows for n in mandatory) and rows[mandatory[0]] != rows[mandatory[1]], 'missing_distinct_release_parts')
    return rows, mandatory


def parse_inventory(raw):
    lines = raw.decode('utf-8').splitlines()
    require(lines and lines[0] == 'sha256\tpart\troot_relative_path' and 1 < len(lines) <= COUNT_LIMIT + 1, 'invalid_combined_manifest')
    rows = {}
    for line in lines[1:]:
        row = line.split('\t')
        require(len(row) == 3 and HEX.fullmatch(row[0]) and row[1] in ('1','2') and row[2] not in rows, 'invalid_combined_manifest')
        valid_source(row[2]); rows[row[2]] = (row[0], int(row[1]))
    return rows


def inspect_archives(archives, inventory):
    seen, prefixes, dirs, hashes, special = set(), {}, set(), {}, {}
    total = 0
    wanted = {'.htaccess','backend/.htaccess','backend/DEPLOYMENT-ID.txt','backend/app/interfaces/http.py','CMakeLists.txt'}
    for part, raw in enumerate(archives, 1):
        with ZipFile(io.BytesIO(raw)) as z:
            require(0 < len(z.infolist()) <= COUNT_LIMIT, 'archive_entry_count')
            for x in z.infolist():
                name = x.filename; parts = valid_source(name)
                require(x.orig_filename == name and not x.flag_bits & 1 and x.compress_type in (ZIP_STORED,ZIP_DEFLATED)
                        and stat.S_ISREG(x.external_attr >> 16) and 0 <= x.file_size <= ENTRY_LIMIT, 'unsupported_archive_entry')
                total += x.file_size
                require(total <= TOTAL_LIMIT and len(seen) < COUNT_LIMIT and name not in seen and name not in dirs, 'archive_expansion_or_overlap')
                for i in range(1,len(parts)+1):
                    prefix = '/'.join(parts[:i])
                    require(prefixes.setdefault(prefix.casefold(),prefix)==prefix, 'case_colliding_archive_paths')
                    if i<len(parts):
                        require(prefix not in seen, 'archive_file_directory_conflict'); dirs.add(prefix)
                seen.add(name)
                require(name in inventory and inventory[name][1] == part, 'archive_inventory_mismatch')
                data = z.read(x)  # also validates CRC; no extraction
                require(len(data) == x.file_size and digest(data) == inventory[name][0], 'archive_member_digest_mismatch')
                require(parts[0] != 'agent-file-handoff' or not data, 'nonempty_intake_not_admitted')
                require(not data.startswith((b'PK\x03\x04',b'PK\x05\x06',b'PK\x07\x08')), 'nested_archive_content')
                hashes[name] = inventory[name][0]
                if name in wanted: special[name] = data
    require(seen == set(inventory) and wanted <= seen and {'AGENTS.md','README.md','HANDOFF-PROMPT.md','passenger_wsgi.py','backend/passenger_wsgi.py','.uai/index.uai','.uai/totem.uai','.uai/taboo.uai','.uai/talisman.uai','.uai/next-recursive-prompt.uai','docs/long-term-memory/index.md'} <= seen, 'archive_inventory_mismatch')
    return hashes, special


def destination_counts(root, hashes):
    unchanged = changed = new = 0
    for name, expected in sorted(hashes.items()):
        target = root
        for i, part in enumerate(name.split('/')):
            target = target / part
            if not os.path.lexists(target): break
            st = target.lstat()
            final = i == len(name.split('/'))-1
            require((stat.S_ISREG(st.st_mode) and st.st_nlink==1 if final else stat.S_ISDIR(st.st_mode))
                    and st.st_uid == os.geteuid() and not st.st_mode & 0o022, 'unsafe_destination')
        else:
            if name in ('.htaccess','backend/.htaccess'): continue
            if target.stat().st_size <= ENTRY_LIMIT and digest(target.read_bytes()) == expected: unchanged += 1
            else: changed += 1
            continue
        new += 1
    return {'unchanged': unchanged, 'would_replace': changed, 'would_add': new, 'preserved_guards': 2}


def plan_locked(root, version, expected_sums):
    """Internal snapshot; caller must hold the shared hosted-native lock."""
    from app.deployment import verify, guard_content, FIXED, SUFFIXES, ROOT_LOADER_SHA256, BRAND_ASSETS as WEB_ASSETS
    require(VERSION.fullmatch(version) and HEX.fullmatch(expected_sums), 'invalid_release_reference')
    root = checked_directory(root, private=False)
    inbox = checked_directory(root/'meshable-private'/'update-inbox')
    current = verify(checked_directory(root/'backend', private=False), host_overlay=True)
    require(tuple(map(int,version.split('.'))) > tuple(map(int,current['project_version'].split('.'))), 'target_not_newer')
    prefix = f'Meshable-v{version}-'
    raw = read_private(inbox/(prefix+'SHA256SUMS.txt'),16384)
    require(digest(raw)==expected_sums, 'checksum_list_identity_mismatch')
    sums, names = parse_sums(raw,version)
    files = [read_private(inbox/n, ARCHIVE_LIMIT if i<2 else 4*1024**2) for i,n in enumerate(names)]
    require(all(digest(data)==sums[n] for n,data in zip(names,files)), 'release_file_digest_mismatch')
    hashes, special = inspect_archives(files[:2],parse_inventory(files[2]))
    for n in ('.htaccess','backend/.htaccess'):
        require(guard_content(root/n)[0]==special[n], 'portable_guard_change_requires_review')
    require(hashes['passenger_wsgi.py']==ROOT_LOADER_SHA256, 'root_loader_change_requires_review')
    require(all(n.split('/')[1] in (*FIXED,'DEPLOYMENT-ID.txt') for n in hashes if n.startswith('backend/') and n.count('/')==1), 'new_backend_entry_requires_review')
    target = json.loads(special['backend/DEPLOYMENT-ID.txt'])
    # Check the exact declared website files, plus the complete known app inventory.
    # A new backend entrypoint/schema requires review by a newer preflight tool.
    prospective = {n.removeprefix('backend/'):h for n,h in hashes.items() if n.startswith('backend/') and (
        n.removeprefix('backend/') in FIXED or (n.startswith('backend/app/') and (Path(n).suffix in SUFFIXES or n.removeprefix('backend/') in WEB_ASSETS)))}
    require(set(FIXED)<=set(prospective) and set(target)=={'schema','project_version','build_id','files'} and target['schema']==1
            and target['project_version']==version and target['files']==prospective and target['build_id']==digest(json.dumps(prospective,sort_keys=True,separators=(',',':')).encode('ascii')), 'target_website_identity_mismatch')
    require(re.search(rb'^SOURCE_VERSION = "'+re.escape(version.encode('ascii'))+rb'"$',special['backend/app/interfaces/http.py'],re.M)
            and re.search(rb'\bVERSION\s+'+re.escape(version.encode('ascii'))+rb'\b',special['CMakeLists.txt']), 'target_version_mismatch')
    # Do not silently keep removed website modules or assets in an overlay.
    require(set(current['files'])<=set(prospective), 'retired_website_files_require_review')
    plan = destination_counts(root,hashes)
    for name in ('.uai/totem.uai','.uai/taboo.uai','.uai/talisman.uai'):
        require((root/name).is_file() and (root/name).stat().st_size<=ENTRY_LIMIT and digest((root/name).read_bytes())==hashes[name], 'protected_anchor_change_requires_review')
    require(hashes['.uai/next-recursive-prompt.uai']==hashes['HANDOFF-PROMPT.md'], 'target_prompt_not_synchronized')
    result = {'state':'update-preflight-complete','current_version':current['project_version'],'target_version':version,'target_build_id':target['build_id'],
            'verified_files':len(hashes),'plan':plan,'update_applied':False,'build_authorized':False,'flashing_enabled':False,
            'limitations':'Read-only snapshot; no install, rollback, source authenticity, live HTTP or complete extra-file audit. Revalidate under lock before any separately authorized update.'}
    return result, hashes, files[:2]


def preflight(root, version, expected_sums):
    root = checked_directory(root, private=False)
    base = hosted_base(root)
    fd = os.open(base, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        require(not os.path.lexists(root/'meshable-private'/'update-transaction'), 'update_transaction_pending')
        return plan_locked(root, version, expected_sums)[0]
    finally: os.close(fd)
