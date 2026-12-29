"""Strict private bundle revalidation and detached Ed25519 review, not release approval."""
import hashlib
import io
import json
import re
import stat
import struct
import os
import subprocess
import tempfile
from pathlib import Path
from zipfile import ZipFile, ZIP_STORED, BadZipFile
from app.domain import strict_json
from app.domain.flash_validation import LIMIT, NAMES, unpack_candidate

MAX_BUNDLE = LIMIT + 131072
MAX_REVIEW = 8192
# RFC 8410 SubjectPublicKeyInfo for a raw 32-byte Ed25519 public key.
ED25519_PREFIX = bytes.fromhex('302a300506032b6570032100')
PURPOSE = 'compile-only integrity review; not approved for flashing'


def bounded_file(path, limit):
    flags = os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_NONBLOCK', 0)
    if path.is_symlink():
        raise ValueError('Symlink refused')
    with os.fdopen(os.open(path, flags), 'rb') as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= limit:
            raise ValueError('Invalid file size/type')
        data = stream.read(limit + 1)
        if len(data) != info.st_size or len(data) > limit:
            raise ValueError('File changed during read')
    return data


def inspect_bundle(raw):
    if not 0 < len(raw) <= MAX_BUNDLE:
        raise ValueError('Invalid bundle size')
    # zipfile accepts some truncated comments and trailing bytes. Require a complete
    # single-disk non-ZIP64 directory and exact end record for this bounded format.
    end=raw.rfind(b'PK\x05\x06',max(0,len(raw)-65557))
    if end<0 or end+22>len(raw):
        raise ValueError('Missing complete ZIP end record')
    disk,central_disk,on_disk,total,size,offset,comment=struct.unpack_from('<4H2IH',raw,end+4)
    if disk or central_disk or on_disk!=4 or total!=4 or offset+size!=end or end+22+comment!=len(raw):
        raise ValueError('Unexpected ZIP directory or incomplete tail')
    expected = ('flash-plan.json', *NAMES)
    try:
        with ZipFile(io.BytesIO(raw)) as archive:
            infos = archive.infolist()
            if len(infos) != 4 or set(i.filename for i in infos) != set(expected):
                raise ValueError('Unexpected or duplicate ZIP member')
            if any(i.compress_type != ZIP_STORED or i.flag_bits & 1 or i.file_size != i.compress_size or not 0 < i.file_size <= (65536 if i.filename == expected[0] else LIMIT) for i in infos):
                raise ValueError('Unexpected ZIP encoding or extent')
            if sum(i.file_size for i in infos) > LIMIT+65536:
                raise ValueError('Bundle too large')
            plan_bytes = archive.read(expected[0])
            plan, _ = unpack_candidate(len(plan_bytes).to_bytes(4,'big')+plan_bytes+b''.join(archive.read(n) for n in NAMES))
    except (BadZipFile, RuntimeError, NotImplementedError, EOFError) as exc:
        raise ValueError('Malformed ZIP') from exc
    return {'sha256':hashlib.sha256(raw).hexdigest(), 'bytes':len(raw), 'plan':plan}


def payload(details):
    return {'schema':1,'purpose':PURPOSE,'bundle_sha256':details['sha256'],'bundle_bytes':details['bytes'],'device':details['plan']['device']}


def canonical(obj):
    return json.dumps(obj,sort_keys=True,separators=(',',':'),ensure_ascii=True).encode('ascii')


def key_bytes(path):
    key = bounded_file(path, 44)
    if len(key)!=44 or not key.startswith(ED25519_PREFIX):
        raise ValueError('Expected Ed25519 DER public key')
    return key


def verify_review(raw, details, public_key):
    if not 0<len(raw)<=MAX_REVIEW:
        raise ValueError('Invalid review size')
    envelope=strict_json.loads(raw.decode('utf-8'))
    if not isinstance(envelope,dict) or set(envelope)!={'payload','signature'} or canonical(envelope['payload'])!=canonical(payload(details)):
        raise ValueError('Review does not bind this exact bundle')
    sig=envelope['signature']
    if not isinstance(sig,str) or not re.fullmatch('[a-f0-9]{128}',sig):
        raise ValueError('Invalid Ed25519 signature encoding')
    key=key_bytes(public_key)
    with tempfile.TemporaryDirectory(prefix='meshable-review-') as directory:
        base=Path(directory)
        for name,data in [('public.der',key),('payload.json',canonical(envelope['payload'])),('signature.bin',bytes.fromhex(sig))]:
            (base/name).write_bytes(data)
        try:
            result=subprocess.run(['openssl','pkeyutl','-verify','-pubin','-keyform','DER','-inkey',str(base/'public.der'),'-rawin','-in',str(base/'payload.json'),'-sigfile',str(base/'signature.bin')],stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=5)
        except (OSError,subprocess.TimeoutExpired) as exc:
            raise ValueError('Review verifier unavailable') from exc
        if result.returncode!=0:
            raise ValueError('Review signature invalid')
    return hashlib.sha256(key).hexdigest()
