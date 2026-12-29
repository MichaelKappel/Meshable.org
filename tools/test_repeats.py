"""Everything is said once: the finder works, and its limits hold."""
import tempfile
import unittest
from pathlib import Path

import repeats

LOOP = '''
int sum_of_{n}(const int* {a}, int {b}) {{
    int {c} = 0;
    for (int {d} = 0; {d} < {b}; ++{d}) {{
        if ({a}[{d}] < {n}) continue;
        {c} += {a}[{d}] * {n} - ({d} & 7);
        if ({c} > {n}00 && {a}[{d}] != {b}) break;
        while ({c} % 3 == 1) {{ --{c}; }}
    }}
    return {c} ? {c} : -{n};
}}
'''


class RepeatsTests(unittest.TestCase):
    def look(self, *texts):
        with tempfile.TemporaryDirectory() as folder:
            paths = []
            for i, text in enumerate(texts):
                paths.append(Path(folder)/f'part{i}.cpp')
                paths[-1].write_text(text)
            return repeats.repeats(paths)

    def test_a_copy_with_other_names_and_numbers_is_found(self):
        one = LOOP.format(n=3, a='values', b='count', c='total', d='i')
        other = LOOP.format(n=14, a='p', b='n', c='sum', d='at')
        found, again, total = self.look('#include <a>\n' + one, 'int before;\n' + other)
        self.assertEqual(len(found), 1)
        words, path, first, last, *_ = found[0]
        self.assertEqual((path.name, first), ('part1.cpp', 3))
        self.assertEqual(words, again)
        self.assertGreater(2*again, 0.9*total)
        self.assertEqual(self.look(one)[0], [])
        self.assertEqual(len(self.look(one + other)[0]), 1)  # in one file, too

    def test_a_table_is_data(self):
        table = 'int t[] = {' + ', '.join(str(i) for i in range(400)) + '};'
        self.assertEqual(self.look(table, table)[0], [])

    def test_the_limits_hold(self):
        for area, limit in repeats.LIMITS.items():
            with self.subTest(area):
                found, again, _ = repeats.repeats(list(repeats.files(area)))
                longest = '; '.join(f'{a.name}:{i}-{j} = {b.name}:{k}-{m}' for _, a, i, j, b, k, m in found[:6])
                self.assertLessEqual(again, limit, f'{area} repeats more than before. The longest: {longest}')
                # Whoever merges more lowers the limit: it is never far above the truth.
                self.assertGreater(again, limit - 400, f'Lower the limit of {area} to {again}.')

    def test_what_has_one_place_stands_only_there(self):
        self.assertEqual(repeats.said_again(), [])


if __name__ == '__main__':
    unittest.main()
