"""`rigor fuzz`: the findings, on hand-made facts and results."""

import json

from rigor_lib import fuzz_gate
from tests import test_fuzz_gate_helpers as h
from tests.helpers import GATE_DIR, TempDirTestCase, run_rigor


class FuzzGateTests(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.policy = h.policy_file(self.tmp / "policy.toml")
        self.facts = h.default_facts(self.tmp / "facts")
        self.results = self.tmp / "results"
        self.out = self.tmp / "out.json"

    def empty_results(self):
        self.results.mkdir()
        (self.results / "index.json").write_text("{}")

    def judge(self, code, regressions=None):
        args = ["fuzz", "--results", self.results, "--policy", self.policy, "--facts", self.facts, "--out", self.out]
        if regressions is not None:
            args += ["--regressions", regressions]
        outcome = run_rigor(args)
        self.assertExit(outcome, code)
        return outcome

    def test_a_passing_run_passes_with_the_info_for_an_empty_corpus(self):
        h.passing_results(self.results)
        self.judge(0)
        self.assertEqual(h.rules(self.out), ["fuzz-empty-corpus"])
        self.assertEqual(h.findings(self.out, "fuzz-empty-corpus")[0]["severity"], "info")

    def test_a_replayed_corpus_has_no_info(self):
        h.write_run(self.results, "fz", h.FUZZ, h.stats_doc(corpus_files=1, replayed=1), replayed=[h.SHA_A])
        self.judge(0)
        self.assertEqual(h.rules(self.out), [])

    def test_a_budget_crash(self):
        h.write_run(self.results, "fz", h.FUZZ, h.stats_doc(runs_done=16283, sha=h.SHA_A), verdict="fail rc=1",
                    report=h.CRASH_REPORT)
        self.judge(1)
        (crash,) = h.findings(self.out, "fuzz-crash")
        self.assertEqual((crash["target"], crash["phase"], crash["reproducer_sha256"], crash["top_frame"]),
                         (h.FUZZ, "budget", h.SHA_A, "parse_run p/parse.c:15:22"))

    def test_a_replay_crash(self):
        h.write_run(self.results, "fz", h.FUZZ, h.stats_doc(runs_done=0, corpus_files=2, replayed=1, phase="replay", sha=h.SHA_B),
                    verdict="fail rc=1", report=h.CRASH_REPORT, replayed=[h.SHA_A])
        self.judge(1)
        self.assertEqual(h.findings(self.out, "fuzz-crash")[0]["phase"], "replay")

    def test_a_failure_without_a_frame_has_an_empty_top_frame(self):
        h.write_run(self.results, "fz", h.FUZZ, h.stats_doc(runs_done=0), verdict="fail rc=77", report="fuzz: x\n")
        self.judge(1)
        self.assertEqual(h.findings(self.out, "fuzz-crash")[0]["top_frame"], "")

    def test_a_short_run_without_a_crash(self):
        h.passing_results(self.results, runs_done=199999)
        self.judge(1)
        self.assertIn("fuzz-short", h.rules(self.out))

    def test_the_policy_budget_is_what_a_run_must_reach(self):
        h.policy_file(self.policy, '[module."%s"]\nfuzz = true\nfuzz_runs = 1000\n' % h.LIB)
        h.passing_results(self.results, runs_done=1000)
        self.judge(0)
        h.policy_file(self.policy, '[module."%s"]\nfuzz = true\nfuzz_runs = 1001\n' % h.LIB)
        self.judge(1)

    def test_a_module_without_a_target_is_missing(self):
        h.write_facts(self.tmp / "f2", [h.facts_doc(h.LIB, "c_library", [h.unit(defined=["parse_run"])])])
        self.facts = self.tmp / "f2"
        self.empty_results()
        self.judge(1)
        (missing,) = h.findings(self.out, "fuzz-missing")
        self.assertEqual(missing["module"], h.LIB)

    def test_a_target_whose_harness_calls_nothing(self):
        self.facts = h.default_facts(self.tmp / "f3", calls=False)
        h.passing_results(self.results)
        self.judge(1)
        (nocall,) = h.findings(self.out, "fuzz-harness-no-call")
        self.assertEqual((nocall["target"], nocall["module"]), (h.FUZZ, h.LIB))

    def test_a_required_target_without_results(self):
        self.empty_results()
        self.judge(1)
        self.assertEqual(h.findings(self.out, "fuzz-not-run")[0]["target"], h.FUZZ)

    def test_a_regression_input_that_was_not_replayed(self):
        h.write_run(self.results, "fz", h.FUZZ, h.stats_doc(corpus_files=1, replayed=1), replayed=[h.SHA_A])
        reg = self.tmp / "reg.json"
        reg.write_text(json.dumps({h.FUZZ: [h.SHA_A, h.SHA_B]}))
        self.judge(1, reg)
        (missing,) = h.findings(self.out, "fuzz-regression-missing")
        self.assertEqual((missing["target"], missing["sha256"]), (h.FUZZ, h.SHA_B))

    def test_a_regression_list_for_a_vanished_target_is_missing_too(self):
        h.passing_results(self.results)
        reg = self.tmp / "reg.json"
        reg.write_text(json.dumps({"//p:gone": [h.SHA_A]}))
        self.judge(1, reg)
        self.assertEqual(h.findings(self.out, "fuzz-regression-missing")[0]["target"], "//p:gone")

    def test_findings_are_byte_identical_on_rerun_and_counts_are_metadata(self):
        h.write_run(self.results, "fz", h.FUZZ, h.stats_doc(runs_done=77, sha=h.SHA_A), verdict="fail rc=1", report=h.CRASH_REPORT)
        self.judge(1)
        first = self.out.read_bytes()
        self.judge(1)
        self.assertEqual(first, self.out.read_bytes())
        document = json.loads(first)
        self.assertEqual(document["metadata"]["targets"][h.FUZZ]["runs_done"], 77)
        self.assertNotIn("77", json.dumps(document["findings"]))

    def test_the_budget_constants_match_the_rules(self):
        self.assertEqual(h.default_budget_from_bzl(GATE_DIR.parent), (fuzz_gate.DEFAULT_RUNS, fuzz_gate.MAX_RUNS))


class ProductFrameTests(TempDirTestCase):
    """#402: the compiler names a source of the product cell from the project root (`product/p/parse.c`); the frame
    names it relative to the cell, through `cscan.ProductRoot`, and leaves every other path as written."""

    def crash(self, report, cell="product", root="./product"):
        results, out = self.tmp / ("r" + str(len(list(self.tmp.iterdir())))), self.tmp / "out.json"
        h.write_run(results, "fz", h.FUZZ, h.stats_doc(runs_done=1, sha=h.SHA_A), verdict="fail rc=1", report=report)
        outcome = run_rigor(["fuzz", "--results", results, "--policy", h.policy_file(self.tmp / "policy.toml"),
                             "--facts", h.default_facts(self.tmp / "facts"), "--product-cell", cell,
                             "--product-root", root, "--out", out])
        if outcome.code == 2:
            return ("exit 2", outcome.stdout + outcome.stderr)
        self.assertExit(outcome, 1)
        return h.findings(out, "fuzz-crash")[0]

    def frame(self, text, cell="product", root="./product"):
        found = self.crash("fuzz: x\n==PID==ERROR: AddressSanitizer: x\n    #0 0xADDR in %s\n" % text, cell, root)
        if isinstance(found, tuple):
            return found
        self.assertNotIn("frame_refused", found)
        return found["top_frame"]

    def test_the_cells_directory_is_taken_off_once(self):
        self.assertEqual(self.frame("parse_run product/p/parse.c:15:22"), "parse_run p/parse.c:15:22")
        self.assertEqual(self.frame("parse_run product/product/parse.c:15"), "parse_run product/parse.c:15")

    def test_a_product_at_the_project_root_keeps_every_path(self):
        self.assertEqual(self.frame("parse_run product/p/parse.c:15:22", "root", "."), "parse_run product/p/parse.c:15:22")

    def test_other_paths_stay_as_the_compiler_wrote_them(self):
        for text in ("parse_run gate/ctest/ctest.c:3:1", "parse_run x/product/parse.c:3", "parse_run productx/a.c:3",
                     "memcpy /usr/lib/llvm/asan.cpp:9", "parse_run buck-out/v2/gen/product/a.c:1", "parse_run",
                     "parse_run product"):
            self.assertEqual(self.frame(text), text)

    def test_a_path_that_leaves_the_cell_is_the_crash_as_written_with_the_reason(self):
        # #411: the product writes the frame's path, so a path the helper refuses is a finding, never exit 2.
        for text in ("parse_run product/../gate/rt/require.c:1:1", "parse_run product/buck-out/v2/x.c:1",
                     "parse_run product/.:1", "parse_run product/:1"):
            found = self.crash("fuzz: x\n==PID==ERROR: AddressSanitizer: x\n    #0 0xADDR in %s\n" % text)
            self.assertNotIsInstance(found, tuple, text)
            self.assertEqual(found["top_frame"], text)
            self.assertIn("is no source of the cell 'product'", found["frame_refused"])

    def test_a_line_directive_out_of_the_cell_in_a_real_report_is_a_crash(self):
        # #411: `#line 1 "product/../x.c"` in the harness's parser: the symbolized frame names that path.
        report = ("INFO: Seed: 1\n==4242==ERROR: AddressSanitizer: stack-buffer-overflow on address 0x7ffc0000 at pc 0x55"
                  " bp 0x7ffc sp 0x7ffc\nREAD of size 1 at 0x7ffc0000 thread T0\n"
                  "    #0 0x55d0c0de1234 in parse_run product/../x.c:1:41\n"
                  "    #1 0x55d0c0de5678 in LLVMFuzzerTestOneInput product/p/parse_fuzz.c:9:5\n"
                  "SUMMARY: AddressSanitizer: stack-buffer-overflow product/../x.c:1:41 in parse_run\n")
        found = self.crash(report)
        self.assertNotIsInstance(found, tuple)
        self.assertEqual((found["rule"], found["severity"], found["top_frame"], found["frame_refused"]),
                         ("fuzz-crash", "error", "parse_run product/../x.c:1:41",
                          "product/../x.c is no source of the cell 'product'"))
        self.assertEqual(self.crash(report, "cn_x", "./cn_x")["top_frame"], "parse_run product/../x.c:1:41")

    def test_a_bad_cell_root_is_refused(self):
        code, said = self.frame("parse_run product/p/parse.c:1", "product", "./other")
        self.assertIn("neither the project root nor the directory of the cell", said)
