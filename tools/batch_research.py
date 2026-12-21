"""Verify the research batch MRR-1c44de4c intake (A01-A10): exact bytes only, not comprehension.

The ten reports returned on 2026-12-20 for batch MRR-1c44de4c-c5d2-4ccc-814e-93a9b7f6907a
are preserved verbatim. Their findings are reviewed in
docs/long-term-memory/research/batch-1c44-reports-intake.md and routed to typed owners;
this check only proves the originals are the received bytes and that the review record
names each of them once.
"""
import hashlib
import re
from pathlib import Path

BASE = Path('docs/long-term-memory/research')
RAW = BASE/'raw-batch-1c44'
INTAKE = BASE/'batch-1c44-reports-intake.md'
BATCH = 'MRR-1c44de4c-c5d2-4ccc-814e-93a9b7f6907a'
ORIGINALS = (
    ('A01', 'Meshtastic_AEAD_Channel_Encryption_Specification.md', 703375, 3,
     '4e2fe84a7f43d8591f1e43cdf9d0e72603087b7d6b961edcff25752e6fbac5a7'),
    ('A02', 'Meshtastic_PKI__ACKs__and_Signatures.md', 1000781, 4,
     '26c51a03686c8e4fea93d9b380c26860fa4fb9fa179350a2ad89f5cff3296d9c'),
    ('A03', 'MeshCore_Wire_Protocol_Specification.md', 906636, 4,
     '765d8f5087aeafc22bb46f841dc379b7fc237545ce268ccce252868724ca6dc0'),
    ('A04', 'MeshCore_Network_Operations_and_Interoperability.md', 455800, 3,
     '731c4ab94b4c7fb908e8eb02a7f89a47e57ffb3edfe3984505b5b57187e159e2'),
    ('A05', 'Meshtastic_Flooding_and_Routing_Rules.md', 621548, 3,
     '367f1c621315a285d630e3f86254c12ee37f3ea1600f231b1d380fea13829906'),
    ('A06', 'Meshable_Owner_Field-Test_Protocol.md', 664620, 3,
     'a03aed429dbd10a8e48dfecc59c30dbc1ffe7952ccbefcac1dbecfee740b6bf6'),
    ('A07', 'LILYGO_Keyboard_Chords_and_Ergonomics.md', 740806, 4,
     'ec692fa5ccbf0d24803eeb71aa36a800366d8b2a5e5d5e1023f9fa67a14fe66a'),
    ('A08', 'ESP32-S3_Cryptography_and_Key_Storage.md', 816193, 4,
     '7410456feee28ace2b39c8d695ec5eaac346e17fe815a31ab3fd7708e15a3872'),
    ('A09', 'Web_Installer_Keep-Data_Safety.md', 650072, 4,
     '90119a8df96a287003082a63720feb479aeea9db927afba249124106afe93f74'),
    ('A10', 'LoRa_Regional_Regulatory_Compliance.md', 589951, 3,
     '3f5299a5df5eefa7898334d92945d8e9c097748fd0d8910eb41f83c6199abf4e'),
)


def verify_batch(root):
    root = Path(root)
    raw = root/RAW
    if raw.is_symlink() or not raw.is_dir() or {p.name for p in raw.iterdir()} != {o[1] for o in ORIGINALS}:
        raise ValueError('Research batch 1c44 inventory differs')
    intake = (root/INTAKE).read_text(encoding='utf-8')
    if intake.count(BATCH) < 1:
        raise ValueError('Research batch 1c44 intake does not name the batch')
    paths = set()
    for aid, name, size, figures, digest in ORIGINALS:
        p = raw/name
        if p.is_symlink() or not p.is_file() or not p.resolve().is_relative_to(root.resolve()):
            raise ValueError('Unsafe research batch original: '+name)
        data = p.read_bytes()
        found = len(re.findall(rb'^\[image\d+\]: <data:image/png;base64,', data, re.M))
        if (len(data), found, hashlib.sha256(data).hexdigest()) != (size, figures, digest):
            raise ValueError('Research batch original changed: '+name)
        if (BATCH.encode() not in data) or (aid+'-S13').encode() not in data:
            raise ValueError('Research batch original lacks its identifiers: '+name)
        row = f'| {aid} | {name} | {size} | {figures} | `{digest}` |'
        if intake.count(row) != 1:
            raise ValueError('Research batch intake row missing or duplicate: '+aid)
        paths.add(p)
    return paths


# Exact regex collisions inside preserved inline PNG base64, bound to the
# original, the image line and the match (filled from the packager's scan).
REVIEWED_IMAGE_COLLISIONS = frozenset({
    ('Meshtastic_PKI__ACKs__and_Signatures.md', '26c51a03686c8e4fea93d9b380c26860fa4fb9fa179350a2ad89f5cff3296d9c', '40533b95655d38395ed0404fb2fc1e5008afa24ebee7b027ae45543f3e11d0fa', 'd8fed0c85642ed49dba6a824a69718601e8b7eb444bac61ccaed04da0cc4fe3f'),
    ('Meshtastic_PKI__ACKs__and_Signatures.md', '26c51a03686c8e4fea93d9b380c26860fa4fb9fa179350a2ad89f5cff3296d9c', '40533b95655d38395ed0404fb2fc1e5008afa24ebee7b027ae45543f3e11d0fa', 'a5eab05ad6b11e7e26d65458229952c9bbfc754a5245bb300f2896c1a5354b91'),
    ('Meshtastic_PKI__ACKs__and_Signatures.md', '26c51a03686c8e4fea93d9b380c26860fa4fb9fa179350a2ad89f5cff3296d9c', '732d291df057a9058ac301e80909db79b010fc783e0614a40fbc8ffea8ff223b', 'd1d3a8d507eea08241af414ea9db17b11a4f415ee987283ad73afdfcc4d172bb'),
    ('MeshCore_Network_Operations_and_Interoperability.md', '731c4ab94b4c7fb908e8eb02a7f89a47e57ffb3edfe3984505b5b57187e159e2', '1511f300d527e7e0ace3a5571fb06a7787ecd9d326974801f9167bd4453a480c', '543149e9e474e9a2f08161c8cecb28f16ff2fe230cfa1850f1811a87c9c07d00'),
    ('ESP32-S3_Cryptography_and_Key_Storage.md', '7410456feee28ace2b39c8d695ec5eaac346e17fe815a31ab3fd7708e15a3872', 'c047cd806fd8f8f4f0105c9eadf4a7c8e913241ab48afb10f934b05e5659b49a', 'fc690baf81bb2ee1860be8ea55349f5ae500d937d33983bc12b9d43436a4b474'),
    ('Web_Installer_Keep-Data_Safety.md', '90119a8df96a287003082a63720feb479aeea9db927afba249124106afe93f74', '833bbcbdc8aee9431c1ba8789130cc1ff08d1ec81a0204fd497980b0e7ae7c4e', '4552f6bf0a1f82ba9fd29c3fcbee5c8accb8a9f095f4d797db9712d24f7c262e'),
    ('LoRa_Regional_Regulatory_Compliance.md', '3f5299a5df5eefa7898334d92945d8e9c097748fd0d8910eb41f83c6199abf4e', '97ff1dcd4f3138f39b66cc8339300acfdda3abe761f812809300059406fdcd3c', '1c556c881977f2fd4baf9094ac4605387ecfda8b8ba8e934777b3adb630aac03'),
})


def reviewed_batch_image_collision(rel, data, match):
    if Path(rel).parent != RAW:
        return False
    end = data.find(b'\n', match.end())
    line = data[data.rfind(b'\n', 0, match.start())+1:end if end >= 0 else len(data)].rstrip(b'\r')
    if not re.fullmatch(rb'\[image\d+\]: <data:image/png;base64,[A-Za-z0-9+/=]+>', line):
        return False
    key = (Path(rel).name, hashlib.sha256(data).hexdigest(), hashlib.sha256(line).hexdigest(),
           hashlib.sha256(match.group()).hexdigest())
    return key in REVIEWED_IMAGE_COLLISIONS
