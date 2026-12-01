"""Unit tests of `rigor lane-mutants` that need no Buck2 (selftest/mutants_lane.sh has the rest)."""

import argparse
import os
import unittest
from unittest import mock

from rigor_lib import approval_args, approvals, grade_context, grade_mutants, lane_mutants
from rigor_lib.errors import InternalError
from tests.helpers import Repo, TempDirTestCase


def module(label):
    return grade_mutants.Module(label, ("//a:t",), ())


class LaneMutantsTests(unittest.TestCase):
    def test_package_label_gets_its_default_target(self):
        self.assertEqual(lane_mutants.normalise("//core/util"), "//core/util:util")
        self.assertEqual(lane_mutants.normalise("//core:extra"), "//core:extra")

    def test_bad_labels_are_refused(self):
        for label in ("core:x", "//a b", "//", "x//a:b"):
            with self.assertRaises(InternalError, msg=label):
                lane_mutants.normalise(label)

    def test_select_keeps_the_grade_modules_in_the_order_asked(self):
        planned = [module("//a:a"), module("//b:b")]
        chosen = lane_mutants.select(planned, ["//b:b"])
        self.assertEqual(chosen, [module("//b:b")])
        self.assertEqual(lane_mutants.select(planned, ["//b:b", "//a:a"]), [planned[1], planned[0]])
        self.assertEqual(grade_mutants.build_file_text(chosen), grade_mutants.build_file_text([planned[1]]))

    def test_unknown_module_names_the_choices(self):
        with self.assertRaisesRegex(InternalError, "not a mutated module.*//a:a"):
            lane_mutants.select([module("//a:a")], ["//c:c"])


class PrepareTests(TempDirTestCase):
    """#358: the lane resolves the approvals as `clone` does, so the mutants gate it runs can read them."""

    def prepare(self, approvals_dir):
        repo = Repo(self.tmp / "repo")
        repo.write("core/a.c", "int a;\n")
        repo.commit("one")
        (self.tmp / "product.toml").write_text('name = "p"\n[layout]\ninclude = ["core/**"]\n', encoding="utf-8")
        args = argparse.Namespace(repo=str(repo.root), head=None, work=str(self.tmp / "work"),
                                  product=str(self.tmp / "product.toml"), approvals=approvals_dir, uncached=False,
                                  allowed_signers=approval_args.DEFAULT_ALLOWED_SIGNERS)
        with mock.patch.object(grade_context, "seal_process_environment"):
            return lane_mutants._prepare(args)

    def read(self, g):
        """What `grade_mutants.judge` hands `rigor mutants`: the file `clone` (here the lane) resolved."""
        return approval_args.load_from_args(argparse.Namespace(resolved_approvals=g.approvals_resolved))

    def test_without_approvals_the_mutants_gate_reads_an_empty_set(self):
        g = self.prepare(None)
        self.assertEqual(os.path.dirname(g.approvals_resolved), str(self.tmp / "work"))
        loaded = self.read(g)
        self.assertEqual((loaded.valid, loaded.problems), ([], []))

    def test_the_lane_s_approvals_are_verified_for_its_head(self):
        directory = self.tmp / "approvals"
        directory.mkdir()
        (directory / ("a" * 64 + ".json")).write_text("{}", encoding="utf-8")
        loaded = self.read(self.prepare(str(directory)))
        self.assertEqual([p["reason"] for p in loaded.problems], ["unsigned"])

    def test_an_approvals_error_reaches_the_gate_that_reads_them(self):
        g = self.prepare(str(self.tmp / "missing"))
        with self.assertRaisesRegex(InternalError, "approvals path is not a directory"):
            self.read(g)


if __name__ == "__main__":
    unittest.main()
