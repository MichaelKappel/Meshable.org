"""Compare the device's time zones with the public time zone database.

The device knows an offset and one of four summer time rules per place
(firmware/core/include/meshable/clock/zones.hpp). Governments change such
rules; this finds a place whose row is no longer right. It uses the database of
the machine it runs on and passes, saying so, where there is none.

    python tools/check_zones.py build/test_clock
"""
import argparse
import datetime
import subprocess
import sys
import zoneinfo

UTC = datetime.timezone.utc
FIRST, LAST, STEP = 1796083200, 2082758400, 900  # 2026-12-01 to 2036-01-01


def changes(zone, first=FIRST, last=LAST):
    """[(Unix seconds, minutes east of UTC)] at the start and at every change."""
    def offset(t):
        return int(datetime.datetime.fromtimestamp(t, UTC).astimezone(zone).utcoffset().total_seconds() // 60)
    found, before, t = [(first, offset(first))], offset(first), first
    while t < last:
        after = min(t + 6 * 3600, last)
        if offset(after) != before:
            low, high = t, after  # the change lies in (low, high]
            while high - low > STEP:
                middle = low + (high - low) // (2 * STEP) * STEP or low + STEP
                low, high = (middle, high) if offset(middle) == before else (low, middle)
            before = offset(high)
            found.append((high, before))
        t = after
    return found


def device(program):
    places = {}
    for line in subprocess.run([program, '--zones'], check=True, capture_output=True, text=True).stdout.splitlines():
        at, minutes, *cities = line.split()
        for city in cities:
            places.setdefault(city, []).append((int(at), int(minutes)))
    return places


def compare(places, database=zoneinfo.ZoneInfo):
    """One line for each place that is not as in the database."""
    wrong = []
    for city, ours in places.items():
        theirs = changes(database(city))
        for a, b in zip(ours, theirs):
            if a != b:
                day = datetime.datetime.fromtimestamp(min(a[0], b[0]), UTC)
                wrong.append(f'{city}: {a[1]} min here, {b[1]} min in the database, from {day:%Y-%m-%d %H:%M} UTC')
                break
        else:
            if len(ours) != len(theirs):
                wrong.append(f'{city}: {len(ours) - 1} changes here, {len(theirs) - 1} in the database')
    return wrong


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('program')
    args = parser.parse_args(argv)
    places = device(args.program)
    if len(places) < 30:
        print(f'Only {len(places)} cities reported.')
        return 1
    try:
        zoneinfo.ZoneInfo('Europe/Berlin')
    except zoneinfo.ZoneInfoNotFoundError:
        print('No time zone database on this machine; nothing compared.')
        return 0
    wrong = compare(places)
    print('\n'.join(wrong) if wrong else f'{len(places)} cities agree with the time zone database.')
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
