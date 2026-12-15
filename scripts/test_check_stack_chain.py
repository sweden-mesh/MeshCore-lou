#!/usr/bin/env python3
"""Tests of scripts/check_stack_chain.py.   python3 scripts/test_check_stack_chain.py"""
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import check_stack_chain as csc  # noqa: E402


def node(title, name, size=None, qual="static"):
    s = f"\\n{size} bytes ({qual})" if size is not None else ""
    return f'node: {{ title: "{title}" label: "{name}\\na.cpp:1:1{s}" }}\n'


def edge(a, b):
    return f'edge: {{ sourcename: "{a}" targetname: "{b}" }}\n'


# loop(100) -> a(200) -> c(300); loop -> b(50); a -> __indirect_call; v(400) -> c; r -> r (recursion)
GRAPH = [node("loop", "void loop()", 100), node("_Z1av", "void Ns::a()", 200), node("_Z1bv", "void b()", 50),
         node("_Z1cv", "void c()", 300), node("_Z1vv", "virtual void X::v()", 400), node("_Z1rv", "void r()", 8),
         node("memset", "memset"), node("__indirect_call", "Indirect Call Placeholder"),
         edge("loop", "_Z1av"), edge("loop", "_Z1bv"), edge("_Z1av", "_Z1cv"), edge("_Z1av", "__indirect_call"),
         edge("_Z1vv", "_Z1cv"), edge("_Z1cv", "memset"), edge("_Z1bv", "_Z1rv"), edge("_Z1rv", "_Z1rv")]


class Chain(unittest.TestCase):
    def setUp(self):
        self.frames, self.labels, self.edges, self.dyn = csc.read_graph([GRAPH])

    def test_frames_read(self):
        self.assertEqual(self.frames["_Z1cv"], 300)
        self.assertNotIn("memset", self.frames)

    def test_deepest_sums_by_hand(self):
        total, path, rec, ind = csc.deepest("loop", self.frames, self.edges)
        self.assertEqual((total, path), (600, ["loop", "_Z1av", "_Z1cv"]))
        self.assertTrue(ind)

    def test_recursion_is_cut_and_named(self):
        total, _path, rec, _ind = csc.deepest("_Z1bv", self.frames, self.edges)
        self.assertEqual((total, rec), (58, {"_Z1rv"}))

    def test_path_to_stops_before_the_target(self):
        self.assertEqual(csc.path_to("loop", "_Z1cv", self.frames, self.edges), (300, ["loop", "_Z1av"]))
        self.assertIsNone(csc.path_to("_Z1cv", "loop", self.frames, self.edges))

    def test_resolve_by_qualified_name(self):
        self.assertEqual(csc.resolve("Ns::a", self.frames, self.labels, self.edges), "_Z1av")
        self.assertEqual(csc.resolve("X::v", self.frames, self.labels, self.edges), "_Z1vv")
        self.assertIsNone(csc.resolve("a", self.frames, self.labels, self.edges))   # 'Ns::a' only after ::
        self.assertIsNone(csc.resolve("nothing", self.frames, self.labels, self.edges))

    def test_resolve_refuses_an_ambiguous_name(self):
        labels = dict(self.labels, _Z2av="void Ns::a(int)")
        self.assertIsNone(csc.resolve("Ns::a", self.frames, labels, self.edges))


class Main(unittest.TestCase):
    def run_main(self, *entries, percent=75):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "x.ci"), "w") as f:
                f.writelines(GRAPH)
            args = [d, "--percent", str(percent)]
            for e in entries:
                args += ["--entry", e]
            return csc.main(args)

    def test_limit_is_percent_of_stack(self):
        self.assertEqual(self.run_main("loop=800"), 0)    # 600 <= 600
        self.assertEqual(self.run_main("loop=799"), 1)    # 600 > 599

    def test_joined_chain_over_a_virtual_hop(self):
        # The graph does not reach v from loop, so loop counts its own 100, then v's deepest
        # 400 + 300: 800 in all.
        self.assertEqual(self.run_main("loop+X::v=1066"), 1)   # 800 > 799
        self.assertEqual(self.run_main("loop+X::v=1067"), 0)   # 800 <= 800

    def test_unknown_entry_and_empty_build(self):
        self.assertEqual(self.run_main("nothing=4096"), 2)
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(csc.main([d, "--entry", "loop=4096"]), 2)


if __name__ == "__main__":
    unittest.main()
