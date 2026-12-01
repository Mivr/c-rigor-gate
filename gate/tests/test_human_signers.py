"""#270: an approval that loosens a check needs a human countersignature (gate/human_signers).

Every key here is a throwaway key that ssh-keygen makes at test time. The agent role is the principal
`orchestrator` of an allowed_signers file; the human is the principal `owner` of a human_signers file.
"""

import json
import shutil
from pathlib import Path

from rigor_lib import approvals, gitfacts
from rigor_lib.errors import InternalError
from tests import legacy_gitreads
from tests.helpers import HumanSigner, Repo, Signer, TempDirTestCase, read_json, run_rigor
from tests.test_mutants import PASS, mutant, report

GATE = Path(__file__).resolve().parents[1]
SHIPPED_HUMANS = GATE / "human_signers"
SHIPPED_ALLOWED = GATE / "allowed_signers"
MUTANT = "%016x" % 2  # the surviving mutant of the report written below
RATCHET_SPEC = '[max_mutants]\ndirection = "down"\n'


class HumanCase(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.repo = Repo(self.tmp / "repo")
        self.repo.write("a.txt", "1\n")
        self.first = self.repo.commit("first")
        self.repo.write("a.txt", "2\n")
        self.head = self.repo.commit("second")
        self.agent = Signer(self.tmp / "agent", name="agent", principal="orchestrator")
        self.allowed = self.agent.write_allowed_signers(self.tmp / "allowed_signers")
        self.human = HumanSigner(self.tmp / "human", name="human", principal="owner")
        self.humans = self.human.write_human_signers(self.tmp / "human_signers")
        self.dir = self.sub("approvals")

    def approve(self, kind, scope, key=None):
        """`rigor approve` signed by the agent role (or `key`); returns the approval path."""
        outcome = run_rigor(["approve", "--kind", kind, "--scope", scope, "--reason", "r",
                             "--repo-sha", self.first, "--key", key or self.agent.key, "--out", self.dir])
        self.assertExit(outcome, 0)
        return Path(outcome.stdout.strip())

    def countersign(self, path, key):
        outcome = run_rigor(["countersign", "--approval", path, "--key", key])
        self.assertExit(outcome, 0)
        self.assertEqual(outcome.stdout.strip(), str(path) + ".human.sig")
        return Path(outcome.stdout.strip())

    def approval_args(self, humans=None):
        args = ["--approvals", self.dir, "--allowed-signers", self.allowed, "--repo", self.repo.root,
                "--head", self.head]
        return args + ["--human-signers", humans or self.humans]

    def load(self, humans=None):
        return legacy_gitreads.both_load_approvals(self.dir, self.repo.root, self.head, self.allowed,
                                        human_signers=humans or self.humans)

    def ratchet(self, args):
        """`rigor ratchet` on a raised `max_mutants` (a regression only a ratchet approval covers)."""
        for name, text in (("o.toml", "max_mutants = 10\n"), ("n.toml", "max_mutants = 11\n"),
                           ("s.toml", RATCHET_SPEC)):
            (self.tmp / name).write_text(text, encoding="utf-8")
        out = self.tmp / "out.json"
        outcome = run_rigor(["ratchet", "--old", self.tmp / "o.toml", "--new", self.tmp / "n.toml",
                             "--spec", self.tmp / "s.toml", "--out", out] + list(args))
        return outcome, (read_json(out) if out.exists() else None)

    @staticmethod
    def reasons(problems):
        return sorted(p["reason"] for p in problems if p["rule"] == "forged-approval")


class EquivalentMutantCanary(HumanCase):
    """Acceptance: an equivalent-mutant approval signed only by the agent role fails with
    `human-signature-missing`; the same approval countersigned by a listed human passes."""

    def setUp(self):
        super().setUp()
        self.results = self.sub("results")
        (self.results / "mod.json").write_text(json.dumps(report([mutant(1), mutant(2, runs={"t": PASS})])),
                                               encoding="utf-8")
        (self.tmp / "policy.toml").write_text('[module."//m:mod_mutants"]\n', encoding="utf-8")

    def grade(self):
        out = self.tmp / "out.json"
        outcome = run_rigor(["mutants", "--results", self.results, "--policy", self.tmp / "policy.toml",
                             "--out", out] + self.approval_args())
        return outcome, read_json(out)

    def test_signed_only_by_the_agent_role_it_fails_human_signature_missing(self):
        self.approve("equivalent-mutant", MUTANT)
        outcome, result = self.grade()
        self.assertExit(outcome, 1)
        self.assertEqual(self.reasons(result["findings"]), ["human-signature-missing"])
        self.assertIn("survived-mutant", [f["rule"] for f in result["findings"]])
        self.assertEqual(result["metadata"]["approvals_used"], [])

    def test_green_control_the_same_approval_countersigned_by_a_listed_human_passes(self):
        self.countersign(self.approve("equivalent-mutant", MUTANT), self.human.key)
        outcome, result = self.grade()
        self.assertExit(outcome, 0)
        self.assertEqual(result["findings"], [])
        self.assertEqual(len(result["metadata"]["approvals_used"]), 1)


class RatchetCanary(HumanCase):
    """Acceptance: a ratchet approval signed only by the agent role fails `signer-role-insufficient`:
    the agent signed the approval and also made the countersignature with its own key."""

    def grade(self):
        return self.ratchet(self.approval_args())

    def test_signed_only_by_the_agent_role_it_fails_signer_role_insufficient(self):
        self.countersign(self.approve("ratchet", "n.toml:max_mutants"), self.agent.key)
        outcome, result = self.grade()
        self.assertExit(outcome, 1)
        self.assertEqual(self.reasons(result["findings"]), ["signer-role-insufficient"])
        self.assertIn("ratchet-regressed", [f["rule"] for f in result["findings"]])

    def test_without_any_countersignature_it_fails_human_signature_missing(self):
        self.approve("ratchet", "n.toml:max_mutants")
        outcome, result = self.grade()
        self.assertExit(outcome, 1)
        self.assertEqual(self.reasons(result["findings"]), ["human-signature-missing"])

    def test_green_control_countersigned_by_a_listed_human_passes(self):
        self.countersign(self.approve("ratchet", "n.toml:max_mutants"), self.human.key)
        outcome, result = self.grade()
        self.assertExit(outcome, 0)
        self.assertEqual(result["findings"], [])


class TestRemovalCanary(HumanCase):
    """Acceptance: a test-removal approval signed by an unknown key fails."""

    def grade(self):
        results = self.sub("results")
        (results / "a.jsonl").write_text('{"id":"s/one","status":"pass","asserts":1}\n'
                                         '{"summary":{"total":1,"passed":1}}\n', encoding="utf-8")
        (self.tmp / "expected.json").write_text('{"ids":["s/one"]}', encoding="utf-8")
        (self.tmp / "previous.json").write_text('{"ids":["s/one","s/old"]}', encoding="utf-8")
        out = self.tmp / "out.json"
        outcome = run_rigor(["tests", "--results", results, "--expected", self.tmp / "expected.json",
                             "--previous", self.tmp / "previous.json", "--out", out] + self.approval_args())
        return outcome, read_json(out)

    def test_countersigned_by_an_unknown_key_it_fails(self):
        stranger = HumanSigner(self.tmp / "stranger", name="stranger", principal="owner")
        self.countersign(self.approve("test-removal", "s/old"), stranger.key)
        outcome, result = self.grade()
        self.assertExit(outcome, 1)
        self.assertEqual(self.reasons(result["findings"]), ["human-signature-rejected"])
        self.assertIn("test-removed", [f["rule"] for f in result["findings"]])

    def test_signed_by_an_unknown_key_and_countersigned_by_the_human_it_fails(self):
        stranger = Signer(self.tmp / "stranger", name="stranger", principal="orchestrator")
        self.countersign(self.approve("test-removal", "s/old", key=stranger.key), self.human.key)
        outcome, result = self.grade()
        self.assertExit(outcome, 1)
        self.assertEqual(self.reasons(result["findings"]), ["signature-rejected"])

    def test_green_control_countersigned_by_a_listed_human_passes(self):
        self.countersign(self.approve("test-removal", "s/old"), self.human.key)
        outcome, result = self.grade()
        self.assertExit(outcome, 0)
        self.assertEqual(result["findings"], [])


class KindTests(HumanCase):
    def test_every_kind_loosens_a_check_and_none_is_tightening_yet(self):
        self.assertEqual(approvals.TIGHTENING_KINDS, frozenset())
        self.assertTrue(all(approvals.needs_human(kind) for kind in approvals.KINDS))

    def test_a_kind_not_listed_as_tightening_needs_a_human(self):
        self.assertTrue(approvals.needs_human("a-kind-added-later"))

    def test_every_kind_signed_only_by_the_agent_is_refused(self):
        for kind in approvals.KINDS:
            self.approve(kind, "scope-" + kind)
        result = self.load()
        self.assertEqual(result.valid, [])
        self.assertEqual(self.reasons(result.problems), ["human-signature-missing"] * len(approvals.KINDS))

    def test_every_kind_countersigned_by_the_human_counts(self):
        for kind in approvals.KINDS:
            self.countersign(self.approve(kind, "scope-" + kind), self.human.key)
        result = self.load()
        self.assertEqual(result.problems, [])
        self.assertEqual(sorted(a.kind for a in result.valid), sorted(approvals.KINDS))


class SignatureTests(HumanCase):
    def test_a_human_signature_in_the_approval_namespace_is_rejected(self):
        path = self.approve("suppression", "a.c:1-nolint")
        self.human.countersign(path, namespace=approvals.NAMESPACE)
        self.assertEqual(self.reasons(self.load().problems), ["human-signature-rejected"])

    def test_the_agent_signature_copied_as_the_countersignature_is_rejected(self):
        path = self.approve("suppression", "a.c:1-nolint")
        shutil.copy(str(path) + ".sig", str(path) + ".human.sig")
        self.assertEqual(self.reasons(self.load().problems), ["human-signature-rejected"])

    def test_a_countersignature_of_another_approval_is_rejected(self):
        first = self.approve("suppression", "a.c:1-nolint")
        second = self.approve("suppression", "a.c:2-nolint")
        self.countersign(first, self.human.key)
        shutil.copy(str(first) + ".human.sig", str(second) + ".human.sig")
        result = self.load()
        self.assertEqual(self.reasons(result.problems), ["human-signature-rejected"])
        self.assertIsNotNone(result.covering("suppression", "a.c:1-nolint"))
        self.assertIsNone(result.covering("suppression", "a.c:2-nolint"))

    def test_the_human_key_alone_is_not_an_approval_signature(self):
        self.countersign(self.approve("suppression", "a.c:1-nolint", key=self.human.key), self.human.key)
        self.assertEqual(self.reasons(self.load().problems), ["signature-rejected"])

    def test_a_countersignature_without_its_approval_is_an_orphan(self):
        path = self.approve("suppression", "a.c:1-nolint")
        self.countersign(path, self.human.key)
        path.unlink()
        Path(str(path) + ".sig").unlink()
        self.assertEqual(self.reasons(self.load().problems), ["orphan-signature"])

    def test_a_countersignature_in_the_graded_tree_is_an_approval_in_repo(self):
        self.repo.write("notes/" + "ab" * 32 + ".json.human.sig", "x\n")
        head = self.repo.commit("planted")
        found = approvals.approval_lookalike_findings(gitfacts.read_range(str(self.repo.root), head, head).tree_paths())
        self.assertEqual([f["rule"] for f in found], ["approval-in-repo"])


class HumanSignersFileTests(HumanCase):
    def write(self, text):
        path = self.tmp / "humans_custom"
        path.write_text(text, encoding="utf-8")
        return path

    def test_malformed_lines_are_internal_errors(self):
        public = self.human.allowed_line.split(None, 2)[2]
        for text in ('owner namespaces="c-rigor-gate" ' + public, "owner " + public, "owner\n",
                     'owner namespaces="c-rigor-gate-human"\n'):
            with self.assertRaises(InternalError, msg=text):
                approvals.load_human_signers(self.write(text), self.allowed)

    def test_an_agent_key_listed_as_a_human_is_an_internal_error(self):
        public = self.agent.allowed_line.split(None, 2)[2]
        humans = self.write('owner namespaces="c-rigor-gate-human" ' + public)
        with self.assertRaisesRegex(InternalError, "also in allowed_signers"):
            approvals.load_human_signers(humans, self.allowed)
        self.countersign(self.approve("ratchet", "n.toml:max_mutants"), self.agent.key)
        outcome, _ = self.ratchet(self.approval_args(humans))
        self.assertExit(outcome, 2)
        self.assertIn("also in allowed_signers", outcome.stderr)

    def test_a_missing_file_is_an_internal_error_once_there_are_approvals(self):
        missing = self.tmp / "no_humans"
        self.assertEqual(self.load(missing).valid, [])  # an empty directory reads nothing
        self.approve("suppression", "a.c:1-nolint")
        with self.assertRaises(InternalError):
            self.load(missing)

    def test_a_file_without_principals_refuses_every_countersignature(self):
        self.countersign(self.approve("suppression", "a.c:1-nolint"), self.human.key)
        self.assertEqual(self.reasons(self.load(self.write("# nobody yet\n")).problems), ["human-signature-rejected"])


class CountersignCommandTests(HumanCase):
    def test_a_file_not_named_by_its_hash_is_refused(self):
        path = self.approve("suppression", "a.c:1-nolint")
        other = self.dir / ("0" * 64 + ".json")
        other.write_bytes(path.read_bytes())
        for target in (other, self.tmp / "allowed_signers"):
            self.assertExit(run_rigor(["countersign", "--approval", target, "--key", self.human.key]), 2)
            self.assertFalse(Path(str(target) + ".human.sig").exists())

    def test_a_missing_key_is_exit_2_and_writes_nothing(self):
        path = self.approve("suppression", "a.c:1-nolint")
        self.assertExit(run_rigor(["countersign", "--approval", path, "--key", self.tmp / "nokey"]), 2)
        self.assertFalse(Path(str(path) + ".human.sig").exists())


class ShippedFileTests(HumanCase):
    def test_it_is_the_default_and_lists_only_the_interim_principal(self):
        self.assertEqual(Path(approvals.DEFAULT_HUMAN_SIGNERS), SHIPPED_HUMANS)
        lines = [line for line in SHIPPED_HUMANS.read_text(encoding="utf-8").splitlines()
                 if line.strip() and not line.lstrip().startswith("#")]
        self.assertEqual([line.split()[0] for line in lines], ["interim-claude"])
        approvals.load_human_signers(str(SHIPPED_HUMANS), str(SHIPPED_ALLOWED))

    def test_until_the_owner_adds_a_key_every_loosening_approval_fails_closed(self):
        self.approve("suppression", "a.c:1-nolint")
        self.countersign(self.approve("suppression", "a.c:2-nolint"), self.human.key)
        result = legacy_gitreads.both_load_approvals(self.dir, self.repo.root, self.head, self.allowed)
        self.assertEqual(result.valid, [])
        self.assertEqual(self.reasons(result.problems), ["human-signature-missing", "human-signature-rejected"])

    def test_a_gate_without_human_signers_reads_the_shipped_file(self):
        self.countersign(self.approve("ratchet", "n.toml:max_mutants"), self.human.key)
        args = self.approval_args()
        outcome, result = self.ratchet(args[:args.index("--human-signers")])
        self.assertExit(outcome, 1)
        self.assertEqual(self.reasons(result["findings"]), ["human-signature-rejected"])
