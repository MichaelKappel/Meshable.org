"""Section inventory and review-ledger consistency, NOT semantic proof."""
import hashlib
import re
from pathlib import Path
from urllib.parse import quote

from kept_reports import verify_crosswalk, verify_routes
from research_routes import ROW

BASE = Path('docs/long-term-memory/research')
LEDGER = BASE / 'section-coverage-ledger.md'
DEFAULT_OWNER = {'R01':'style','R02':'architecture','R03':'architecture','R04':'architecture','R05':'constraints','R06':'architecture','R07':'constraints','R08':'test-plan'}

def inventory(root):
    base = root / BASE
    names = re.findall(r'^\| (R\d\d) \| ([^|/\\]+\.md) \|', (base/'originals-manifest.md').read_text(), re.M)
    out = {}
    for rid, name in names:
        lines = (base/'raw'/name).read_text().splitlines()
        heads = [(i, m[1]) for i, line in enumerate(lines) if (m:=re.match(r'^#{1,6}\s+(.+)$', line))]
        if not heads or heads[0][0] != 0:
            raise ValueError('Report preamble not inventoried: '+rid)
        for index,(start,title) in enumerate(heads):
            end = heads[index+1][0] if index+1<len(heads) else len(lines)
            anchor = re.sub(r'[^\w -]', '', title.strip().lower()).replace(' ', '-')
            body = '\n'.join(lines[start:end])
            ident = rid+'-S'+str(index+1).zfill(3)
            out[ident] = (start+1,end,hashlib.sha256(body.encode()).hexdigest(), 'raw/'+quote(name)+'#'+anchor, title, lines[start+1:end])
    return out


# Reviewed baseline; any demotion needs an explicit recorded adjudication.
REQUIRED_FOCUSED = frozenset("""
R01-S001 R01-S002 R01-S003 R01-S004 R01-S005 R01-S006 R01-S007 R01-S008 R01-S009 R01-S010
R01-S011 R01-S012 R01-S013 R01-S014 R01-S015 R01-S016 R01-S017 R01-S018 R01-S019 R01-S020
R01-S021 R02-S003 R02-S004 R02-S006 R02-S007 R02-S008 R02-S009 R02-S010 R02-S011 R02-S012
R02-S014 R02-S015 R02-S016 R02-S017 R02-S018 R02-S019 R02-S020 R02-S021 R02-S022 R02-S023
R02-S024 R02-S027 R02-S028 R02-S029 R02-S030 R02-S031 R02-S032 R02-S033 R02-S035 R03-S001
R03-S002 R03-S004 R03-S007 R03-S008 R03-S009 R03-S010 R03-S011 R03-S012 R03-S013 R03-S014
R03-S015 R03-S020 R03-S021 R03-S023 R03-S026 R03-S033 R03-S042 R03-S044 R04-S011 R04-S014
R04-S016 R04-S019 R04-S021 R04-S022 R04-S023 R04-S026 R04-S037 R05-S006 R05-S008 R05-S009
R05-S012 R05-S013 R05-S015 R05-S019 R05-S024 R05-S026 R05-S027 R05-S028 R05-S029 R05-S031
R05-S032 R05-S035 R05-S044 R06-S012 R06-S013 R06-S014 R06-S016 R06-S017 R06-S018 R06-S019
R06-S020 R06-S021 R06-S022 R06-S023 R06-S024 R06-S025 R06-S026 R06-S029 R06-S031 R06-S032
R06-S033 R06-S034 R06-S035 R06-S036 R06-S037 R06-S038 R06-S039 R06-S041 R07-S007 R07-S008
R07-S011 R07-S013 R07-S014 R07-S016 R07-S018 R07-S021 R07-S023 R07-S024 R07-S026 R07-S027
R07-S030 R07-S031 R07-S033 R07-S036 R08-S003 R08-S006 R08-S010 R08-S012 R08-S013 R08-S014
R08-S017 R08-S018 R08-S019 R08-S020 R08-S021 R08-S023 R08-S024 R08-S025 R08-S026 R08-S027
R08-S028 R08-S031 R08-S035 R08-S039
""".split())
SECTION_HEADING = '## Focused engineering section guidance'
CROSSWALK_HEADING = '## Focused engineering section routes'
SECTION_ITEM = re.compile(r'^- Section \*\*(R\d\d-S\d+)\*\* ', re.M)

def verify_focused_routes(root, expected, focused):
    if not REQUIRED_FOCUSED <= focused:
        raise ValueError('Previously focused engineering section demoted or missing')
    verify_routes(root, {ident: value[:2] for ident, value in expected.items()}, SECTION_ITEM, SECTION_HEADING, 'Engineering section route')
    verify_crosswalk((root/BASE/'distributed-research-map.md').read_text(), CROSSWALK_HEADING, r'^\| R\d\d-S\d+ \|.*$',
                     [value[2] for value in expected.values()], 'Engineering section')

def verify_sections(root):
    root=Path(root)
    entries=inventory(root)
    routes = {r[0]:(r[2],r[3],r[4]) for r in ROW.findall((root/BASE/'distributed-research-map.md').read_text())}
    rows={}; covered=set(); expected_routes={}; focused_ids=set()
    for line in (root/LEDGER).read_text().splitlines():
        if not re.match(r'^\| R\d\d-S\d+ \|',line): continue
        cells=[x.strip() for x in line.strip('|').split('|')]
        if len(cells)!=15: raise ValueError('Invalid section ledger row')
        ident, span, digest, source, owner, topics, knowledge, evidence, disposition, component, test, uncertainty, review, versions, requirement=cells
        if ident in rows or ident not in entries: raise ValueError('Duplicate or unknown research section: '+ident)
        start,end,sha,link,_,_=entries[ident]
        if span!=f'{start}-{end}' or digest!=sha or source!=f'[Original]({link})': raise ValueError('Section source mismatch: '+ident)
        m=re.fullmatch(r'\[([a-z-]+)\]\(\.\./\.\./\.\./\.uai/\1\.uai\)',owner)
        if not m or not (root/'.uai'/f'{m[1]}.uai').is_file(): raise ValueError('Missing section owner: '+ident)
        expected={key for key,(own,state,target) in routes.items() if key[:3]==ident[:3] and target==link}
        actual=set(topics.split(', ')) if topics!='none' else set()
        if actual!=expected: raise ValueError('Inconsistent topic references: '+ident)
        if any(routes[t][0]!=m[1] for t in actual) and m[1] not in {routes[t][0] for t in actual}: raise ValueError('Incorrect section owner: '+ident)
        covered.update(actual)
        if review not in {'triaged; semantic review pending','focused review; remaining claims pending','semantic review completed'}: raise ValueError('Invalid review status: '+ident)
        if disposition not in {'requires independent verification','accepted constraint','accepted development direction','conflicting evidence','informational; not authority','implemented and host-tested','verified fact','implemented and cross-compiled','physically validated','proposed','rejected with rationale','superseded','informational or out of scope'}: raise ValueError('Invalid disposition: '+ident)
        if review.startswith('triaged') and disposition not in {'requires independent verification','informational; not authority'}: raise ValueError('Unreviewed section promoted: '+ident)
        for cell in (component,test):
            if cell=='unassigned': continue
            p=re.fullmatch(r'\[([^]]+)\]\(\.\./\.\./\.\./([^()]+)\)',cell)
            if not p or not (root/p[2]).is_file() or not (root/p[2]).resolve().is_relative_to(root.resolve()): raise ValueError('Invalid implementation/test reference: '+ident)
        if not all((knowledge,evidence,uncertainty,versions,requirement)): raise ValueError('Incomplete section disposition: '+ident)
        if not review.startswith('triaged'):
            focused_ids.add(ident)
            if not actual:
                name=m[1]
                route=f'- Section **{ident}** ({disposition}): {knowledge} Requirement: {requirement} [Original section](../docs/long-term-memory/research/{link}).'
                cross=f'| {ident} | [{name}](../../../.uai/{name}.uai#focused-engineering-section-guidance) | {disposition} | {source} |'
                expected_routes[ident]=(name,route,cross)
        rows[ident]=review
    if set(rows)!=set(entries) or covered!=set(routes): raise ValueError('Missing section or topic coverage')
    counts={}
    for rid in DEFAULT_OWNER:
        states=[value for key,value in rows.items() if key.startswith(rid+'-')]
        focused=sum(x.startswith('focused') or x=='semantic review completed' for x in states)
        counts[rid]=(len(states),focused,len(states)-focused)
    declared=re.findall(r'^\| (R\d\d) \| (\d+) \| (\d+) \| (\d+) \|$',(root/LEDGER).read_text(),re.M)
    if len(declared)!=len(counts) or {r[0]:tuple(map(int,r[1:])) for r in declared}!=counts:
        raise ValueError('Stale or duplicate research review counts')
    verify_focused_routes(root, expected_routes, focused_ids)
    return len(rows),sum(x[1] for x in counts.values())
