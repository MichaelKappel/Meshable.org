"""Untrusted compile-candidate validation; never grants release approval."""
import hashlib
import json
import re
import struct

LIMIT = 16 * 1024 * 1024
NAMES = ('bootloader.bin', 'partition-table.bin', 'meshable_native_probe.bin')
CLASSIFICATION = 'compile-only; not approved for flashing'
# ESP-IDF's kinds of program partition, and the two sectors of its record.
FACTORY, OTA_0, RECORD_BYTES = 0x00, 0x10, 0x2000


def unique(pairs):
    obj = {}
    for k, v in pairs:
        if k in obj:
            raise ValueError('Duplicate JSON key')
        obj[k] = v
    return obj


def validate_image(data):
    """Bounded unsigned ESP32-S3 image envelope, not executable or silicon validation."""
    if not 24 <= len(data) <= LIMIT or data[0] != 0xe9 or data[12:14] != b'\x09\x00':
        raise ValueError('Invalid ESP32-S3 image header')
    if not 1 <= data[1] <= 16 or data[2] > 3 or data[3] >> 4 > 7 or data[3] & 15 not in (0, 1, 2, 15) or data[23] not in (0, 1):
        raise ValueError('Invalid image header fields')
    cursor, checksum = 24, 0xef
    for _ in range(data[1]):
        if cursor + 8 > len(data):
            raise ValueError('Truncated segment header')
        address, size = struct.unpack_from('<II', data, cursor)
        cursor += 8
        if size % 4 or size > len(data) - cursor or address + size > 2**32:
            raise ValueError('Invalid segment extent')
        for value in memoryview(data)[cursor:cursor + size]:
            checksum ^= value
        cursor += size
    footer = cursor | 15
    end = footer + 1
    if len(data) != end + 32 * data[23] or any(data[cursor:footer]) or data[footer] != checksum:
        raise ValueError('Invalid image padding, checksum or trailing bytes')
    if data[23] and hashlib.sha256(memoryview(data)[:end]).digest() != data[end:]:
        raise ValueError('Invalid appended image SHA-256')
    return bool(data[23])


def program_name(data):
    """The version and name an ESP-IDF image gives itself (esp_app_desc_t), or two empty strings."""
    if len(data) < 288 or data[32:36] != b'\x32\x54\xcd\xab':
        return '', ''
    return tuple(data[at:at+32].split(b'\0')[0].decode('ascii', 'replace') for at in (48, 80))


def program_places(data, table_offset):
    """Where programs go: ([(offset, size), ...], record). One place, as up to
    v0.1.256, or two of the same size with ESP-IDF's record of which one starts
    (offset, size). A fresh installation writes the first place."""
    if not data or len(data) > 4096 or len(data) % 32:
        raise ValueError('Invalid partition table length')
    spans, programs, records = [], {}, []
    ended = False
    for i in range(0, len(data), 32):
        entry = data[i:i+32]
        if entry == b'\xff'*32:
            ended = True
            if data[i:] != b'\xff'*(len(data)-i):
                raise ValueError('Unexpected partition tail')
            break
        if entry[:2] == b'\xeb\xeb':
            if entry[2:16] != b'\xff'*14 or hashlib.md5(data[:i]).digest() != entry[16:]:
                raise ValueError('Partition table MD5 mismatch')
            if data[i+32:] != b'\xff'*(len(data)-i-32):
                raise ValueError('Unexpected partition MD5 tail')
            ended = True
            break
        magic, typ, subtype, offset, size = struct.unpack_from('<HBBII', entry)
        if magic != 0x50aa or not size or offset % 4096 or size % 4096 or offset < table_offset+4096 or offset+size > LIMIT:
            raise ValueError('Invalid partition extent')
        if typ == 0:
            if offset % 65536:
                raise ValueError('Unaligned app partition')
            if subtype in programs:
                raise ValueError('Two program places of the same kind')
            programs[subtype] = (offset, size)
        elif typ == 1 and subtype == 0:
            records.append((offset, size))
        spans.append((offset, offset+size))
    spans.sort()
    if not ended or any(a[1] > b[0] for a, b in zip(spans, spans[1:])):
        raise ValueError('Expected a complete nonoverlapping table')
    if list(programs) == [FACTORY] and not records:
        return [programs[FACTORY]], None
    if sorted(programs) != [OTA_0, OTA_0+1] or programs[OTA_0][1] != programs[OTA_0+1][1] or len(records) != 1 or records[0][1] != RECORD_BYTES:
        raise ValueError('Expected one program place, or two of the same size and their record')
    return [programs[OTA_0], programs[OTA_0+1]], records[0]


def plan_parts(plan):
    def keys(obj, expected):
        return isinstance(obj, dict) and set(obj) == set(expected.split())
    if not keys(plan, 'schema classification device chip flash_bytes settings parts') or type(plan['schema']) is not int or plan['schema'] != 1 or plan['classification'] != CLASSIFICATION or plan['device'] not in ('lilygo-tlora-pager-lr1121','lilygo-t-deck-plus-915') or plan['chip'] != 'ESP32-S3' or plan['flash_bytes'] != LIMIT:
        raise ValueError('Invalid compile-only candidate plan')
    s = plan['settings']
    if not keys(s, 'flash_mode flash_size flash_freq') or s['flash_size'] != '16MB' or s['flash_mode'] not in ('qio','qout','dio','dout') or s['flash_freq'] not in ('20m','26m','40m','80m'):
        raise ValueError('Invalid flash settings')
    parts = plan['parts']
    if not isinstance(parts,list) or len(parts) != 3:
        raise ValueError('Three parts required')
    end = 0
    for name,p in zip(NAMES,parts):
        if not keys(p,'file offset bytes sha256') or p['file'] != name or type(p['offset']) is not int or type(p['bytes']) is not int or p['offset'] < end or p['offset'] % 4096 or not 0 < p['bytes'] <= LIMIT or p['offset']+p['bytes'] > LIMIT or not isinstance(p['sha256'],str) or not re.fullmatch('[a-f0-9]{64}',p['sha256']):
            raise ValueError('Invalid part or overlapping flash region')
        end = (p['offset']+p['bytes']+4095)//4096*4096
    if parts[0]['offset'] != 0 or parts[1]['bytes'] > 4096 or parts[2]['offset'] % 65536:
        raise ValueError('Unexpected native layout')
    return parts


def unpack_candidate(raw):
    if len(raw)<4:
        raise ValueError('Missing plan')
    length = int.from_bytes(raw[:4], 'big')
    if not 0 < length <= 65536 or len(raw)<4+length:
        raise ValueError('Invalid plan length')
    plan = json.loads(raw[4:4+length].decode('utf-8'), object_pairs_hook=unique)
    parts = plan_parts(plan)
    cursor = 4+length
    files = {}
    for p in parts:
        data = raw[cursor:cursor+p['bytes']]; cursor += p['bytes']
        if len(data)!=p['bytes'] or hashlib.sha256(data).hexdigest()!=p['sha256']:
            raise ValueError('File size or SHA-256 mismatch')
        if p['file'] != NAMES[1]:
            validate_image(data)
        files[p['file']] = data
    if cursor != len(raw):
        raise ValueError('Unexpected upload tail')
    offset, size = program_places(files[NAMES[1]],parts[1]['offset'])[0][0]
    if offset != parts[2]['offset'] or parts[2]['bytes'] > size:
        raise ValueError('Application outside its partition')
    return plan, files
