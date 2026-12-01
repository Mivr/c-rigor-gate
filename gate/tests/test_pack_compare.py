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

    def edit(self, root, name, change):
        path = os.path.join(root, "c", *name.split("/"))
        with open(path, encoding="utf-8") as handle:
            document = json.load(handle)
        change(document)
        with open(path, "w", encoding="utf-8") as handle:
            json.dump(document, handle)

    def pair(self, tag=""):
        return (self.run_dir("old" + tag, "a" * 40, "c" * 40, "rigor-canaries.aaaa1111", "x"),
                self.run_dir("new" + tag, "d" * 40, "e" * 40, "rigor-canaries.bbbb2222", "y"))

    def test_a_changed_status_is_a_difference(self):
        old, new = self.pair()
        self.edit(new, "grade/results/build.json", lambda d: d.update(status="PASS"))
        self.assertEqual(self.compare(old, new)[1], [("c/grade/results/build.json", "content")])

    def test_a_volatile_name_inside_a_finding_is_compared(self):
        """`seconds`, `stderr_tail`, `manifest` and a scratch path are made equal only in metadata, never in a finding."""
        for key, old_value, new_value in (("seconds", 1, 999), ("stderr_tail", "a", "b"),
                                          ("manifest", [["gate/x", "1"]], [["gate/x", "2"]]),
                                          ("path", "/out/tmp/rigor-canaries.aaaa1111/x",
                                           "/out/tmp/rigor-canaries.bbbb2222/x")):
            old, new = self.pair(key)
            self.edit(old, "grade/results/build.json", lambda d: d["findings"][0].update({key: old_value}))
            self.edit(new, "grade/results/build.json", lambda d: d["findings"][0].update({key: new_value}))
            with self.subTest(key=key):
                self.assertEqual(self.compare(old, new)[1], [("c/grade/results/build.json", "content")])

    def test_the_gate_files_are_dropped_only_from_the_assemble_manifest(self):
        old, new = self.pair()
        self.edit(old, "grade/results/build.json", lambda d: d["metadata"].update(manifest=[["gate/y", "1"]]))
        self.edit(new, "grade/results/build.json", lambda d: d["metadata"].update(manifest=[["gate/y", "2"]]))
        self.assertEqual(self.compare(old, new)[1], [("c/grade/results/build.json", "content")])

    def test_the_verdict_core_is_compared(self):
        old, new = self.pair()
        self.edit(new, "verdict.json", lambda d: d["core"].update(status="PASS"))
        self.assertEqual(self.compare(old, new)[1], [("c/verdict.json", "content")])

    def test_an_empty_run_or_other_canaries_are_refused(self):
        old, _ = self.pair()
        empty = str(self.sub("empty"))
        for left, right in ((empty, old), (old, empty), (empty, empty)):
            with self.subTest(left=left, right=right):
                with self.assertRaisesRegex(pack_compare.Refused, "no canary"):
                    self.compare(left, right)
        other = self.run_dir("other", "f" * 40, "e" * 40, "rigor-canaries.cccc3333", "x")
        os.rename(os.path.join(other, "c"), os.path.join(other, "d"))
        with self.assertRaisesRegex(pack_compare.Refused, "different canaries"):
            self.compare(old, other)
        self.assertEqual(pack_compare.main([empty, old]), 1)


    def test_a_verdict_that_binds_another_head_than_the_grade_cloned_is_a_difference(self):
        """#403: the names are one id each per grade. With the old collection both heads became `<head>`."""
        old, new = self.pair()
        self.edit(new, "verdict.json", lambda d: d["core"]["inputs"].update(head="9" * 40))
        differences = self.compare(old, new)[1]
        self.assertIn(("c/grade", "the new run: c/verdict.json: head is %s, but %s elsewhere in the grade"
                       % ("9" * 40, "d" * 40)), differences)

    def test_the_grades_of_one_canary_keep_their_own_commits(self):
        """`hist-selftest` holds two grades: `grade/` with `verdict.json` and `control/` with `control.json`."""
        old, new = self.pair()
        for root, head in ((old, "1" * 40), (new, "2" * 40)):
            results = os.path.join(root, "c", "control", "results")
            os.makedirs(results)
            with open(os.path.join(results, "clone.json"), "w", encoding="utf-8") as handle:
                json.dump(result("clone", [], {"head": head}), handle)
            with open(os.path.join(root, "c", "control.json"), "w", encoding="utf-8") as handle:
                json.dump({"core": {"inputs": {"head": head}}, "core_sha256": head[:8]}, handle)
        stats, differences = self.compare(old, new)
        self.assertEqual(differences, [])
        self.assertEqual(stats["verdict equal after normalising"], 2)


if __name__ == "__main__":
    unittest.main()
