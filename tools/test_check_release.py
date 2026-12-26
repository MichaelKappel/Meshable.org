"""The release rehearsal: what it accepts, repeats, refuses and reports."""

import contextlib
import io
import json
import os
import shutil
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock
from zipfile import ZipFile, ZipInfo

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_release as cr

CMAKE = "project(Meshable VERSION 1.2.3 LANGUAGES CXX)\n"


def project_zip(path, extra=()):
    with ZipFile(path, "w") as z:
        z.writestr("CMakeLists.txt", CMAKE)
        for name, data in extra:
            z.writestr(name, data)
    return path


class CheckReleaseTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name)
        self.work = self.base / "work"
        self.work.mkdir()
        self.said = []

    def context(self, **more):
        c = cr.Context(self.work, **more)
        c.zip = self.base / "Meshable-v1.2.3.zip"
        c.version = "1.2.3"
        return c

    def test_unpack_refuses_names_that_leave_the_folder_or_repeat(self):
        for name in ("../out", "/abs", "a/../../b", "C:/x", "a\\b"):
            bad = project_zip(self.base / "bad.zip", [(name, "x")])
            if "\\" in name:  # zipfile on POSIX keeps it
                self.assertIn("\\", ZipFile(bad).namelist()[1])
            with self.assertRaisesRegex(cr.Failed, "unsafe"):
                cr.unpack(bad, self.base / "t")
            self.assertFalse((self.base / "t").exists())
        with self.assertRaisesRegex(cr.Failed, "twice"):
            cr.unpack(project_zip(self.base / "bad.zip", [("cmakelists.TXT", "x")]), self.base / "t")
        link = ZipInfo("link")
        link.external_attr = (stat.S_IFLNK | 0o777) << 16
        with ZipFile(self.base / "bad.zip", "w") as z:
            z.writestr(link, "/etc/passwd")
        with self.assertRaisesRegex(cr.Failed, "unsafe"):
            cr.unpack(self.base / "bad.zip", self.base / "t")
        good = project_zip(self.base / "good.zip", [("docs/a.md", "x")])
        self.assertEqual(cr.unpack(good, self.base / "t"), 2)
        self.assertEqual(cr.version_of(self.base / "t"), "1.2.3")

    def test_results_belong_to_one_zip(self):
        first = project_zip(self.base / "Meshable-v1.2.3.zip")
        c = self.context()
        with contextlib.redirect_stdout(io.StringIO()):
            state = cr.prepare(c, first)
        ran = []
        steps = (("one", self.step(ran, "one"), None), ("two", self.step(ran, "two", "broken"), None))
        self.assertEqual(cr.run_steps(c, state, ["one", "two"], steps, self.said.append), ["two"])
        # Again: what passed is kept, what failed is tried again.
        again = self.context()
        state = cr.prepare(again, first)
        self.assertEqual(cr.run_steps(again, state, ["one", "two"], steps, self.said.append), ["two"])
        self.assertEqual(ran, ["one", "two", "two"])
        self.assertTrue(any("passed before" in s for s in self.said))
        # Another ZIP starts from nothing.
        project_zip(first, [("new.md", "x")])
        state = cr.prepare(again, first)
        self.assertEqual(state["steps"], {})
        self.assertTrue((self.work / "tree" / "new.md").exists())
        cr.run_steps(again, state, ["one"], steps, self.said.append)
        self.assertEqual(ran, ["one", "two", "two", "one"])

    def step(self, ran, name, problem=None):
        def run(c, log):
            ran.append(name)
            log.write(b"100% tests passed, 0 tests failed out of 9\n")
            if problem:
                raise cr.Failed(problem)
        run.__doc__ = "Does " + name
        return run

    def test_steps_that_cannot_run_are_named_and_not_counted_as_passed(self):
        c = self.context()
        state = {"sha256": "0" * 64, "steps": {}}
        ran = []
        steps = (("build", self.step(ran, "build"), "sdk"), ("old", self.step(ran, "old"), "previous"),
                 ("own", self.step(ran, "own"), "user"), ("free", self.step(ran, "free"), None))
        everything = [name for name, *_ in steps]
        with mock.patch("os.geteuid", return_value=0):
            self.assertEqual(cr.run_steps(c, state, everything, steps, self.said.append), [])
        self.assertEqual(ran, ["free"])
        text = "\n".join(self.said)
        self.assertIn("build: not run, no --sdk", text)
        self.assertIn("old: not run, no --previous ZIP", text)
        self.assertIn("own: not run, would run as root", text)
        self.assertEqual(set(state["steps"]), {"free"})
        c.sdk, c.user, c.previous = Path("/sdk"), "someone", [Path("/old.zip")]
        with mock.patch("os.geteuid", return_value=0):
            cr.run_steps(c, state, everything, steps, self.said.append)
        self.assertEqual(ran, ["free", "build", "old", "own"])
        c.user = None
        with mock.patch("os.geteuid", return_value=1000):
            self.assertIsNone(cr.missing("user", c))

    def test_summary_says_what_ran_and_what_did_not(self):
        c = self.context()
        state = {"sha256": "ab" * 32, "steps": {
            "release": {"result": "pass", "seconds": 125, "why": "", "facts": ["100% tests passed"]},
            "clang": {"result": "fail", "seconds": 3, "why": "clang++ ended with 1", "facts": []}}}
        cr.save_state(c, state)
        text = (self.work / "summary.md").read_text()
        self.assertIn("| release | pass | 2 min 5 s | 100% tests passed |", text)
        self.assertIn("| clang | fail | 0 min 3 s | clang++ ended with 1 |", text)
        self.assertIn("| emulator | not run |", text)
        self.assertIn("ab" * 32, text)
        self.assertEqual(json.loads((self.work / "release.json").read_text()), state)

    def test_commands_leave_their_output_and_their_failure(self):
        path = self.work / "x.log"
        with open(path, "wb") as log:
            cr.command(log, sys.executable, "-c", "print('hello')", cwd=self.work)
            with self.assertRaisesRegex(cr.Failed, "ended with 7"):
                cr.command(log, sys.executable, "-c", "import sys; sys.exit(7)", cwd=self.work,
                           env={"X": "1"})
        self.assertIn("hello", path.read_text())

    @unittest.skipUnless(cr.effective_user() == 0, "needs root to become somebody else")
    def test_commands_as_somebody_else_have_no_root_left(self):
        os.chmod(self.base, 0o755)
        os.chmod(self.work, 0o755)
        path = self.work / "x.log"
        with open(path, "wb") as log:
            cr.command(log, sys.executable, "-c",
                       "import os; print(os.getuid(), os.getgroups(), sorted(k for k in os.environ if 'SECRET' in k))",
                       cwd="/", user="nobody")
        last = path.read_text().splitlines()[-1]
        self.assertFalse(last.startswith("0 "), last)
        self.assertTrue(last.endswith("[]"), last)

    def test_the_updated_site_is_the_new_one_and_keeps_private_files(self):
        """step_update on a small project: leftovers that change the build, a page that fails."""
        def tree(version, answer="200 OK", inventory="{'a': 1}"):
            return [("tools/build_native_idf.py", f"def inventory():\n    return {inventory}\n"),
                    ("backend/verify_deployment.py", "print('Extracted website matches x')\n"),
                    ("backend/passenger_wsgi.py",
                     "def application(env, start):\n"
                     f"    start('{answer}', [])\n    return [b'v{version}']\n")]
        leftovers = "sorted(p.name for p in __import__('pathlib').Path('firmware').glob('*'))"

        def rehearse(new, old):
            shutil.rmtree(self.work / "tree", ignore_errors=True)
            c = self.context(previous=[self.base / "old.zip"])
            project_zip(c.zip, new)
            project_zip(c.previous[0], old)
            cr.unpack(c.zip, c.tree)
            with open(self.work / "u.log", "wb") as log:
                cr.step_update(c, log)

        rehearse(tree("1.2.3"), tree("1.2.2"))
        self.assertFalse((self.work / "site").exists())
        with self.assertRaisesRegex(cr.Failed, "files left by"):
            rehearse(tree("1.2.3", inventory=leftovers) + [("firmware/new.hpp", "")],
                     [("firmware/gone.hpp", "")])
        with self.assertRaisesRegex(cr.Failed, "does not answer"):
            rehearse(tree("1.2.3", answer="500 No"), tree("1.2.2"))
        with self.assertRaisesRegex(cr.Failed, "does not answer"):  # the releases page is old
            rehearse(tree("1.2.2"), tree("1.2.2"))
        with self.assertRaisesRegex(cr.Failed, "name an older ZIP"):
            cr.step_update(self.context(), io.BytesIO())

    @unittest.skipUnless(shutil.which("git"), "needs git")
    def test_a_check_in_over_an_older_version(self):
        def tree(version, passes=True):
            return [("tools/package.py", f"import sys; sys.exit({int(not passes)})\n"),
                    ("tools/version.py", f"print('{version}')\n"),
                    ("tools/verify_handoff.py", "import os; assert not os.path.exists('late.md')\n")]
        c = self.context(previous=[self.base / "old.zip"])
        project_zip(c.previous[0], tree("1.2.2"))
        project_zip(c.zip, tree("1.2.3"))
        path = self.work / "c.log"
        with open(path, "wb") as log:
            cr.step_checkin(c, log)
        self.assertIn("1.2.3", path.read_text().splitlines())
        self.assertFalse((self.work / "clone").exists())
        project_zip(c.zip, tree("1.2.3", passes=False))
        with open(path, "wb") as log, self.assertRaisesRegex(cr.Failed, "ended with 1"):
            cr.step_checkin(c, log)
        # What an older version left behind is in the clone as well.
        project_zip(c.previous[0], [*tree("1.2.2"), ("late.md", "")])
        project_zip(c.zip, tree("1.2.3"))
        with open(path, "wb") as log, self.assertRaises(cr.Failed):
            cr.step_checkin(c, log)

    def test_a_build_from_other_sources_is_noticed(self):
        project_zip(self.base / "Meshable-v1.2.3.zip", [("firmware/a.cpp", "int a;")])
        c = self.context(sdk=self.base)
        cr.unpack(c.zip, c.tree)
        right = {"firmware/a.cpp": cr.digest(c.tree / "firmware/a.cpp")}

        def built(used):
            def run(log, script, slot, *words, **settings):
                self.assertEqual(stat.S_IMODE(slot.stat().st_mode), 0o700)
                self.assertEqual(slot.name, "build-v3")
                self.assertIn("--candidate", words)
                (slot / "source-inventory.json").write_text(json.dumps(used))
            return run

        step = cr.host_build("build-v{n}")
        with open(self.work / "b.log", "wb") as log:
            with mock.patch.object(cr, "python", built(right)):
                step(c, log)
                step(c, log)  # an interrupted slot is replaced
            for used in ({"firmware/a.cpp": "0" * 64}, {}):
                with mock.patch.object(cr, "python", built(used)), \
                        self.assertRaisesRegex(cr.Failed, "other sources"):
                    step(c, log)

    def test_arguments(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(cr.main(["--list"]), 0)
        self.assertEqual(len(out.getvalue().splitlines()), len(cr.STEPS))
        for words in ([], ["--work", str(self.work), "--only", "nonsense"],
                      ["--work", str(cr.ROOT / "x")]):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                cr.main(words)
        with ZipFile(self.base / "bad.zip", "w") as z:
            z.writestr("../x", "x")
        with contextlib.redirect_stdout(out):
            self.assertEqual(cr.main(["--work", str(self.work), "--zip", str(self.base / "bad.zip")]), 1)
        self.assertIn("unsafe entry", out.getvalue())


if __name__ == "__main__":
    unittest.main()
