import shutil
import unittest

import stack_depth


def node(name, size, kind="static"):
    return f'node: {{ title: "{name}" label: "{name}\\nfile.cpp:1:2\\n{size} bytes ({kind})\\n0 dynamic objects" }}'


def edge(a, b):
    return f'edge: {{ sourcename: "{a}" targetname: "{b}" label: "file.cpp:1:2" }}'


class StackDepthTest(unittest.TestCase):
    def test_adds_up_the_deepest_chain(self):
        g = stack_depth.Graph(["\n".join([
            node("a", 100), node("b", 50), node("c", 400), node("d", 500),
            edge("a", "b"), edge("b", "c"), edge("a", "d")])])
        self.assertEqual(g.deepest("d"), (500, ("d",)))
        self.assertEqual(g.deepest("a"), (600, ("a", "d")))
        g = stack_depth.Graph([node("a", 100) + edge("a", "b"), node("b", 50) + edge("b", "c"), node("c", 600)])
        self.assertEqual(g.deepest("a"), (750, ("a", "b", "c")))

    def test_unknown_callee_costs_nothing_and_recursion_ends(self):
        g = stack_depth.Graph(["\n".join([node("a", 10), edge("a", "memcpy"), edge("a", "a")])])
        self.assertEqual(g.deepest("a")[0], 10)
        self.assertEqual(g.cycles, {"a"})

    def test_virtual_calls_cost_the_deepest_implementation(self):
        load, save = "_ZN8meshable8contacts13IdentityStore4loadERNS0_5SavedE", "_ZN8meshable8contacts13IdentityStore4saveERKNS0_5SavedE"
        g = stack_depth.Graph(["\n".join([
            node("a", 10), edge("a", "__indirect_call"), node(load, 300), node(save, 200), node("x", 250),
            edge(save, "x"), edge(load, "__indirect_call")])])
        self.assertEqual(g.deepest("a")[0], 460)

    def test_probe_roots_have_limits(self):
        g = stack_depth.Graph(["\n".join([
            node("_Z12main_serviceRN8meshable8contacts3AppEm", 9000), node("file.cpp:_ZN1a7SignJob3runEv", 9000), node("other", 9000)])])
        self.assertEqual({limit for _, limit in stack_depth.roots(g)}, {stack_depth.MAIN_LIMIT, stack_depth.JOB_LIMIT})

    @unittest.skipUnless(shutil.which("g++"), "needs GCC")
    def test_the_devices_call_chains_fit_their_stacks(self):
        text = stack_depth.compile_probe()
        if text is None:
            self.skipTest("this compiler cannot report call graphs")
        g = stack_depth.Graph([text])
        found = stack_depth.roots(g)
        names = " ".join(t for t, _ in found)
        for expected in ("main_service", "main_input", "main_draw", "main_touch", "main_settings", "SignJob",
                         "VerifyJob", "KxJob", "PkiJob", "PubJob", "CoreKeyJob"):
            self.assertIn(expected, names)
        for title, limit in found:
            size, chain = g.deepest(title)
            self.assertLessEqual(size, limit, "\n".join([title, *(f"{g.size.get(n, 0):6d} {n}" for n in chain)]))
        self.assertEqual(g.unbounded, set(), "a frame whose size is only known when it runs")


if __name__ == "__main__":
    unittest.main()
