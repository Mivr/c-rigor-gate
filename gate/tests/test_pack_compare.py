"""tools/pack_compare.py (#359): two runs of the canary pack are equal when only what differs between any two runs
differs; a changed finding, status or metadata key is a difference."""

import importlib.util
import json
import os
import unittest

from tests.helpers import GATE_DIR, TempDirTestCase

spec = importlib.util.spec_from_file_location("pack_compare", GATE_DIR.parent / "tools" / "pack_compare.py")
pack_compare = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pack_compare)


def result(gate, findings, metadata, status="PASS"):
    return {"gate": gate, "status": status, "findings": findings, "metadata": metadata}


class PackCompare(TempDirTestCase):
    def run_dir(self, name, head, gate_sha, scratch, stderr, extra=None):
        """One kept pack run with one canary: clone, assemble, build and a verdict."""
        root = self.tmp / name
        results = root / "c" / "grade" / "results"
        results.mkdir(parents=True)
        files = {
            "clone": result("clone", [], {"head": head, "base": "b" * 40, "merge_base": "b" * 40}),
            "assemble": result("assemble", [], {"gate_sha": gate_sha, "manifest": [
                ["core/core.c", "1" * 64], ["gate/rigor_lib/x.py", gate_sha[:8]]]}),
            "build": result("build", [{"rule": "build-failed", "severity": "error", "target": "root//core:t"}],
                            dict({"seconds": 3, "stderr_tail": stderr, "log": "/out/tmp/%s/c/log" % scratch,
                                  "commit": head}, **(extra or {})), "FAIL"),
        }
        for gate, document in files.items():
            (results / (gate + ".json")).write_text(json.dumps(document), encoding="utf-8")
        verdict = {"core": {"inputs": {"head": head, "gate_sha": gate_sha}, "status": "FAIL"}, "core_sha256": head[:8]}
        (root / "c" / "verdict.json").write_text(json.dumps(verdict), encoding="utf-8")
        tree = root / "c" / "grade" / "tree" / "gate" / "results"   # a grading tree is never compared
        tree.mkdir(parents=True)
        (tree / "x.json").write_text(head, encoding="utf-8")
        return str(root)

    def compare(self, old, new):
        return pack_compare.compare(pack_compare.load(old), pack_compare.load(new))

    def test_two_runs_of_the_same_code_are_equal(self):
        old = self.run_dir("old", "a" * 40, "c" * 40, "rigor-canaries.aaaa1111", "[12:00] Build ID: 1")
        new = self.run_dir("new", "d" * 40, "e" * 40, "rigor-canaries.bbbb2222", "[13:00] Build ID: 2")
        stats, differences = self.compare(old, new)
        self.assertEqual(differences, [])
        self.assertEqual((stats["canaries"], stats["result equal after normalising"],
                          stats["verdict equal after normalising"]), (1, 3, 1))

    def test_a_changed_metadata_key_is_a_difference(self):
        old = self.run_dir("old", "a" * 40, "c" * 40, "rigor-canaries.aaaa1111", "x")
        new = self.run_dir("new", "d" * 40, "e" * 40, "rigor-canaries.bbbb2222", "y", extra={"targets": ["//x:y"]})
        self.assertEqual(self.compare(old, new)[1], [("c/grade/results/build.json", "content")])

    def test_a_changed_finding_or_a_missing_file_is_a_difference(self):
        old = self.run_dir("old", "a" * 40, "c" * 40, "rigor-canaries.aaaa1111", "x")
        new = self.run_dir("new", "d" * 40, "e" * 40, "rigor-canaries.bbbb2222", "x")
        path = os.path.join(new, "c", "grade", "results", "build.json")
        with open(path, encoding="utf-8") as handle:
            document = json.load(handle)
        document["findings"][0]["target"] = "root//core:u"
        with open(path, "w", encoding="utf-8") as handle:
            json.dump(document, handle)
        os.unlink(os.path.join(new, "c", "grade", "results", "clone.json"))
        self.assertEqual(sorted(self.compare(old, new)[1]), [
            ("c/grade/results/build.json", "content"), ("c/grade/results/clone.json", "only in the old run")])

    def test_a_product_file_of_the_assemble_manifest_is_compared(self):
        old = self.run_dir("old", "a" * 40, "c" * 40, "rigor-canaries.aaaa1111", "x")
        new = self.run_dir("new", "d" * 40, "e" * 40, "rigor-canaries.bbbb2222", "x")
        path = os.path.join(new, "c", "grade", "results", "assemble.json")
        with open(path, encoding="utf-8") as handle:
            document = json.load(handle)
        document["metadata"]["manifest"][0][1] = "2" * 64
        with open(path, "w", encoding="utf-8") as handle:
            json.dump(document, handle)
        self.assertEqual(self.compare(old, new)[1], [("c/grade/results/assemble.json", "content")])


if __name__ == "__main__":
    unittest.main()
