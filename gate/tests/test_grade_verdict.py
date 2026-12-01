"""T021: `grade.write_verdict`, signing policy, and `rigor verify` (throwaway keys, no Buck2)."""

import json
import os
import pathlib
import shutil
import subprocess
from types import SimpleNamespace
from unittest import mock

from rigor_lib import approval_args, approvals, grade, grade_steps, jsonio, verdict, witness_bundle
from rigor_lib.errors import InternalError
from tests.helpers import GATE_DIR, TempDirTestCase, base_env, read_json, run_rigor
from tests.test_verdict_inputs import Fixture, HEAD, GATE, WITNESS_FIXTURE, WORKER_IMAGE


def passing_results(directory, order):
    for gate_id in order:
        doc = {"gate": gate_id, "status": "PASS", "findings": [], "metadata": {}}
        (directory / (gate_id + ".json")).write_text(json.dumps(doc))


class GradeVerdict(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.fixture = Fixture(str(self.tmp))
        self.order_bytes = (GATE_DIR / "order.txt").read_bytes()
        self.order = verdict.parse_order(self.order_bytes)
        self.results = self.sub("results")
        self.out = self.tmp / "verdict.json"

    def grading(self, results=True):
        g, documents = self.fixture.grading()
        if results:
            passing_results(self.results, self.order)
            for gate_id in ("clone", "assemble"):
                doc = {"gate": gate_id, "status": "PASS", "findings": [], "metadata": documents[gate_id]["metadata"]}
                (self.results / (gate_id + ".json")).write_text(json.dumps(doc))
        g.order_bytes = self.order_bytes
        g.results = str(self.results)
        g.args.verdict_out = str(self.out)
        g.args.order_file = str(GATE_DIR / "order.txt")
        g.args.allowed_signers = "signers"
        return g

    def test_a_pass_binds_the_inputs_and_uncached_stays_top_level(self):
        code = grade.write_verdict(self.grading())
        core = read_json(self.out)["core"]
        self.assertEqual((code, core["overall"]), (0, "PASS"))
        self.assertEqual(core["inputs"], self.fixture.inputs())
        self.assertIs(core["uncached"], False)
        self.assertEqual(core["inputs"]["head"], HEAD)
        self.assertEqual(core["inputs"]["gate_sha"], GATE)

    def test_the_order_bytes_used_are_the_ones_hashed_by_the_caller_not_the_file_now(self):
        g = self.grading()
        g.order_bytes = b"".join((i + "\n").encode() for i in self.order[:-1])
        passing = [name for name in os.listdir(self.results)]
        self.assertTrue(passing)
        grade.write_verdict(g)
        self.assertEqual(len(read_json(self.out)["core"]["gates"]), len(self.order) - 1)

    def test_a_pass_with_an_unbound_input_is_an_internal_error(self):
        g = self.grading()
        meta = json.loads((self.results / "clone.json").read_text())
        del meta["metadata"]["merge_base"]
        (self.results / "clone.json").write_text(json.dumps(meta))
        with self.assertRaises(InternalError):
            grade.write_verdict(g)
        self.assertFalse(self.out.exists())

    def test_a_pass_without_a_pinned_worker_image_is_an_internal_error(self):
        """#363: a grade whose tree pinned no worker image never signs a PASS."""
        self.fixture.worker_image = None
        with self.assertRaises(InternalError):
            grade.write_verdict(self.grading())
        self.assertFalse(self.out.exists())

    def test_a_fail_may_have_null_inputs(self):
        g = self.grading(results=False)
        code = grade.write_verdict(g)
        core = read_json(self.out)["core"]
        self.assertEqual((code, core["overall"]), (1, "FAIL"))
        self.assertIsNone(core["inputs"]["head"])

    def test_a_dirty_gate_is_recorded_unsigned_and_never_verifies(self):
        self.fixture.gate_clean = False
        g = self.grading()
        self.assertEqual(grade.write_verdict(g), 0)
        self.assertIs(read_json(self.out)["core"]["inputs"]["gate_clean"], False)

    def run_grade(self, gate_clean):
        g = self.grading()
        g.gate_clean = gate_clean
        g.args.sign_key = "key"
        with mock.patch.object(grade, "start_grading", return_value=g), \
                mock.patch.object(grade, "run_gates", return_value=None), \
                mock.patch.object(grade.grade_context, "kill_daemon", return_value=0), \
                mock.patch.object(grade, "sign_verdict") as sign:
            code = grade.run(g.args)
        return code, sign

    def test_a_pass_without_a_witness_binds_null(self):
        self.fixture.file_hashes["witness_sha256"] = None
        self.assertEqual(grade.write_verdict(self.grading()), 0)
        self.assertIn("witness_sha256", read_json(self.out)["core"]["inputs"])
        self.assertIsNone(read_json(self.out)["core"]["inputs"]["witness_sha256"])

    def test_the_witness_tree_daemon_is_stopped_too(self):
        g = self.grading()
        g.args.sign_key = None
        g.gate_clean = True
        with mock.patch.object(grade, "start_grading", return_value=g), \
                mock.patch.object(grade, "run_gates", return_value=None), \
                mock.patch.object(grade.grade_context, "kill_daemon", return_value=0) as kill:
            grade.run(g.args)
        self.assertEqual([c.args for c in kill.call_args_list],
                         [(g.tree,), (os.path.join(g.work, "tree-witness"),)])

    def test_a_process_left_in_a_tree_is_an_internal_error_and_nothing_is_signed(self):
        # #357 review: a daemon that outlives the stop fails closed (exit 2), whichever tree it is in.
        for left in ((1, 0), (0, 2)):
            g = self.grading()
            g.gate_clean = True
            g.args.sign_key = "key"
            with mock.patch.object(grade, "start_grading", return_value=g), \
                    mock.patch.object(grade, "run_gates", return_value=None), \
                    mock.patch.object(grade.grade_context, "kill_daemon", side_effect=list(left)) as kill, \
                    mock.patch.object(grade, "sign_verdict") as sign:
                with self.assertRaisesRegex(InternalError, "still running in"):
                    grade.run(g.args)
            self.assertEqual(kill.call_count, 2)   # both trees were stopped before failing
            sign.assert_not_called()
            self.assertTrue(os.path.isfile(self.out))   # the verdict is written, unsigned, as for any internal error

    def test_signing_only_happens_for_a_clean_gate(self):
        code, sign = self.run_grade(True)
        self.assertEqual(code, 0)
        sign.assert_called_once()
        code, sign = self.run_grade(False)
        self.assertEqual(code, 0)
        sign.assert_not_called()


class Verify(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.key = str(self.tmp / "key")
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", self.key], check=True,
                       capture_output=True, env=base_env())
        pub = (self.tmp / "key.pub").read_text().split()
        self.signers = self.tmp / "signers"
        self.signers.write_text('signer namespaces="c-rigor-gate-verdict" %s %s\n' % (pub[0], pub[1]))
        self.verdict = self.tmp / "verdict.json"
        self.fixture = Fixture(str(self.tmp))

    def make(self, mutate_core=None, namespace="c-rigor-gate-verdict", sign=True, fixture=None):
        fixture = fixture or self.fixture
        core = verdict.build_core(["a"], {"a": {"status": "PASS", "findings": []}})
        core["uncached"] = fixture.uncached
        core["inputs"] = fixture.inputs()
        if mutate_core:
            mutate_core(core)
        document = {"core": core, "core_sha256": jsonio.sha256_hex(jsonio.canonical_dumps(core)),
                    "metadata": {}}
        self.verdict.write_bytes(jsonio.canonical_dumps(document))
        if sign:
            self.sign(self.key, namespace)

    def sign(self, key, namespace="c-rigor-gate-verdict"):
        sig = str(self.verdict) + ".sig"
        if os.path.exists(sig):
            os.unlink(sig)
        subprocess.run(["ssh-keygen", "-Y", "sign", "-n", namespace, "-f", key, str(self.verdict)],
                       check=True, capture_output=True, env=base_env())

    def verify(self, *extra):
        return run_rigor(["verify", "--verdict", self.verdict, "--allowed-signers", self.signers, *extra])

    def assertRejected(self, outcome, text):
        self.assertEqual(outcome.code, 1, outcome.stdout + outcome.stderr)
        self.assertIn(text, outcome.stdout)

    def test_a_signed_clean_pass_verifies_with_all_expectations(self):
        self.make()
        inputs = self.fixture.inputs()
        outcome = self.verify("--expect-head", HEAD, "--expect-gate", GATE,
                              "--expect-policy-sha", inputs["policy_sha256"])
        self.assertEqual(outcome.code, 0, outcome.stdout + outcome.stderr)
        self.assertIn("OK", outcome.stdout)

    def test_each_expectation_is_checked_on_its_own(self):
        self.make()
        self.assertRejected(self.verify("--expect-head", "e" * 40), "head is")
        self.assertRejected(self.verify("--expect-gate", "e" * 40), "gate_sha is")
        self.assertRejected(self.verify("--expect-policy-sha", "e" * 64), "policy_sha256 is")
        self.assertEqual(self.verify().code, 0)

    def test_no_signature_wrong_namespace_wrong_key(self):
        self.make(sign=False)
        self.assertRejected(self.verify(), "no signature")
        self.make(namespace="c-rigor-gate")
        self.assertRejected(self.verify(), "signature is not valid")
        other = str(self.tmp / "other")
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", other], check=True,
                       capture_output=True, env=base_env())
        self.make()
        self.sign(other)
        self.assertRejected(self.verify(), "signature is not valid")

    def test_a_tampered_file_after_signing_is_rejected(self):
        self.make()
        document = read_json(self.verdict)
        document["core"]["inputs"]["head"] = "e" * 40
        self.verdict.write_bytes(jsonio.canonical_dumps(document))
        self.assertRejected(self.verify(), "signature is not valid")

    def test_a_signed_document_whose_hash_does_not_match_its_core(self):
        self.make()
        document = read_json(self.verdict)
        document["core_sha256"] = "0" * 64
        self.verdict.write_bytes(jsonio.canonical_dumps(document))
        self.sign(self.key)
        self.assertRejected(self.verify(), "core_sha256 does not match")

    def test_a_signed_dirty_gate_pass_is_rejected(self):
        self.fixture.gate_clean = False
        self.make()
        self.assertRejected(self.verify(), "gate tree was dirty")

    def test_a_signed_fail_is_rejected(self):
        def fail(core):
            core["overall"] = "FAIL"
        self.make(fail)
        self.assertRejected(self.verify(), "not PASS")

    def test_a_verdict_without_inputs_is_rejected(self):
        self.make(lambda core: core.pop("inputs"))
        self.assertRejected(self.verify(), "no well-formed inputs")

    def test_a_null_required_input_is_rejected(self):
        def null(core):
            core["inputs"]["policy_sha256"] = None
        self.make(null)
        self.assertRejected(self.verify(), "policy_sha256 is missing")

    def test_the_worker_image_is_required_and_can_be_expected(self):
        """#363: `rigor verify` knows `worker_image_sha256`: a verdict without it (an older gate's) or with a null one
        is rejected, and `--expect-worker-image` accepts only that image."""
        self.make()
        self.assertEqual(self.verify("--expect-worker-image", WORKER_IMAGE).code, 0)
        self.assertRejected(self.verify("--expect-worker-image", "c" * 64), "worker_image_sha256 is %s" % WORKER_IMAGE)
        self.make(lambda core: core["inputs"].pop("worker_image_sha256"))
        self.assertRejected(self.verify(), "no well-formed inputs")
        self.make(lambda core: core["inputs"].update(worker_image_sha256=None))
        self.assertRejected(self.verify(), "input worker_image_sha256 is missing or malformed")

    def test_uncached_flag_must_agree_and_can_be_required(self):
        self.make()
        self.assertRejected(self.verify("--require-uncached"), "not an --uncached")
        self.fixture.uncached = True
        self.make()
        self.assertEqual(self.verify("--require-uncached").code, 0)

        def disagree(core):
            core["uncached"] = False
        self.make(disagree)
        self.assertRejected(self.verify(), "disagrees")

    def test_expect_witness_sha_accepts_only_that_bundle(self):
        wanted = self.fixture.inputs()["witness_sha256"]
        self.make()
        self.assertEqual(self.verify("--expect-witness-sha", wanted).code, 0)
        self.assertRejected(self.verify("--expect-witness-sha", "e" * 64), "witness_sha256 is %s" % wanted)

    def test_expect_witness_sha_rejects_a_grade_without_a_witness(self):
        self.fixture.file_hashes["witness_sha256"] = None
        self.make()
        self.assertEqual(self.verify().code, 0)
        self.assertRejected(self.verify("--expect-witness-sha", "e" * 64), "witness_sha256 is null")

    def test_a_malformed_witness_sha_is_rejected(self):
        def bad(core):
            core["inputs"]["witness_sha256"] = "short"
        self.make(bad)
        self.assertRejected(self.verify(), "witness_sha256 is missing or malformed")

    def test_require_tier_accepts_only_that_tier_and_the_tier_is_always_printed(self):
        self.make()   # a nightly grade
        outcome = self.verify()
        self.assertEqual(outcome.code, 0)
        self.assertIn("tier nightly", outcome.stdout)
        self.assertEqual(self.verify("--require-tier", "nightly").code, 0)
        self.assertRejected(self.verify("--require-tier", "merge"), "tier is nightly, expected merge")
        self.fixture.tier = "merge"
        self.make()
        outcome = self.verify("--require-tier", "nightly")
        self.assertRejected(outcome, "tier is merge, expected nightly")
        self.assertIn("tier merge", outcome.stdout)
        self.assertEqual(self.verify("--require-tier", "merge").code, 0)
        self.assertEqual(self.verify().code, 0)

    def test_a_forged_tier_breaks_the_signature_and_an_unknown_tier_is_malformed(self):
        self.fixture.tier = "merge"
        self.make()
        document = read_json(self.verdict)
        document["core"]["inputs"]["tier"] = "nightly"
        self.verdict.write_bytes(jsonio.canonical_dumps(document))
        self.assertRejected(self.verify("--require-tier", "nightly"), "signature is not valid")

        def odd(core):
            core["inputs"]["tier"] = "weekly"
        self.make(odd)
        self.assertRejected(self.verify(), "tier is missing or malformed")

    def test_an_unreadable_verdict_is_an_internal_error(self):
        outcome = run_rigor(["verify", "--verdict", self.tmp / "none.json", "--allowed-signers", self.signers])
        self.assertEqual(outcome.code, 2)


class GradeWitnessOption(TempDirTestCase):
    """`rigor grade --witness` end to end up to `clone` (no Buck2: the product repo does not exist, so
    `clone` is an internal error and the FAIL verdict still records the bound inputs)."""

    def grade(self, *extra):
        task = self.tmp / "task.toml"
        task.write_text('id = "t"\nallowed = ["**"]\n')
        self.work = self.tmp / "work"
        self.out = self.tmp / "verdict.json"
        return run_rigor(["grade", "--product-repo", self.tmp / "no-repo", "--base", "main", "--head", "main",
                          "--task", task, "--product", GATE_DIR.parent / "products" / "selftest" / "product.toml",
                          "--work", self.work, "--out", self.out, "--allow-dirty-gate", *extra])

    def bundle(self):
        target = self.tmp / "bundle"
        shutil.copytree(WITNESS_FIXTURE, target, symlinks=True)
        return target

    def test_a_bundle_is_snapshotted_and_bound(self):
        source = self.bundle()
        outcome = self.grade("--witness", source)
        self.assertExit(outcome, 2)
        self.assertIn("clone", outcome.stderr)
        inputs = read_json(self.out)["core"]["inputs"]
        self.assertEqual(inputs["witness_sha256"], witness_bundle.digest(witness_bundle.load(str(source))))
        copy = self.work / "inputs" / "witness"
        self.assertEqual(witness_bundle.digest(witness_bundle.load(str(copy))), inputs["witness_sha256"])

    def test_a_relative_bundle_path_is_made_absolute(self):
        names = ("product_repo", "task", "product", "approvals", "witness", "sign_key", "work", "verdict_out")
        args = SimpleNamespace(**{name: None for name in names})
        args.witness = "bundle"
        grade.absolute_arguments(args)
        self.assertEqual(args.witness, os.path.abspath("bundle"))

    def test_without_witness_the_input_is_null(self):
        outcome = self.grade()
        self.assertExit(outcome, 2)
        self.assertIsNone(read_json(self.out)["core"]["inputs"]["witness_sha256"])
        self.assertFalse((self.work / "inputs" / "witness").exists())

    def test_a_bad_bundle_is_exit_2_before_clone(self):
        source = self.bundle()
        os.symlink(source / "files" / "core" / "core.c", source / "files" / "core" / "alias.c")
        outcome = self.grade("--witness", source)
        self.assertExit(outcome, 2)
        self.assertIn("witness bundle: symlink", outcome.stderr)
        self.assertFalse(self.out.exists())
        self.assertFalse((self.work / "src").exists())
        self.assertEqual(os.listdir(self.work / "results"), [])

    def test_a_malformed_manifest_is_exit_2_before_clone(self):
        source = self.bundle()
        (source / "witness.toml").write_text("product = \"x\"\n")
        outcome = self.grade("--witness", source)
        self.assertExit(outcome, 2)
        self.assertIn("witness.toml", outcome.stderr)
        self.assertFalse(self.out.exists())
        self.assertEqual(os.listdir(self.work / "results"), [])


def g_resolved(tmp):
    return str(tmp / "approvals.resolved.json")


def approval(stem, kind="equivalent-mutant", scope="mutants/core#abc123"):
    return approvals.Approval(kind, scope, "why", "a" * 40, stem)


class UnusedApprovals(GradeVerdict):
    """T068: valid approvals no gate used are verdict-level `unused-approval` info findings."""

    def graded(self, valid, used=(), drop=(), approvals_dir="/a"):
        g = self.grading()
        g.args.approvals, g.src, g.head = approvals_dir, "/src", "a" * 40
        g.approvals_resolved = g_resolved(self.tmp)
        doc = {"gate": "mutants", "status": "PASS", "findings": [],
               "metadata": {"approvals_used": list(used)}}
        (self.results / "mutants.json").write_text(json.dumps(doc))
        for gate_id in drop:
            (self.results / (gate_id + ".json")).unlink()
        with mock.patch.object(grade.approvals, "load_resolved",
                               return_value=approvals.ApprovalSet(valid, [])) as load:
            code = grade.write_verdict(g)
        return code, read_json(self.out)["core"], load

    def test_an_approval_no_gate_used_is_reported_as_info_and_the_verdict_still_passes(self):
        # the T058 drift shape: the body changed, the mutant id no longer exists, nothing used the approval
        code, core, load = self.graded([approval("s1")], used=[])
        self.assertEqual((code, core["overall"]), (0, "PASS"))
        self.assertEqual(core["unused_approvals"], [{
            "rule": "unused-approval", "severity": "info", "kind": "equivalent-mutant", "stem": "s1",
            "scope": "mutants/core#abc123", "reason": "not_used"}])
        self.assertEqual(load.call_args.args, (g_resolved(self.tmp),))

    def test_a_used_approval_is_not_reported_and_the_rest_are_sorted(self):
        _, core, _ = self.graded([approval("s2"), approval("s1"), approval("s3")], used=["s2"])
        self.assertEqual([item["stem"] for item in core["unused_approvals"]], ["s1", "s3"])

    def test_a_gate_that_did_not_run_makes_the_report_fail_closed(self):
        _, core, _ = self.graded([approval("s1"), approval("s2")], used=["s2"], drop=["witness-tests"])
        self.assertEqual([(i["stem"], i["reason"]) for i in core["unused_approvals"]],
                         [("s1", "gate_not_run")])
        self.assertEqual(core["overall"], "FAIL")

    def test_the_entry_is_covered_by_the_core_hash(self):
        _, with_entry, _ = self.graded([approval("s1")])
        document = read_json(self.out)
        self.assertEqual(document["core_sha256"], jsonio.sha256_hex(jsonio.canonical_dumps(with_entry)))
        stripped = dict(with_entry, unused_approvals=[])
        self.assertNotEqual(jsonio.sha256_hex(jsonio.canonical_dumps(stripped)), document["core_sha256"])

    def test_invalid_approvals_are_not_double_reported(self):
        g = self.grading()
        g.args.approvals, g.src, g.head = "/a", "/src", "a" * 40
        g.approvals_resolved = g_resolved(self.tmp)
        forged = approvals.ApprovalSet([], [{"rule": "forged-approval", "severity": "error"}])
        with mock.patch.object(grade.approvals, "load_resolved", return_value=forged):
            grade.write_verdict(g)
        self.assertEqual(read_json(self.out)["core"]["unused_approvals"], [])

    def test_without_approvals_or_a_head_the_list_is_empty(self):
        self.assertEqual(grade.write_verdict(self.grading()), 0)
        self.assertEqual(read_json(self.out)["core"]["unused_approvals"], [])
        g = self.grading()
        g.args.approvals, g.head = "/a", ""
        with mock.patch.object(grade.approvals, "load_resolved") as load:
            grade.write_verdict(g)
        load.assert_not_called()
        self.assertEqual(read_json(self.out)["core"]["unused_approvals"], [])


class TrustFilesFromSnapshot(TempDirTestCase):
    """T071: the signers file and the gate order are snapshotted with the other inputs; the gates and
    the verdict read only the copies, so a change to the live files mid-grade changes nothing."""

    def setUp(self):
        super().setUp()
        self.live_signers = self.tmp / "live_allowed_signers"
        self.live_signers.write_bytes(b"original signers\n")
        self.live_order = self.tmp / "live_order.txt"
        self.live_order.write_bytes((GATE_DIR / "order.txt").read_bytes())
        self.live_humans = self.tmp / "live_human_signers"  # #270: copied like allowed_signers
        self.live_humans.write_bytes(b"# original human signers\n")
        self.work = self.tmp / "work"
        self.out = self.tmp / "verdict.json"
        task = self.tmp / "task.toml"
        task.write_text('id = "t"\nallowed = ["**"]\n')
        self.args = SimpleNamespace(
            product_repo=str(self.tmp / "repo"), task=str(task), approvals=None, witness=None, sign_key=None,
            work=str(self.work), verdict_out=str(self.out), allow_dirty_gate=False, uncached=False,
            product=str(GATE_DIR.parent / "products" / "selftest" / "product.toml"))

    def start(self):
        with mock.patch.object(grade.grade_context, "ORDER_FILE", str(self.live_order)), \
                mock.patch.object(approval_args, "DEFAULT_ALLOWED_SIGNERS",
                                  str(self.live_signers)), \
                mock.patch.object(approvals, "DEFAULT_HUMAN_SIGNERS", str(self.live_humans)), \
                mock.patch.object(grade.grade_context, "seal_process_environment"), \
                mock.patch.object(grade.grade_context, "gate_checkout_state", return_value=(GATE, True)):
            return grade.start_grading(self.args)

    def test_a_change_to_the_live_files_mid_grade_changes_neither_the_gates_nor_the_verdict(self):
        seen = {}

        def hook(g):
            self.live_signers.write_bytes(b"loosened signers\n")
            self.live_order.write_bytes(b"clone\n")
            self.live_humans.write_bytes(b"loosened human signers\n")
            g.args.base = g.args.head = HEAD
            with mock.patch.object(grade_steps.grade_tree, "clone"), \
                    mock.patch.object(grade_steps.gitfacts, "commit", return_value=HEAD), \
                    mock.patch.object(grade_steps.gitfacts, "read", return_value=SimpleNamespace(merge_base=HEAD)), \
                    mock.patch.object(grade_steps.gitfacts_data, "write"), \
                    mock.patch.object(grade_steps.grade_tree, "checkout_detached"), \
                    mock.patch.object(grade_steps.approvals_resolve, "resolve", return_value={}) as resolve:
                grade_steps.clone_gate(g)
            _directory, _repo, _head, signers, humans = resolve.call_args.args
            seen["signers"] = pathlib.Path(signers).read_bytes()
            seen["humans"] = pathlib.Path(humans).read_bytes()
            return None

        g = self.start()
        with mock.patch.object(grade.grade_pipeline, "GATES", (("clone", hook),)):
            grade.run_gates(g)
        self.assertEqual(seen["signers"], b"original signers\n")
        self.assertEqual(seen["humans"], b"# original human signers\n")
        self.assertEqual(g.args.human_signers, str(self.work / "inputs" / "human_signers"))
        inputs = g.inputs
        self.assertEqual(inputs["allowed_signers_sha256"], jsonio.sha256_hex(b"original signers\n"))
        self.assertEqual(g.args.allowed_signers, str(self.work / "inputs" / "allowed_signers"))
        order = (GATE_DIR / "order.txt").read_bytes()
        self.assertEqual(inputs["order_sha256"], jsonio.sha256_hex(order))
        self.assertEqual(g.order_bytes, order)
        self.assertEqual(pathlib.Path(g.args.order_file).read_bytes(), order)

    def test_the_verdict_is_built_from_the_snapshotted_order(self):
        g = self.start()
        self.live_order.write_bytes(b"clone\n")
        order = verdict.parse_order(g.order_bytes)
        os.makedirs(g.results, exist_ok=True)
        passing_results(pathlib.Path(g.results), order)
        with mock.patch.object(grade.verdict_inputs, "build_inputs", return_value={}), \
                mock.patch.object(grade.verdict_inputs, "missing_inputs", return_value=[]):
            grade.write_verdict(g)
        document = read_json(self.out)
        self.assertEqual(document["metadata"]["order_file"], str(self.work / "inputs" / "order.txt"))
        self.assertEqual(len(document["core"]["gates"]), len(order))

    def test_a_missing_signers_file_or_order_is_an_internal_error_before_any_gate(self):
        self.live_signers.unlink()
        with self.assertRaisesRegex(InternalError, "allowed_signers"):
            self.start()
        self.live_signers.write_bytes(b"x\n")
        self.live_order.unlink()
        with self.assertRaisesRegex(InternalError, "order.txt"):
            self.start()

    def test_a_missing_human_signers_file_is_an_internal_error_before_any_gate(self):
        self.live_humans.unlink()
        with self.assertRaisesRegex(InternalError, "human_signers"):
            self.start()

    def test_the_unused_approval_report_reads_the_approvals_clone_resolved(self):
        g = self.start()
        self.live_humans.write_bytes(b"loosened human signers\n")
        g.args.approvals, g.head = "/a", HEAD
        with mock.patch.object(grade.approvals, "load_resolved", return_value=approvals.EMPTY) as load:
            grade.unused_approvals(g, {})
        self.assertEqual(load.call_args.args, (str(self.work / "approvals.resolved.json"),))

    def test_clone_is_the_one_approval_reader_of_a_grade_and_is_given_both_snapshots(self):
        """#270, #358: `clone` verifies the approvals once, with the snapshotted allowed_signers AND human signers; every
        gate reads what it resolved, and no grade module verifies approvals or hands a gate the signers again."""
        for name in ("grade", "grade_steps", "grade_mutants", "grade_witness", "grade_sanmodes", "grade_decoupling",
                     "grade_checks", "baselines"):
            text = (GATE_DIR / "rigor_lib" / (name + ".py")).read_text(encoding="utf-8")
            self.assertNotIn("load_approvals", text, name)
            self.assertNotIn("load_from_args", text, name)
            self.assertNotIn("approvals=g.args.approvals", text, name)
            calls = text.split("g.args.allowed_signers")[1:]
            self.assertEqual(len(calls), 1 if name == "grade_steps" else 0, name)
            for rest in calls:
                self.assertTrue(rest.lstrip(", \n").startswith('getattr(g.args, "human_signers", None)'), name)
