"""The page check reports what a page does wrong, with a browser that is made up."""

import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_pages


class FakePage:
    """Answers as Playwright's page does, with the trouble a test asks for."""

    def __init__(self, status=200, seen=None, events=()):
        self.status, self.events, self.handlers = status, events, {}
        self.seen = {"wide": 0, "tiny": [], "small": [], "broken": [], **(seen or {})}

    def on(self, name, handler):
        self.handlers[name] = handler

    def remove_listener(self, name, handler):
        assert self.handlers.pop(name) is handler

    def goto(self, url):
        self.url = url
        for name, value in self.events:
            self.handlers[name](value)
        return SimpleNamespace(status=self.status)

    def evaluate(self, script):
        return self.seen if script is check_pages.LOOK else None


class CheckPagesTests(unittest.TestCase):
    def look(self, **trouble):
        page = FakePage(**trouble)
        found = check_pages.problems(page, "http://x/", check_pages.LOOK)
        self.assertEqual(page.handlers, {})
        return found

    def test_a_good_page_has_no_problem(self):
        self.assertEqual(self.look(), [])
        # A page may be narrower than the window, and may say things in the console.
        self.assertEqual(self.look(seen={"wide": -5}, events=[
            ("console", SimpleNamespace(type="log", text="hello"))]), [])

    def test_every_kind_of_trouble_is_named(self):
        found = self.look(status=404, seen={"wide": 23, "tiny": ["ALT"], "small": ["Go"], "broken": ["/a.png"]},
                          events=[("pageerror", "x is not defined"),
                                  ("console", SimpleNamespace(type="error", text="refused by policy")),
                                  ("requestfailed", SimpleNamespace(url="http://x/site.css"))])
        self.assertEqual(found, ["script error: x is not defined", "console: refused by policy",
                                 "not loaded: http://x/site.css", "answers 404",
                                 "23 pixels wider than the window", "text too small: 'ALT'",
                                 "hard to hit: 'Go'", "broken picture: /a.png"])

    def test_the_small_window_is_as_narrow_as_phones_get(self):
        self.assertEqual(min(width for _, width, _ in check_pages.SIZES), 320)


if __name__ == "__main__":
    unittest.main()
