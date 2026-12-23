"""The token proof behind tools/format_cpp.py: layout and comments may change, code may not."""
import unittest

import format_cpp as f


class TokenProof(unittest.TestCase):
    def test_layout_comments_and_joined_literals_are_the_same_program(self):
        before = 'int x = "ab" "c"; // note\n#define M(a) \\\n  (a + 1)\nauto r = R"x(q)"y)x";'
        after = 'int x="abc";\n#define M(a) (a+1)\nauto r=R"x(q)"y)x"; /* note */'
        self.assertTrue(f.same_program(before, after))

    def test_any_change_to_code_is_caught(self):
        for before, after in (
            ("a = 1;", "a = 2;"),
            ("a = b >> 1;", "a = b > > 1;"),
            ('s = "a b";', 's = "ab";'),
            ("using A::x; using B::y;", "using B::y; using A::x;"),
            ('s = u8"a" "b";', 's = "ab";'),
        ):
            with self.subTest(before=before):
                self.assertFalse(f.same_program(before, after))

    def test_numbers_and_characters_are_single_tokens(self):
        self.assertEqual(f.tokens("y=0x1'000;")[2], ("number", "0x1'000"))
        self.assertEqual(f.tokens("x=1.5e+3f;")[2], ("number", "1.5e+3f"))
        self.assertTrue(f.same_program("c='\\'';", "c = '\\'' ;"))

    def test_generated_files_are_not_formatted(self):
        names = {p.relative_to(f.ROOT).as_posix() for p in f.project_files()}
        self.assertTrue(f.GENERATED.isdisjoint(names))
        self.assertIn("firmware/core/include/meshable/contacts/app.hpp", names)


if __name__ == "__main__":
    unittest.main()
