"""Finds what the source says more than once (v0.1.262).

Two pieces count as the same when they have the same shape: names, numbers and
texts may differ, since most copies are made to change exactly those.

    python tools/repeats.py                  the totals beside their limits
    python tools/repeats.py --list 40        the longest repeats
    python tools/repeats.py --exact          only pieces with the same names, too
    python tools/repeats.py --functions      helpers with one name in several files

LIMITS only ever go down. tools/test_repeats.py holds them.
"""
import argparse
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LONG = 70  # words: below that a repeat is mostly grammar
AREAS = {
    'firmware': (('firmware/core', 'firmware/native-idf/main', 'firmware/boards', 'firmware/protocols'), ('.hpp', '.cpp')),
    'website': (('backend/app',), ('.py', '.js')),
    'tools': (('tools', 'backend/verify_deployment.py'), ('.py', '.js', '.cpp', '.hpp')),
    'tests': (('firmware/tests', 'backend/tests'), ('.py', '.js', '.cpp', '.hpp')),
}
# At most so many words of an area stand in repeats. A round may lower these.
LIMITS = {'firmware': 4400, 'website': 390, 'tools': 1640, 'tests': 13200}
# What has one place: the sign of it, where it may stand, and the file to use.
ONCE = (
    (r'0x[eE][dD][bB]88320', ('firmware/core', 'firmware/native-idf/main', 'firmware/boards'), 'firmware/core/include/meshable/base/bytes.hpp'),
    (r'(?:>>|<<) \(8 \* \w+\)', ('firmware/core', 'firmware/native-idf/main', 'firmware/boards'), 'firmware/core/include/meshable/base/bytes.hpp'),
    (r"- 'a' \+ 10", ('firmware/core', 'firmware/native-idf/main', 'firmware/boards'), 'firmware/core/include/meshable/base/text.hpp'),
    (r'O_NOFOLLOW \| os\.O_NONBLOCK, dir_fd', ('backend/app',), 'backend/app/domain/private_files.py'),
    (r'object_pairs_hook', ('backend', 'tools'), 'backend/app/domain/strict_json.py'),
    (r'chromium\.launch\(', ('tools',), 'tools/site_browser.py'),
    (r'screen-pager-welcome|\bpager-welcome\b', ('backend/app/deployment.py', 'tools/package.py', 'backend/app/static/deployment-check.js'), 'backend/app/deployment.py'),
)
# Data, and what others wrote.
SKIP = re.compile(r'font_spleen|esptool-js|letters_inter|_vectors|_font|glyphs|symbols_data|/idf_stub/|\.min\.js|saved_before')
WORD = re.compile(r'''
    (?P<drop>\s+|//[^\n]*|/\*.*?\*/|\#(?!include)[^\n]*)
  | (?P<text>R"\((?:.|\n)*?\)"|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|`(?:\\.|[^`\\])*`)
  | (?P<number>\.?\d(?:[\w.']|(?<=[eEpP])[+-])*)
  | (?P<name>[A-Za-z_$][\w$]*)
  | (?P<mark><<=|>>=|\.\.\.|===|!==|=>|->|::|<<|>>|<=|>=|==|!=|&&|\|\||\+\+|--|[-+*/%&|^]=|.)
''', re.X | re.S)
KEEP = set('''if else for while do switch case default return break continue const constexpr static struct class enum
    template typename public private protected virtual override new delete try catch throw def lambda with as in not and or
    import from raise yield async await function let var true false nullptr null None True False void bool char int
    float double auto noexcept inline namespace using sizeof this self operator'''.split())


def words(path, exact=False):
    """(word, line) of a file, without layout and remarks, and names reduced to one."""
    out, line = [], 1
    text = path.read_text(encoding='utf-8', errors='replace')
    if path.suffix == '.py':  # texts over several lines, and remarks
        text = re.sub(r'(?s)("""|\'\'\').*?\1', lambda m: '"' + '\n' * m[0].count('\n') + '"', text)
    for m in WORD.finditer(text):
        kind, word = m.lastgroup, m[0]
        if kind != 'drop' and not word.startswith('#'):
            if exact or kind == 'mark' or word in KEEP:
                out.append((word, line))
            else:
                out.append((kind, line))
        line += word.count('\n')
    return out


def files(area, root=ROOT):
    folders, kinds = AREAS[area]
    for folder in folders:
        at = root / folder
        for path in [at] if at.is_file() else sorted(at.rglob('*')):
            if path.suffix in kinds and not SKIP.search(path.as_posix()):
                yield path


def repeats(paths, long=LONG, exact=False):
    """The longest repeats: [(words, file, line, line, file, line, line)]."""
    texts = [(p, words(p, exact)) for p in paths]
    seen, found, covered = defaultdict(list), [], set()
    for f, (_, w) in enumerate(texts):
        plain = tuple(x for x, _ in w)
        at = 0
        while at + long <= len(w):
            piece = plain[at:at + long]
            if len(set(piece)) < 12:  # a table repeats one short shape: it is data
                at += 1
                continue
            key, best = hash(piece), 0
            for g, b in seen[key]:
                other = texts[g][1]
                if g == f and b + long > at:
                    continue
                n = 0
                while (at + n < len(w) and b + n < len(other) and w[at + n][0] == other[b + n][0]
                       and (g != f or b + n < at)):
                    n += 1
                if n >= long and n > best:
                    best, where = n, (g, b)
            if best:
                g, b = where
                other = texts[g][1]
                found.append((best, texts[f][0], w[at][1], w[at + best - 1][1],
                              texts[g][0], other[b][1], other[b + best - 1][1]))
                covered.update((f, i) for i in range(at, at + best))
                at += best
                continue
            if len(seen[key]) < 8:
                seen[key].append((f, at))
            at += 1
    return sorted(found, key=lambda x: (-x[0], str(x[1]), x[2])), len(covered), sum(len(w) for _, w in texts)


def said_again(root=ROOT):
    """Places that write out what has one place in ONCE."""
    out = []
    for pattern, folders, home in ONCE:
        for folder in folders:
            at = root/folder
            for path in [at] if at.is_file() else sorted(at.rglob('*')):
                if (path.suffix not in ('.py', '.hpp', '.cpp', '.js') or path in (root/home, Path(__file__).resolve())
                        or path.name.startswith('test_') or 'tests' in path.parts):
                    continue
                for number, line in enumerate(path.read_text(encoding='utf-8', errors='replace').splitlines(), 1):
                    if re.search(pattern, line):
                        out.append(f'{path.relative_to(root)}:{number}: use {home}')
    return out


def helpers(paths):
    """Free functions and small lambdas with one name in several files."""
    where = defaultdict(set)
    for path in paths:
        text = path.read_text(encoding='utf-8', errors='replace')
        pattern = (r'(?m)^(?:async )?def (\w+)\(' if path.suffix == '.py' else
                   r'(?m)^\s*(?:async )?function (\w+)\(|^\s*const (\w+) ?= ?(?:async )?\(?[\w, {}=]*\)? ?=>' if path.suffix == '.js' else
                   r'(?m)^(?:inline |static |constexpr |template ?<[^\n]*>\s*)+[\w:<>*& ]+?[ *&](\w+)\(')
        for m in re.finditer(pattern, text):
            where[next(x for x in m.groups() if x)].add(path)
    return {n: p for n, p in where.items() if len(p) > 1}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--list', type=int, default=0, metavar='N')
    parser.add_argument('--exact', action='store_true')
    parser.add_argument('--functions', action='store_true')
    parser.add_argument('--long', type=int, default=LONG)
    parser.add_argument('--area', choices=AREAS, action='append')
    args = parser.parse_args(argv)
    for area in args.area or AREAS:
        paths = list(files(area))
        if args.functions:
            print(f'== {area}')
            for name, places in sorted(helpers(paths).items(), key=lambda x: (-len(x[1]), x[0])):
                print(f'{len(places):3} {name}: ' + ' '.join(p.name for p in sorted(places)))
            continue
        found, again, total = repeats(paths, args.long, args.exact)
        print(f'{area}: {len(found)} repeats, {again} of {total} words ({100 * again / max(total, 1):.1f} %), limit {LIMITS[area]}')
        for n, a, i, j, b, k, m in found[:args.list]:
            print(f'{n:5}  {a.relative_to(ROOT)}:{i}-{j}  =  {b.relative_to(ROOT)}:{k}-{m}')
    print('\n'.join(said_again()) or 'What has one place stands only there.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
