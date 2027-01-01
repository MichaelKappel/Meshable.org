"""Runs the host tests under Valgrind: what is read before anything was written there.

    python3 -B tools/check_memory.py BUILD [--only tracker,meshcore] [--jobs 2] [--limit 2400]

BUILD is a finished build folder of the project. A chip has other leftovers in its
memory than this computer, so such a fault shows only there, and neither the address
nor the undefined-behaviour checks see it. Clang's memory sanitizer cannot be used:
it needs a C++ library of its own. About an hour on two cores. A test that takes
longer than the limit is named and counts as not run.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys
import time

FOUND = 99
VALGRIND = ['valgrind', '-q', f'--error-exitcode={FOUND}', '--track-origins=yes', '--num-callers=8',
            '--trace-children=yes', '--trace-children-skip=*python*,*/bin/*']


def tests(build):
    """Name, folder and command of every test, as CTest knows them."""
    said = subprocess.run(['ctest', '--show-only=json-v1'], cwd=build, capture_output=True,
                          text=True, check=True).stdout
    for t in json.loads(said)['tests']:
        places = [p['value'] for p in t.get('properties', []) if p['name'] == 'WORKING_DIRECTORY']
        if t.get('command'):
            yield t['name'], places[0] if places else build, t['command']


def under_valgrind(test, limit):
    """('passed', 'failed', 'found' or 'too long', what it said)."""
    name, folder, command = test
    begun = time.monotonic()
    try:
        done = subprocess.run(VALGRIND + command, cwd=folder, capture_output=True, text=True,
                              errors='replace', timeout=limit)
    except subprocess.TimeoutExpired:
        return name, 'too long', ''
    said = '\n'.join(x for x in done.stderr.splitlines() if x.startswith('=='))
    # A program that is meant to fail does so here too; Valgrind has its own number.
    word = 'found' if done.returncode == FOUND or said else 'failed' if done.returncode else 'passed'
    print(f'{word}: {name} ({time.monotonic() - begun:.0f} s)', flush=True)
    return name, word, said or done.stdout[-2000:]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    p.add_argument('build', type=Path)
    p.add_argument('--only', default='')
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('--limit', type=int, default=2400)
    a = p.parse_args()
    chosen = [t for t in tests(a.build.resolve()) if not a.only or t[0] in a.only.split(',')]
    with ThreadPoolExecutor(a.jobs) as pool:
        results = list(pool.map(lambda t: under_valgrind(t, a.limit), chosen))
    for name, word, said in results:
        if word in ('found', 'failed'):
            print(f'\n==== {name}: {word}\n{said}')
    count = {w: [n for n, word, _ in results if word == w]
             for w in ('passed', 'found', 'failed', 'too long')}
    print('\n' + '; '.join(f'{len(names)} {w}' for w, names in count.items()))
    if count['too long']:
        print('Not run to the end: ' + ', '.join(count['too long']))
    return 0 if chosen and not count['found'] and not count['failed'] else 1


if __name__ == '__main__':
    sys.exit(main())
