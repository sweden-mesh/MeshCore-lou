#!/usr/bin/env python3
"""Tests of scripts/check_stack_frames.py.   python3 scripts/test_check_stack_frames.py"""
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import check_stack_frames as csf  # noqa: E402

FORK = {"AutoReply.cpp"}
ALLOW = [("ge.c", "ge_double_scalarmult_vartime"), ("JWTHelper.cpp", "createAuthToken")]


def frame(file, func, size, qual="static"):
    return (file, func, size, qual)


class Frames(unittest.TestCase):
    def test_fork_frame_at_limit_fails(self):
        f, _, _ = csf.check([frame("AutoReply.cpp", "void a()", 2048)], FORK, ALLOW)
        self.assertEqual(len(f), 1)

    def test_fork_frame_below_limit_passes(self):
        self.assertEqual(csf.check([frame("AutoReply.cpp", "void a()", 2047)], FORK, ALLOW), ([], [], []))

    def test_fork_dynamic_frame_fails(self):
        f, _, _ = csf.check([frame("AutoReply.cpp", "void a()", 48, "dynamic,bounded")], FORK, ALLOW)
        self.assertEqual(len(f), 1)

    def test_upstream_dynamic_is_not_ours(self):
        self.assertEqual(csf.check([frame("Psychic.cpp", "void b()", 240, "dynamic")], FORK, ALLOW),
                         ([], [], []))

    def test_upstream_allowlisted_frame_is_listed_not_failed(self):
        f, allowed, new = csf.check([frame("ge.c", "ge_double_scalarmult_vartime", 2336),
                                     frame("JWTHelper.cpp", "static bool JWTHelper::createAuthToken(int)", 2096)],
                                    FORK, ALLOW)
        self.assertEqual((len(f), len(allowed), len(new)), (0, 2, 0))

    def test_upstream_unlisted_frame_is_new_not_failed(self):
        f, allowed, new = csf.check([frame("Other.cpp", "void big()", 4000)], FORK, ALLOW)
        self.assertEqual((len(f), len(allowed), len(new)), (0, 0, 1))

    def test_allowlist_name_must_be_the_whole_function_name(self):
        self.assertFalse(csf.matches("void createAuthTokenV2(int)", "createAuthToken"))
        self.assertFalse(csf.matches("void X::Y::createAuthToken(int)", "Y"))
        self.assertTrue(csf.matches("static bool JWTHelper::createAuthToken(int)", "createAuthToken"))

    def test_allowlist_needs_the_same_file(self):
        _, allowed, new = csf.check([frame("other.c", "ge_double_scalarmult_vartime", 2336)], FORK, ALLOW)
        self.assertEqual((len(allowed), len(new)), (0, 1))


class Files(unittest.TestCase):
    def test_su_line(self):
        self.assertEqual(csf.parse_su_line("src/a/FilterHooks.cpp:30:6:void Fork::filterBegin()\t208\tstatic\n"),
                         ("FilterHooks.cpp", "void Fork::filterBegin()", 208, "static"))

    def test_allowlist_line_without_reason_is_an_error(self):
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as t:
            t.write("# c\nge.c\tge_double_scalarmult_vartime\t \n")
        try:
            with self.assertRaises(ValueError):
                csf.read_allowlist(t.name)
        finally:
            os.unlink(t.name)

    def test_shipped_allowlist_reads(self):
        self.assertEqual(len(csf.read_allowlist(os.path.join(ROOT, "scripts", "stack-allowlist.txt"))), 2)

    def test_main_exit_codes(self):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "fork.txt"), "w") as f:
                f.write("examples/simple_repeater/AutoReply.cpp\n")
            with open(os.path.join(d, "allow.txt"), "w") as f:
                f.write("")
            os.makedirs(os.path.join(d, "b"))
            su = os.path.join(d, "b", "x.su")
            args = [os.path.join(d, "b"), "--fork-files", os.path.join(d, "fork.txt"),
                    "--allowlist", os.path.join(d, "allow.txt")]
            self.assertEqual(csf.main(args), 2)   # no .su files
            with open(su, "w") as f:
                f.write("AutoReply.cpp:1:1:void a()\t100\tstatic\nUp.cpp:1:1:void u()\t3000\tstatic\n")
            self.assertEqual(csf.main(args), 0)
            with open(su, "a") as f:
                f.write("AutoReply.cpp:9:1:void b()\t2100\tstatic\n")
            self.assertEqual(csf.main(args), 1)


if __name__ == "__main__":
    unittest.main()
