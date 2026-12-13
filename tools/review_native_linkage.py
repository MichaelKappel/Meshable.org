"""Bounded, read-only review of the exact owner-returned v186/v188 candidate.
No SDK execution, build, signature, device access or release authority.
"""
import hashlib
import json
import struct
from pathlib import Path

from build_native_idf import digest
from native_flash_plan import regular, inspect
from verify_native_receipt import compare_receipts, verify_receipt, V186_RECEIPTS
from inspect_native_artifacts import verify_inspection

from app.application.hosted_native_status import V188_IDENTITY, V188_RESULT as EXPECTED, owner_v188_result
OPERATIONS = ('setkey','crypt_and_tag','auth_decrypt')
NAMES = tuple(prefix+op for prefix in ('mbedtls_gcm_','esp_aes_gcm_') for op in OPERATIONS)+('mbedtls_hkdf',)
FLAGS = ('CONFIG_MBEDTLS_AES_C','CONFIG_MBEDTLS_GCM_C','CONFIG_MBEDTLS_HKDF_C','CONFIG_MBEDTLS_HARDWARE_GCM','CONFIG_MBEDTLS_HARDWARE_AES')


def elf_functions(raw):
    """Parse only ELF32 LE Xtensa static function definitions in executable sections.
    Reject malformed/extended tables; no disassembly or reachability claim.
    """
    if len(raw)<52 or len(raw)>128*1024*1024 or raw[:7]!=b'\x7fELF\x01\x01\x01':
        raise ValueError('Invalid ELF identification')
    fields=struct.unpack_from('<16sHHIIIIIHHHHHH',raw)
    _,kind,machine,version,_,_,off,_,ehsize,_,_,entsize,count,_=fields
    if (kind,machine,version,ehsize,entsize)!=(2,94,1,52,40) or not 1<=count<=4096 or off<52 or off+40*count>len(raw):
        raise ValueError('Unsupported ELF section table')
    sections=[struct.unpack_from('<10I',raw,off+40*i) for i in range(count)]
    def extent(section):
        start,size=section[4:6]
        if start>len(raw) or size>len(raw)-start: raise ValueError('Invalid ELF section extent')
        return memoryview(raw)[start:start+size]
    tables=[s for s in sections if s[1]==2]
    if len(tables)!=1: raise ValueError('Require one static ELF symbol table')
    tab=tables[0]
    if tab[9]!=16 or tab[5]%16 or tab[5]//16>1_000_000 or not 0<tab[6]<count or sections[tab[6]][1]!=3:
        raise ValueError('Invalid ELF symbol table')
    symbols=extent(tab); strings=bytes(extent(sections[tab[6]])); found={n:False for n in NAMES}
    names={n.encode():n for n in NAMES}
    for pos in range(0,len(symbols),16):
        name,value,size,info,other,ndx=struct.unpack_from('<IIIBBH',symbols,pos)
        if name>=len(strings): raise ValueError('Invalid ELF symbol name')
        if info&15!=2 or not 0<ndx<count or not sections[ndx][2]&4: continue
        end=strings.find(b'\0',name,min(len(strings),name+256))
        if end<0: continue # a long name cannot equal the fixed reviewed names
        fixed=names.get(strings[name:end])
        if fixed:
            sec=sections[ndx]; addr=sec[3]
            if sec[1]!=1 or not addr<=value<addr+sec[5] or size>addr+sec[5]-value: raise ValueError('Invalid reviewed function extent')
            extent(sec)
            found[fixed]=True
    return found


def config_flags(text):
    result={}
    for flag in FLAGS:
        lines=[line for line in text.splitlines() if line.startswith(flag+'=') or line=='# '+flag+' is not set']
        if not lines: result[flag]='not_recorded'
        elif lines==[flag+'=y']: result[flag]='enabled'
        elif lines in ([flag+'=n'],['# '+flag+' is not set']): result[flag]='disabled'
        else: raise ValueError('Ambiguous crypto configuration')
    return result


def classify(symbols):
    families={p:all(symbols[p+op] for op in OPERATIONS) for p in ('mbedtls_gcm_','esp_aes_gcm_')}
    return ('both_exact_families_defined' if all(families.values()) else
            'hardware_alias_family_defined' if families['esp_aes_gcm_'] else
            'standard_family_defined' if families['mbedtls_gcm_'] else 'incomplete_exact_symbol_evidence')


def review(base):
    from app.application.hosted_native_status import safe_dir, read_record, checked_candidate_result, V186_IDENTITY
    from app.domain.candidate_review import inspect_bundle, bounded_file, MAX_BUNDLE
    import fcntl, os
    base=safe_dir(base); fd=os.open(base,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try:
        fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB)
        slot=safe_dir(base/'inspection-recovery'); work=safe_dir(base/'build-recovery')
        if os.path.lexists(slot/'failure.json'): raise ValueError('Conflicting recovery result')
        row=read_record(slot/'result.json'); owner_v188_result(row)
        if row.get('original_identity')!=list(V186_IDENTITY): raise ValueError('Original identity mismatch')
        checked_candidate_result(work,slot,row)
        leaves=[safe_dir(work/n) for n in ('first','second')]
        comparison=compare_receipts(*leaves,historical=True)
        if not all(comparison[k] for k in ('elf_identical','map_identical','stack_summary_identical','flasher_json_identical')): raise ValueError('Repeat review mismatch')
        bundle=bounded_file(safe_dir(work/'candidate')/'meshable-candidate.zip',MAX_BUNDLE)
        details=inspect_bundle(bundle)
        if details['sha256']!=EXPECTED['candidate_sha256']: raise ValueError('Candidate digest mismatch')
        observations=[]
        for leaf in leaves:
            receipt=verify_receipt(leaf,historical=True); inspection=verify_inspection(leaf,historical=True)
            if details['plan']!=inspect(leaf/'build',leaf/'sdkconfig'): raise ValueError('Candidate flash layout mismatch')
            elf=regular(leaf/'build','meshable_native_probe.elf',128*1024*1024).read_bytes()
            elf_hash=hashlib.sha256(elf).hexdigest()
            if elf_hash!=receipt['artifacts']['meshable_native_probe.elf']['sha256']: raise ValueError('ELF changed during review')
            flags=config_flags(regular(leaf,'sdkconfig',2*1024*1024).read_text())
            symbols=elf_functions(elf)
            # Compare independently parsed standard names with retained nm observations.
            agree=all(symbols[k]==v for k,v in inspection['defined_crypto_symbols'].items())
            observations.append({'elf_sha256':elf_hash,'crypto_configuration':flags,'defined_executable_functions':symbols,'saved_nm_standard_names_agree':agree,'classification':classify(symbols)})
        if observations[0]!=observations[1]: raise ValueError('Repeat linkage evidence differs')
        if compare_receipts(*leaves,historical=True)!=comparison or read_record(slot/'result.json')!=row: raise ValueError('Review inputs changed')
        checked_candidate_result(work,slot,row)
        return {'state':'static-review-complete','original_firmware_version':'0.1.186','candidate_sha256':details['sha256'],'receipt_sha256':list(V186_RECEIPTS),'repeat_receipts_revalidated':True,'candidate_layout_revalidated':True,'observations':observations[0],'classification':'Independent parser/readback of existing evidence only; no reachability, runtime crypto, independent builder, hardware, flash or release acceptance.','build_authorized':False,'flashing_enabled':False}
    finally: os.close(fd)
