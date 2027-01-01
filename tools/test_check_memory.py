import json
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import check_memory


class CheckMemoryTest(unittest.TestCase):
    def test_reads_what_ctest_knows(self):
        said = json.dumps({'tests': [
            {'name': 'a', 'command': ['x', '1'], 'properties': [{'name': 'WORKING_DIRECTORY', 'value': '/w'}]},
            {'name': 'b', 'command': ['y']}, {'name': 'not built'}]})
        with patch.object(check_memory.subprocess, 'run', return_value=SimpleNamespace(stdout=said)):
            self.assertEqual(list(check_memory.tests(Path('/b'))),
                             [('a', '/w', ['x', '1']), ('b', Path('/b'), ['y'])])

    def test_tells_a_finding_from_a_failure(self):
        for command, word in (('true', 'passed'), ('exit 3', 'failed'), ('exit 99', 'found'),
                              ('echo "==7== Conditional jump" >&2', 'found'), ('exec sleep 9', 'too long')):
            with patch.object(check_memory, 'VALGRIND', []), patch('builtins.print'):
                self.assertEqual(check_memory.under_valgrind(('t', '.', ['sh', '-c', command]), 1)[1], word)


if __name__ == '__main__':
    unittest.main()
