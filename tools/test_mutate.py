"""The mutation tool plants what it says, where it says, and nothing in text or comments."""
import os
import shutil
import unittest

from tools import mutate


class MutateTests(unittest.TestCase):
    def pairs(self, text, lines=None):
        return [(line, before, after) for line, _, before, after, _ in mutate.mutants(text, lines)]

    def test_plants_one_change_each(self):
        text = 'bool f(int a) {\n    if (a < 3 && a != 1) return true;\n    return false;\n}\n'
        found = self.pairs(text)
        self.assertIn((2, '<', '<='), found)
        self.assertIn((2, '&&', '||'), found)
        self.assertIn((2, '!=', '=='), found)
        self.assertIn((2, 'return true;', 'return false;'), found)
        self.assertIn((2, 'if (a < 3 && a != 1)', 'if (!(a < 3 && a != 1))'), found)
        self.assertIn((3, 'return false;', 'return true;'), found)
        for line, _, before, after, changed in mutate.mutants(text):
            self.assertNotEqual(changed, text)
            differing = [i for i, (a, b) in enumerate(zip(text.split('\n'), changed.split('\n')), 1) if a != b]
            self.assertEqual(differing, [line], (before, after))

    def test_leaves_text_comments_and_declarations_alone(self):
        text = ('#include <a>\n// a < b && c == d\nconst char* s = "a < b && c";\n'
                'template <int N, int M = 1 + 2>\nstatic_assert(1 + 1 == 2);\nchar c = \'"\'; /* x == y\n a != b */\n')
        self.assertEqual(self.pairs(text), [])

    def test_only_named_lines(self):
        text = 'int a = b + 1;\nint c = d + 1;\n'
        self.assertEqual({line for line, _, _ in self.pairs(text, {2})}, {2})

    @unittest.skipUnless(os.name == 'posix' and shutil.which('g++'), 'needs g++')
    def test_a_test_that_prints_without_end_is_only_killed(self):
        # v0.1.250: its output was collected, until the system ran out of memory.
        header = 'firmware/core/include/meshable/contacts/radio_starts.hpp'
        runner = mutate.Runner(header, ['endless'], 2)
        try:
            (runner.tree('w') / 'firmware/tests/endless.cpp').write_text(
                '#include <cstdio>\nint main() { for (;;) std::puts("more"); }\n', encoding='utf-8')
            self.assertEqual(runner.run('w', (mutate.ROOT / header).read_text(encoding='utf-8')), 'killed')
        finally:
            shutil.rmtree(runner.temp, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
