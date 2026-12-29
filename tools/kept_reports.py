"""What the checks of the owner's research reports have in common (v0.1.262).

The reports are kept byte for byte. A check says that they are the received
bytes and that the records name them; never that a report is right. The
*_research.py files say which reports there are and what stands about them.
"""
import base64
import hashlib
import re

FIGURE = rb'^\[image\d+\]: <data:image/png;base64,'
HEADING = re.compile(rb'^#{1,6} +')
IMAGE = re.compile(rb'\[image(\d+)\]: <data:image/([^;]+);base64,([A-Za-z0-9+/=]+)>')
SPANS = 'ID\tFirst line\tLast line\tExact span SHA256\tHeading'
FIGURES = 'ID\tLine\tMedia type\tDecoded bytes\tSHA256 of decoded image'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def figures(data):
    return len(re.findall(FIGURE, data, re.M))


def inventory(root, folder, names, what):
    """The paths of exactly these files; raises when there are others."""
    folder = root/folder
    paths = {folder/name for name in names}
    if folder.is_symlink() or not folder.is_dir() or set(folder.iterdir()) != paths:
        raise ValueError(what+' original inventory mismatch')
    return paths


def original(root, path, what, size=None, sha=None):
    """Its bytes, which must be the received ones where these are known."""
    if path.is_symlink() or not path.is_file() or not path.resolve().is_relative_to(root.resolve()):
        raise ValueError(f'Unsafe {what} original: {path.name}')
    data = path.read_bytes()
    if sha is not None and (len(data) != size or digest(data) != sha):
        raise ValueError(f'{what} original bytes changed: {path.name}')
    return data


def verify_table(root, folder, intake, originals, what):
    """Files and rows of (ID, name, size, figures, SHA-256): each original as
    received, and named by one row of its intake. Returns {ID: (path, bytes)}."""
    inventory(root, folder, [row[1] for row in originals], what)
    text = (root/intake).read_text(encoding='utf-8')
    found = {}
    for rid, name, size, count, sha in originals:
        path = root/folder/name
        data = original(root, path, what, int(size), sha)
        if figures(data) != int(count):
            raise ValueError(f'{what} original bytes changed: {name}')
        if text.count(f'| {rid} | {name} | {size} | {count} | `{sha}` |') != 1:
            raise ValueError(f'{what} intake row missing or duplicate: {rid}')
        found[rid] = path, data
    return found


def heading_spans(data):
    """(first line, last line, exact bytes, heading) of every section."""
    lines = data.splitlines(keepends=True)
    starts = [i for i, line in enumerate(lines) if HEADING.match(line)]
    if not starts or starts[0] != 0:
        raise ValueError('Report without an initial heading')
    return [(a+1, b, b''.join(lines[a:b]), lines[a].decode('utf-8').strip())
            for a, b in zip(starts, starts[1:]+[len(lines)])]


def ledgers(root, folder, originals, what):
    """Paths, rows of the manifest, and the ledgers of sections and figures, for
    originals of (ID, name, size, headings, figures, SHA-256)."""
    from urllib.parse import quote
    paths = inventory(root, folder, [row[1] for row in originals], what)
    rows, spans, images = [], [SPANS], [FIGURES]
    for rid, name, size, count, image_count, sha in originals:
        data = original(root, root/folder/name, what, size, sha)
        sections = heading_spans(data)
        if len(sections) != count:
            raise ValueError(what+' heading count mismatch')
        spans += [f'{rid}-S{i:03}\t{a}\t{b}\t{digest(body)}\t{title}' for i, (a, b, body, title) in enumerate(sections, 1)]
        seen = set()
        for number, line in enumerate(data.splitlines(), 1):
            match = IMAGE.fullmatch(line)
            if not match:
                continue
            if match[1] in seen:
                raise ValueError('Duplicate image reference')
            seen.add(match[1])
            image = base64.b64decode(match[3], validate=True)
            images.append(f'{rid}-F{match[1].decode()}\t{number}\t{match[2].decode()}\t{len(image)}\t{digest(image)}')
        if len(seen) != image_count:
            raise ValueError(what+' embedded figure count mismatch')
        rows.append(f'| {rid} | [{name}]({folder.name}/{quote(name)}) | {size} | {count} | {image_count} | `{sha}` |')
    return paths, rows, spans, images


def verify_ledgers(base, manifest, row, rows, listed, what):
    """The manifest's rows and each ledger file are what the originals give."""
    if re.findall(row, (base/manifest).read_text(encoding='utf-8'), re.M) != rows:
        raise ValueError(what+' manifest mismatch')
    for name, values in listed:
        if (base/name).read_text(encoding='utf-8') != '\n'.join(values)+'\n':
            raise ValueError(f'{what} ledger mismatch: {name}')


def own_block(text, heading, stem, what):
    """What stands under this heading, which a record must have once."""
    if text.count(heading+'\n') != 1:
        raise ValueError(f'{what} heading missing or duplicate: {stem}')
    return text.split(heading+'\n', 1)[1].split('\n## ', 1)[0].splitlines()


def verify_routes(root, expected, pattern, heading, what):
    """Every reviewed section stands once, in its owning record under `heading`.
    `expected`: {ID: (record, line)}; `pattern` finds the ID in a line."""
    found = set()
    for path in (root/'.uai').glob('*.uai'):
        text = path.read_text(encoding='utf-8')
        for line in text.splitlines():
            match = pattern.match(line)
            if not match:
                continue
            if match[1] in found or expected.get(match[1]) != (path.stem, line):
                raise ValueError(f'{what} changed, duplicate or misplaced: {match[1]}')
            found.add(match[1])
        own = [line for owner, line in expected.values() if owner == path.stem]
        if own:
            block = own_block(text, heading, path.stem, what)
            if any(line not in block for line in own):
                raise ValueError(f'{what} outside its section: {path.stem}')
    if found != set(expected):
        raise ValueError(f'{what} missing: '+', '.join(sorted(set(expected)-found)))


def verify_crosswalk(registry, heading, row, expected, what):
    """The registry's rows are these, in this order, under this heading."""
    block = own_block(registry, heading, 'registry', what+' crosswalk')
    actual = re.findall(row, registry, re.M)
    if actual != list(expected) or any(line not in block for line in actual):
        raise ValueError(what+' crosswalk differs from the ledger')


def known_collision(data, match, name, known):
    """Whether a finding of the secret scan is one of the reviewed accidents
    inside a preserved picture, by the digests of the original, the picture's
    line and the match. Never a new token, a changed original or another place."""
    end = data.find(b'\n', match.end())
    line = data[data.rfind(b'\n', 0, match.start())+1:end if end >= 0 else len(data)].rstrip(b'\r')
    return bool(IMAGE.fullmatch(line)) and (name, digest(data), digest(line), digest(match.group())) in known
