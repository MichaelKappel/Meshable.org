"""Synthetic ELF and exact historical completion tests; no hosted artifacts."""
import struct
import unittest
from review_native_linkage import elf_functions, config_flags, classify, NAMES, EXPECTED
from app.application.hosted_native_status import V188_IDENTITY
from app.application.hosted_native_status import owner_v188_result


def elf_fixture(names, *, kind=2, flags=6):
    strings=b'\0'; symbols=bytearray(16)
    for i,n in enumerate(names):
        at=len(strings); strings+=n.encode()+b'\0'
        symbols+=struct.pack('<IIIBBH',at,0x4000+i*4,4,0x12,0,1)
    code=b'\0'*max(4,4*len(names)); start=52; stroff=start+len(code); symoff=stroff+len(strings); shoff=symoff+len(symbols)
    hdr=struct.pack('<16sHHIIIIIHHHHHH',b'\x7fELF\x01\x01\x01'+b'\0'*9,kind,94,1,0,0,shoff,0,52,0,0,40,4,0)
    sections=[(0,)*10,(0,1,flags,0x4000,start,len(code),0,0,4,0),(0,3,0,0,stroff,len(strings),0,0,1,0),(0,2,0,0,symoff,len(symbols),2,1,4,16)]
    return hdr+code+strings+symbols+b''.join(struct.pack('<10I',*s) for s in sections)


class ReviewTests(unittest.TestCase):
    def test_alias_family(self):
        observations=elf_functions(elf_fixture([n for n in NAMES if n.startswith('esp_aes_') or n=='mbedtls_hkdf']))
        self.assertEqual(classify(observations),'hardware_alias_family_defined')
        self.assertFalse(observations['mbedtls_gcm_setkey'])
        self.assertTrue(observations['mbedtls_hkdf'])
    def test_standard_and_missing(self):
        self.assertEqual(classify(elf_functions(elf_fixture(NAMES))),'both_exact_families_defined')
        self.assertEqual(classify(elf_functions(elf_fixture(NAMES[:3]))),'standard_family_defined')
        self.assertEqual(classify(elf_functions(elf_fixture(['mbedtls_hkdf']))),'incomplete_exact_symbol_evidence')
    def test_nonexecuting_symbols(self):
        self.assertFalse(any(elf_functions(elf_fixture(NAMES,flags=2)).values()))
    def test_invalid_elf(self):
        for raw in (b'not elf',elf_fixture(NAMES,kind=1),elf_fixture(NAMES)[:-1]):
            with self.assertRaises(ValueError): elf_functions(raw)
    def test_config(self):
        self.assertEqual(config_flags('CONFIG_MBEDTLS_HARDWARE_GCM=y')['CONFIG_MBEDTLS_HARDWARE_GCM'],'enabled')
        self.assertEqual(config_flags('# CONFIG_MBEDTLS_HARDWARE_GCM is not set')['CONFIG_MBEDTLS_HARDWARE_GCM'],'disabled')
        with self.assertRaises(ValueError): config_flags('CONFIG_MBEDTLS_HARDWARE_GCM=y\nCONFIG_MBEDTLS_HARDWARE_GCM=n')
    def test_owner_identity_and_tampering(self):
        row=dict(EXPECTED,identity=list(V188_IDENTITY),state='candidate-review-pending',build_authorized=False,flashing_enabled=False)
        owner_v188_result(row)
        for change in ({'candidate_sha256':'0'*64},{'identity':['0'*64,'1'*64]},{'flashing_enabled':True},{'receipt_sha256':list(reversed(EXPECTED['receipt_sha256']))}):
            with self.assertRaises(ValueError):owner_v188_result(dict(row,**change))
