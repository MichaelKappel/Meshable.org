"""Publish or check the device screenshots shown on the website.

The images come from the screen gallery (tools/ui_gallery, the shipped
renderer and theme on simulated devices), never from hand drawing. --write
regenerates them; --check (CTest ui_screens_published) fails when a committed
image no longer matches what the firmware draws, pixel for pixel.

    python tools/ui_screens.py --gallery build/meshable_ui_gallery --write
    python tools/ui_screens.py --gallery build/meshable_ui_gallery --check
"""
import argparse
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STATIC = ROOT / 'backend/app/static'
# gallery name -> published name (backend/app/static, listed in http.py)
SCREENS = (
    ('pager-01-welcome', 'screen-pager-welcome.png'),
    ('pager-10-home-unread', 'screen-pager-contacts.png'),
    ('pager-11-chat', 'screen-pager-chat.png'),
    ('pager-07-pair-code', 'screen-pager-pairing.png'),
    ('pager-12-network', 'screen-pager-network.png'),
    ('pager-15-channel', 'screen-pager-passed-on.png'),
    ('pager-31-unreadable', 'screen-pager-unreadable.png'),
    ('pager-32-code', 'screen-pager-code.png'),
    ('deck-32-code', 'screen-deck-code.png'),
    ('deck-12-network', 'screen-deck-network.png'),
    ('pager-22-sound', 'screen-pager-sound.png'),
    ('pager-23-private', 'screen-pager-private.png'),
    ('pager-25-invite', 'screen-pager-invite.png'),
    ('pager-00-device-tools-home', 'screen-pager-device-tools.png'),
    ('deck-10-home-unread', 'screen-deck-contacts.png'),
    ('deck-11-chat', 'screen-deck-chat.png'),
    ('deck-22-sound', 'screen-deck-sound.png'),
    ('deck-28-join', 'screen-deck-join.png'),
    ('deck-29-private-chat', 'screen-deck-private-chat.png'),
    ('pager-35-way', 'screen-pager-way.png'),
    ('deck-35-way', 'screen-deck-way.png'),
    ('pager-38-private-channel', 'screen-pager-channel.png'),
    ('deck-41-channel-invitation', 'screen-deck-channel-invitation.png'),
    ('deck-46-kept', 'screen-deck-kept.png'),
    ('pager-49-delete', 'screen-pager-delete.png'),
    ('pager-50-time', 'screen-pager-time.png'),
    ('pager-51-time-zone', 'screen-pager-time-zone.png'),
    ('deck-53-days', 'screen-deck-days.png'),
    ('pager-54-check', 'screen-pager-check.png'),
    ('pager-57-check-keys', 'screen-pager-check-keys.png'),
    ('deck-58-check-touch', 'screen-deck-check-touch.png'),
    ('pager-63-places', 'screen-pager-places.png'),
    ('pager-67-sharing', 'screen-pager-sharing.png'),
    ('deck-68-person', 'screen-deck-person.png'),
    ('pager-78-map-points', 'screen-pager-map.png'),
    ('deck-78-map-points', 'screen-deck-map.png'),
    ('deck-76-places-points', 'screen-deck-places.png'),
    ('pager-73-point-name', 'screen-pager-point.png'),
    ('pager-83-map-giving', 'screen-pager-map-giving.png'),
    ('pager-80-maps', 'screen-pager-maps.png'),
    ('deck-86-map-coming', 'screen-deck-map-coming.png'),
    ('pager-96-continent', 'screen-pager-map-continent.png'),
    ('pager-98-missing', 'screen-pager-map-missing.png'),
    ('deck-102-streets', 'screen-deck-streets.png'),
    ('pager-102-streets', 'screen-pager-streets.png'),
    ('deck-99-streets-coming', 'screen-deck-streets-coming.png'),
    ('pager-108-route-tracked', 'screen-pager-route.png'),
    ('deck-110-route-back', 'screen-deck-route-back.png'),
    ('pager-111-route-back-map', 'screen-pager-route-map.png'),
    ('deck-112-route-astray-map', 'screen-deck-route-astray.png'),
    ('pager-117-map-asked', 'screen-pager-map-asked.png'),
    ('deck-118-map-for-them', 'screen-deck-map-for-them.png'),
    ('pager-120-path-choose', 'screen-pager-path-choose.png'),
    ('deck-123-path-person', 'screen-deck-path-person.png'),
    ('pager-124-path-map', 'screen-pager-path-map.png'),
    ('pager-126-tracker-found', 'screen-pager-tracker-found.png'),
    ('pager-127-tracker-setup', 'screen-pager-tracker-setup.png'),
    ('deck-128-tracker', 'screen-deck-tracker.png'),
    ('deck-129-tracker-map', 'screen-deck-tracker-map.png'),
    ('pager-137-tracker-find', 'screen-pager-tracker-find.png'),
    ('pager-138-tracker-help', 'screen-pager-tracker-help.png'),
    ('pager-145-tracker-alarm', 'screen-pager-tracker-alarm.png'),
    ('pager-146-tracker-day', 'screen-pager-tracker-day.png'),
    ('pager-144-home-news', 'screen-pager-home-news.png'),
    ('pager-139-off', 'screen-pager-off.png'),
    ('pager-142-off-cable', 'screen-pager-off-cable.png'),
    ('deck-139-off', 'screen-deck-off.png'),
)


def read_png(data):
    """(width, height, raw RGB rows without filter bytes) for 8-bit RGB PNGs with filter 0."""
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('Not a PNG')
    pos, idat, size = 8, b'', None
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if (depth, colour, interlace) != (8, 2, 0):
                raise ValueError('Unexpected PNG format')
            size = (w, h)
        elif kind == b'IDAT':
            idat += body
        pos += 12 + n
    if not size:
        raise ValueError('No PNG header')
    raw, stride = zlib.decompress(idat), size[0] * 3 + 1
    if len(raw) != stride * size[1] or any(raw[y * stride] for y in range(size[1])):
        raise ValueError('Unexpected PNG rows')
    return size[0], size[1], b''.join(raw[y * stride + 1:(y + 1) * stride] for y in range(size[1]))


def write_png(width, height, rgb):
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    stride = width * 3
    rows = b''.join(b'\x00' + rgb[y * stride:(y + 1) * stride] for y in range(height))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def render(gallery):
    out = Path(tempfile.mkdtemp())
    subprocess.run([str(gallery), str(out), '1'], check=True, stdout=subprocess.DEVNULL)
    return {name: read_png((out / f'{name}.png').read_bytes()) for name, _ in SCREENS}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--gallery', type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--write', action='store_true')
    mode.add_argument('--check', action='store_true')
    args = parser.parse_args()
    from package import website_rules  # the website's own list
    if sorted('app/static/' + published for _, published in SCREENS) != sorted(website_rules().SCREEN_ASSETS):
        sys.exit('The pictures named here and in backend/app/deployment.py are not the same.')
    fresh = render(args.gallery)
    stale = []
    for name, published in SCREENS:
        path = STATIC / published
        if args.write:
            path.write_bytes(write_png(*fresh[name]))
        elif not path.is_file() or read_png(path.read_bytes()) != fresh[name]:
            stale.append(published)
    if stale:
        sys.exit('Website screenshots differ from the renderer: ' + ', '.join(stale) +
                 '. Review the gallery, then run tools/ui_screens.py --write.')
    print(f'{len(SCREENS)} website screenshots', 'written' if args.write else 'match the renderer')


if __name__ == '__main__':
    main()
