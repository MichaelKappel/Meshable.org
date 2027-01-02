"""The big picture: a map file for each continent, for devices and for people.

The files are in backend/continents, made by tools/make_continents.py from
Natural Earth, which is in the public domain. They are large and never change
between versions, so they are not part of DEPLOYMENT-ID.txt: this table says
what they are, and a file that is not exactly that is not given out.

Devices ask for them in the words they also use among themselves
(firmware/core/include/meshable/map/share.hpp):

    GET /maps/world/list            MESHABLE-MAPS 1, then: number bytes name
    GET /maps/world/map/N/Name      the file; Range: bytes=from- goes on there

And for people who put the card into a computer (v0.1.269):

    GET /maps/world/card/N/Name.zip the file in the folders it belongs in
"""
import re
import struct
import zlib
from hashlib import sha256
from pathlib import Path
from urllib.parse import quote, unquote

FOLDER = Path(__file__).resolve().parents[2] / 'continents'
PATH = '/maps/world'
# BEGIN CONTINENTS: written by tools/make_continents.py --publish
CONTINENTS = (
    ('North America', 'north-america.pmtiles', 18733038,
     '21cd33d34c0ad09eb909cb9159c5083fe1e737f3059bdc91a782d2375f0e044d'),
    ('South America', 'south-america.pmtiles', 5360881,
     '04aaa69519590cc7410206ba8a482f8623324a3696a6d18c595b644f5c909397'),
    ('Europe', 'europe.pmtiles', 12520517,
     '6baa72ff35063774ae1a8f66ae53442ee90a5f6c96264bb69d93184a13f4df55'),
    ('Africa', 'africa.pmtiles', 7353085,
     '4ae3fb95d29176493ce8cf07ad252e9eca7f49501c93497863f18abb9ece8636'),
    ('Asia', 'asia.pmtiles', 17555728,
     '317b1d5f0bdc15c27412e480fc696aa6a52e48f1c0b8f0372c71a2ea7996457c'),
    ('Oceania', 'oceania.pmtiles', 2976725,
     '7c5a39284038108ba89b6adcd42697ce036af4f2951cb4e89efb95ce7886d8f6'),
    ('Antarctica', 'antarctica.pmtiles', 1235425,
     'c06763ddea2562fa845c0acbbf1bdca883cd6c93b6f2b3e8c387eb477a25f61a'),
)
# END CONTINENTS
PIECE = 64 * 1024
_checked = {}


def file_of(entry):
    """The path of a file that is what the table says, else None. Read once."""
    name, file, size, digest = entry
    path = FOLDER / file
    try:
        if path.is_symlink() or not path.is_file():
            return None
        about = path.stat()
        key = (about.st_size, about.st_mtime_ns)
        if about.st_size != size:
            return None
        if _checked.get(file, (None, False))[0] != key:
            summed, crc = sha256(), 0
            with path.open('rb') as f:
                while piece := f.read(1 << 20):
                    summed.update(piece)
                    crc = zlib.crc32(piece, crc)
            _checked[file] = (key, summed.hexdigest() == digest, crc)
        return path if _checked[file][1] else None
    except OSError:
        return None


def available():
    """[(number, name, bytes, link)] of the files that are there."""
    return [(i, e[0], e[2], f'{PATH}/map/{i}/{quote(e[0])}.pmtiles') for i, e in enumerate(CONTINENTS) if file_of(e)]


def listing():
    return ('MESHABLE-MAPS 1\n' + ''.join(f'{i} {size} {name}\n' for i, name, size, _ in available())).encode('ascii')


def folders(entry):
    """What stands before and behind the file in a ZIP that is opened on a card.

    A map is packed already, so it is put in as it is.
    """
    name = f'MESHABLE/MAPS/{entry[0]}.pmtiles'.encode('ascii')
    size, crc = entry[2], _checked[entry[1]][2]
    about = (20, 0, 0, 0, 0x21, crc, size, size, len(name), 0)  # January 1, 1980
    before = struct.pack('<4s5H3I2H', b'PK\3\4', *about) + name
    listed = struct.pack('<4s6H3I5H2I', b'PK\1\2', 20, *about, 0, 0, 0, 0, 0) + name
    return before, listed + struct.pack('<4s4H2IH', b'PK\5\6', 0, 0, 1, 1, len(listed), len(before) + size, 0)


class Part:
    """`size` bytes of a file from `start`, a piece at a time."""

    def __init__(self, path, start, size, before=b'', after=b''):
        self.file, self.left = path.open('rb'), size
        self.before, self.after = before, after
        self.file.seek(start)

    def __iter__(self):
        return self

    def __next__(self):
        if self.before:
            piece, self.before = self.before, b''
            return piece
        piece = self.file.read(min(PIECE, self.left)) if self.left else b''
        if not piece and not self.left and self.after:
            piece, self.after = self.after, b''
            return piece
        if not piece:
            self.close()
            raise StopIteration
        self.left -= len(piece)
        return piece

    def close(self):
        self.file.close()


def respond(path, asked_range='', *, head=False):
    """(status, headers, body) for a path below PATH, or None: nothing there."""
    if path == PATH + '/list':
        data = listing()
        return '200 OK', [('Content-Type', 'text/plain; charset=utf-8'), ('Content-Length', str(len(data)))], [b'' if head else data]
    found = re.fullmatch(re.escape(PATH) + r'/(?:map|(card))/([0-9]{1,2})/([^/]{1,80})', path)
    if not found or int(found[2]) >= len(CONTINENTS):
        return None
    entry = CONTINENTS[int(found[2])]
    # A number alone could mean another map after a change; both have to fit.
    if unquote(found[3]).removesuffix('.zip' if found[1] else '.pmtiles').casefold() != entry[0].casefold():
        return None
    file = file_of(entry)
    if not file:
        return None
    if found[1]:
        before, after = folders(entry)
        return '200 OK', [('Content-Type', 'application/zip'), ('Content-Length', str(len(before) + entry[2] + len(after))),
                          ('Content-Disposition', f'attachment; filename="{entry[0]} for the card.zip"')], \
            [b''] if head else Part(file, 0, entry[2], before, after)
    size, start, end = entry[2], 0, entry[2] - 1
    headers = [('Content-Type', 'application/octet-stream'), ('Accept-Ranges', 'bytes'),
               ('Content-Disposition', f'attachment; filename="{entry[0]}.pmtiles"'), ('ETag', f'"{entry[3][:32]}"')]
    status = '200 OK'
    if asked_range:
        part = re.fullmatch(r'bytes=([0-9]{1,12})-([0-9]{0,12})', asked_range.strip())
        if part:  # anything else is answered with the whole file, as HTTP allows
            start = int(part[1])
            end = min(end, int(part[2])) if part[2] else end
            if start >= size or end < start:
                return ('416 Range Not Satisfiable', [('Content-Type', 'text/plain; charset=utf-8'), ('Content-Length', '0'),
                                                      ('Content-Range', f'bytes */{size}')], [b''])
            status = '206 Partial Content'
            headers.append(('Content-Range', f'bytes {start}-{end}/{size}'))
    headers.append(('Content-Length', str(end - start + 1)))
    return status, headers, [b''] if head else Part(file, start, end - start + 1)


def cards(escape):
    """For the page about maps: what there is to save."""
    rows = [f'<li><a class="button" href="{escape(link)}" data-continent="{escape(name)}" data-bytes="{size}">{escape(name)}</a> '
            f'<span class="small">{size / 1048576:.0f} MB · <a href="{PATH}/card/{i}/{quote(name)}.zip">ZIP for the card</a></span></li>'
            for i, name, size, link in sorted(available(), key=lambda a: a[1])]
    return '<ul class="continents">' + ''.join(rows) + '</ul>' if rows else '<p class="notice">The files are not on this server yet.</p>'
