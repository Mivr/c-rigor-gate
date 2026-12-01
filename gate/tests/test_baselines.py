"""#35: shrink-only baselines with signed versions (`gate/rigor_lib/baselines.py`, docs/baselines.md).

A product's `baselines/<check>.toml` lists the violations a check found when it landed, each with its measure. A
listed one whose entry a human-signed version covers, and whose measure did not grow, is `baselined` (the verdict shows
BASELINED); a new one fails; a listed one that is gone is `stale-baseline`; an entry no signed version covers is
`baseline-unsigned`. The signed path uses throwaway keys made at test time (`gate/human_signers` stays empty).
"""

import os
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from rigor_lib import baselines, grade, grade_pipeline, input_snapshot, jsonio, verdict, verdict_inputs
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from tests import legacy_gitreads
from tests.helpers import HumanSigner, Repo, Signer, TempDirTestCase, read_json, run_rigor
from tests.test_verdict_inputs import Fixture

LONG = ("function-length", "//util:util", "util_long")
LONG_STATEMENTS = ("statement-count", "//util:util", "util_long")
OTHER = ("function-length", "//util:util", "util_other")
SEED = {LONG: 90, LONG_STATEMENTS: 90}


def violation(key, value=90, line=3):
    """A structure finding as the gate writes it (structure.function_findings)."""
    rule, module, function = key
    return finding(rule, value=value, limit=80, module=module, function=function, file="util/util.c", line=line)


def rules(result):
    return sorted(f["rule"] for f in result.findings if f["severity"] == "error")


def text(entries):
    return baselines.render("structure", entries)


class FileFormat(TempDirTestCase):
    def test_render_and_parse_round_trip_and_the_bytes_are_stable(self):
        entries = {LONG: 90, LONG_STATEMENTS: 88, OTHER: 81, ("file-length", "//core:core", "core/core.c"): 600}
        rendered = text(entries)
        self.assertEqual(baselines.parse("structure", rendered), entries)
        self.assertEqual(text(dict(reversed(list(entries.items())))), rendered)
        self.assertIn('[function-length."//util:util"]\nutil_long = 90\nutil_other = 81\n', rendered)
        self.assertIn('[file-length."//core:core"]\n"core/core.c" = 600\n', rendered)

    def test_every_defect_is_an_internal_error(self):
        for check, body in (("decoupling", ""),                                       # not a check that can be baselined
                            ("structure", '[recursion."//a:a"]\nf = 1\n'),           # a rule that cannot be baselined
                            ("structure", 'function-length = 1\n'),                  # not a table
                            ("structure", '[function-length]\n"//a:a" = ["f"]\n'),  # the old list form: no measure
                            ("structure", '[function-length."//a:a"]\n'),            # empty
                            ("structure", '[function-length."//a a"]\nf = 1\n'),
                            ("structure", '[function-length."//a:a"]\n"f g" = 1\n'),
                            ("structure", '[function-length."//a:a"]\nf = -1\n'),
                            ("structure", '[function-length."//a:a"]\nf = 1.5\n'),
                            ("structure", '[function-length."//a:a"]\nf = true\n'),
                            ("structure", 'this is = = not toml')):
            with self.subTest(body=body), self.assertRaises(InternalError):
                baselines.parse(check, body)

    def test_only_listed_rules_with_usable_fields_have_an_entry(self):
        self.assertEqual(baselines.finding_entry("structure", violation(LONG, 77)), (LONG, 77))
        self.assertEqual(baselines.finding_entry("structure", dict(violation(LONG), value="x")), (LONG, None))
        self.assertIsNone(baselines.finding_entry("structure", finding("recursion", module="//a:a", function="f")))
        self.assertIsNone(baselines.finding_entry("structure", dict(violation(LONG), function="has space")))
        self.assertIsNone(baselines.finding_entry("symbols", violation(LONG)))


class JudgeCase(TempDirTestCase):
    """The judgement alone: the listed entries and the versions a human signed."""

    def judge(self, found, listed=None, signed=(("s" * 64, SEED),)):
        out, counts, used = baselines.judge("structure", found, dict(SEED if listed is None else listed), list(signed))
        return GateResult("structure", out, {}), counts, used


class Judge(JudgeCase):

    def test_a_covered_violation_is_info_baselined_and_the_gate_passes(self):
        result, counts, used = self.judge([violation(LONG), violation(LONG_STATEMENTS)])
        self.assertEqual(result.status, "PASS")
        self.assertEqual(sorted(f["entry"] for f in result.findings if f["rule"] == baselines.BASELINED),
                         ["function-length //util:util util_long", "statement-count //util:util util_long"])
        self.assertEqual((counts["baselined"], counts["unsigned"], used), (2, 0, ["s" * 64]))

    def test_a_line_that_moved_and_a_measure_that_shrank_are_still_covered(self):
        result, _, _ = self.judge([violation(LONG, value=60, line=300), violation(LONG_STATEMENTS, line=300)])
        self.assertEqual(result.status, "PASS")

    def test_one_entry_tolerates_one_violation_and_a_second_with_the_same_key_stays_an_error(self):
        twin = dict(violation(LONG, line=9), file="util/twin.c")
        result, counts, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), twin])
        self.assertEqual(rules(result), ["function-length"])
        self.assertIn(twin, result.findings)
        self.assertEqual(counts["baselined"], 2)

    def test_other_findings_pass_through_unchanged(self):
        other = finding("recursion", module="//util:util", function="f")
        result, _, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), other])
        self.assertIn(other, result.findings)
        self.assertEqual(rules(result), ["recursion"])

    def test_a_measure_that_grew_past_the_recorded_one_stays_an_error(self):
        result, _, _ = self.judge([violation(LONG, value=91), violation(LONG_STATEMENTS)])
        self.assertEqual(rules(result), ["function-length"])
        self.assertIn(dict(violation(LONG, value=91), baseline_measure=90), result.findings)

    def test_a_finding_without_a_measure_is_never_tolerated(self):
        result, _, _ = self.judge([dict(violation(LONG), value=None), violation(LONG_STATEMENTS)])
        self.assertEqual(rules(result), ["function-length"])


class NewViolation(JudgeCase):
    """Acceptance: adding one new violation of a baselined check fails."""

    def test_a_violation_the_baseline_does_not_list_is_an_error_named_after_its_rule(self):
        result, _, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)])
        self.assertEqual(rules(result), ["function-length"])
        self.assertIn(violation(OTHER), result.findings)


class Stale(JudgeCase):
    """Acceptance: a baseline entry whose violation was fixed fails with `stale-baseline`."""

    def test_a_listed_violation_that_is_gone_is_stale_baseline(self):
        result, counts, _ = self.judge([violation(LONG)])
        self.assertEqual(rules(result), [baselines.STALE])
        self.assertIn(finding(baselines.STALE, check="structure", entry="statement-count //util:util util_long",
                              measure=90), result.findings)
        self.assertEqual(counts["stale"], 1)


class Unsigned(JudgeCase):
    """Acceptance: a baseline that grows without a signed version fails, and a file with no signed version
    tolerates nothing."""

    def test_an_entry_no_signed_version_holds_is_baseline_unsigned_and_its_finding_stays_an_error(self):
        result, counts, _ = self.judge([violation(LONG), violation(LONG_STATEMENTS), violation(OTHER)],
                                       listed={**SEED, OTHER: 90})
        self.assertEqual(rules(result), [baselines.UNSIGNED, "function-length"])
        self.assertEqual([f["entry"] for f in result.findings if f["rule"] == baselines.UNSIGNED],
                         ["function-length //util:util util_other"])
        self.assertEqual(counts["unsigned"], 1)

    def test_a_recorded_measure_raised_past_the_signed_one_is_baseline_unsigned(self):
        result, _, _ = self.judge([violation(LONG, value=95), violation(LONG_STATEMENTS)],
                                  listed={**SEED, LONG: 95})
        self.assertEqual(rules(result), [baselines.UNSIGNED, "function-length"])

    def test_a_file_without_a_signed_version_tolerates_nothing(self):
        result, counts, used = self.judge([violation(LONG), violation(LONG_STATEMENTS)], signed=())
        self.assertEqual(rules(result), [baselines.UNSIGNED, baselines.UNSIGNED, "function-length", "statement-count"])
        self.assertEqual((counts["baselined"], used), (0, []))

    def test_a_stale_entry_is_stale_not_unsigned(self):
        result, _, _ = self.judge([], signed=())
        self.assertEqual(rules(result), [baselines.STALE, baselines.STALE])


class GreenControl(JudgeCase):
    """Acceptance: an unchanged product with its seeded and signed baseline passes."""

    def test_the_seeded_baseline_of_an_unchanged_product_passes(self):
        found = [violation(LONG), violation(LONG_STATEMENTS)]
        seeded = baselines.seed_entries("structure", read_json_bytes(GateResult("structure", found, {})))
        result, counts, _ = self.judge(found, listed=seeded, signed=(("s" * 64, seeded),))
        self.assertEqual((result.status, counts["stale"], counts["unsigned"]), ("PASS", 0, 0))


def read_json_bytes(result):
    return jsonio.strict_loads(result.to_json_bytes())


class Product:
    """products/p/ with baselines/structure.toml and its versions directory."""

    def __init__(self, root):
        self.dir = Path(root)
        self.baselines = self.dir / "baselines"
        self.baselines.mkdir(parents=True)
        (self.dir / "product.toml").write_text('name = "p"\n[layout]\ninclude = ["util/**"]\nexclude = []\n')

    def current(self, entries):
        (self.baselines / "structure.toml").write_text(text(entries))

    def version(self, entries, check="structure"):
        """Store a version as the seeding command does; returns its sha256."""
        data = text(entries).encode("utf-8")
        folder = self.baselines / (check + ".versions")
        folder.mkdir(exist_ok=True)
        sha = jsonio.sha256_hex(data)
        (folder / (sha + ".toml")).write_bytes(data)
        return sha


class Snapshot(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.product = Product(self.tmp / "products" / "p")
        self.count = 0

    def snapshot(self):
        self.count += 1
        destination = str(self.tmp / ("snap%d" % self.count))
        return destination, baselines.snapshot(str(self.product.dir), destination)

    def test_no_directory_is_none_and_nothing_is_written(self):
        os.rmdir(self.product.baselines)
        destination, digest = self.snapshot()
        self.assertIsNone(digest)
        self.assertFalse(os.path.exists(destination))

    def test_the_copies_are_what_load_reads(self):
        sha = self.product.version(SEED)
        self.product.current({LONG: 80})
        destination, digest = self.snapshot()
        self.assertRegex(digest, "^[0-9a-f]{64}$")
        self.assertEqual(baselines.load(destination, "structure"), ({LONG: 80}, {sha: SEED}))
        self.assertIsNone(baselines.load(destination, "symbols"))
        self.product.current(SEED)                       # editing the original afterwards changes no copy
        self.assertEqual(baselines.load(destination, "structure")[0], {LONG: 80})

    def test_the_digest_binds_the_file_and_every_version(self):
        self.product.version(SEED)
        self.product.current(SEED)
        _, first = self.snapshot()
        self.assertEqual(self.snapshot()[1], first)
        self.product.current({LONG: 80})
        _, edited = self.snapshot()
        self.product.version({LONG: 80})
        _, versioned = self.snapshot()
        self.assertEqual(len({first, edited, versioned}), 3)

    def test_a_stray_file_a_symlink_an_unknown_check_or_a_misnamed_version_is_an_internal_error(self):
        self.product.version(SEED)
        self.product.current(SEED)
        folder = self.product.baselines / "structure.versions"

        def tamper(path):
            path.write_text(text({LONG: 999}))
        for path, make in ((self.product.baselines / "notes.txt", lambda p: p.write_text("x")),
                           (self.product.baselines / "symbols.toml", lambda p: p.write_text("")),
                           (self.product.baselines / "symbols.versions", lambda p: p.mkdir()),
                           (self.product.baselines / "layering.toml", lambda p: os.symlink("structure.toml", p)),
                           (folder / ("0" * 64 + ".toml"), lambda p: p.write_text(text(SEED))),
                           (folder / "seed.toml", lambda p: p.write_text(text(SEED)))):
            with self.subTest(path=path.name):
                make(path)
                with self.assertRaises(InternalError):
                    self.snapshot()
                os.rmdir(path) if path.is_dir() and not path.is_symlink() else os.unlink(path)

    def test_signed_content_that_was_edited_in_place_is_an_internal_error(self):
        """Tampered signed content: the bytes no longer have the sha256 the name (and the signed scope) says."""
        sha = self.product.version(SEED)
        self.product.current(SEED)
        (self.product.baselines / "structure.versions" / (sha + ".toml")).write_text(text({LONG: 999, OTHER: 999}))
        with self.assertRaises(InternalError):
            self.snapshot()

    def test_snapshot_inputs_binds_the_baselines_into_the_verdict_inputs(self):
        self.product.version(SEED)
        self.product.current(SEED)
        task = self.tmp / "task.toml"
        task.write_text("id = 't'\n")
        args = SimpleNamespace(task=str(task), product=str(self.product.dir / "product.toml"), approvals=None)
        work = self.sub("work")
        hashes = input_snapshot.snapshot_inputs(args, str(work))
        self.assertRegex(hashes["baselines_sha256"], "^[0-9a-f]{64}$")
        self.assertEqual(args.baselines, os.path.join(str(work), "inputs", "baselines"))
        self.assertEqual(baselines.load(args.baselines, "structure")[0], SEED)
        self.assertIn("baselines_sha256", verdict_inputs.OPTIONAL_KEYS)


class Grading(TempDirTestCase):
    """`baselines.apply` and `grade.run_gates` with a real snapshot, approvals and human signatures (#270)."""

    def setUp(self):
        super().setUp()
        self.product = Product(self.tmp / "products" / "p")
        self.repo = Repo(self.tmp / "repo")
        self.repo.write("a.txt", "1\n")
        self.first = self.repo.commit("first")
        self.repo.write("a.txt", "2\n")
        self.head = self.repo.commit("second")
        self.agent = Signer(self.tmp / "agent", name="agent", principal="orchestrator")
        self.allowed = self.agent.write_allowed_signers(self.tmp / "allowed_signers")
        self.human = HumanSigner(self.tmp / "human", name="human", principal="owner")
        self.humans = self.human.write_human_signers(self.tmp / "human_signers")
        self.approvals = self.sub("approvals")
        self.seed = self.product.version(SEED)
        self.product.current(SEED)

    def grading(self, name="p"):
        snap = str(self.tmp / ("snap%d" % len(list(self.tmp.glob("snap*")))))
        baselines.snapshot(str(self.product.dir), snap)
        args = SimpleNamespace(baselines=snap, approvals=str(self.approvals), allowed_signers=str(self.allowed),
                               human_signers=str(self.humans))
        resolved = legacy_gitreads.resolved_file(self.tmp, self.approvals, self.repo.root, self.head, self.allowed,
                                                 self.humans)
        return SimpleNamespace(args=args, src=str(self.repo.root), head=self.head, product=SimpleNamespace(name=name),
                               results=str(self.sub("results")), status={}, selected=None, approvals_resolved=resolved)

    def sign(self, sha, product="p", check="structure", kind="ratchet", human=True, human_key=None):
        """`rigor approve` by the agent role, countersigned by the human (or `human_key`) unless `human` is false."""
        outcome = run_rigor(["approve", "--kind", kind, "--scope", baselines.version_scope(product, check, sha),
                             "--reason", "r", "--repo-sha", self.first, "--key", self.agent.key, "--out", self.approvals])
        self.assertExit(outcome, 0)
        path = Path(outcome.stdout.strip())
        if human:
            outcome = run_rigor(["countersign", "--approval", path, "--key", human_key or self.human.key])
            self.assertExit(outcome, 0)
        return path.name[:-len(".json")]

    def retire(self, stem):
        """The owner removes an approval (#343): its file and both signatures."""
        for suffix in (".json", ".json.sig", ".json.human.sig"):
            os.unlink(self.approvals / (stem + suffix))

    def structure(self, *extra):
        return GateResult("structure", [violation(LONG), violation(LONG_STATEMENTS)] + list(extra), {"x": 1})

    def apply(self, result=None, name="p"):
        return baselines.apply(self.grading(name), result or self.structure())

    def test_a_signed_seed_is_tolerated_and_its_approval_is_used(self):
        stem = self.sign(self.seed)
        result = self.apply()
        self.assertEqual(result.status, "PASS")
        self.assertEqual(result.metadata["approvals_used"], [stem])
        self.assertEqual((result.metadata["baseline"]["baselined"], result.metadata["x"]), (2, 1))

    def test_shrinking_needs_nothing(self):
        self.sign(self.seed)
        self.product.current({LONG: 70})                 # one entry removed, the other lowered
        result = self.apply(GateResult("structure", [violation(LONG, value=70)], {}))
        self.assertEqual(result.status, "PASS")

    def test_growth_without_a_signed_version_fails(self):
        self.sign(self.seed)
        self.product.current({**SEED, OTHER: 90})
        self.product.version({**SEED, OTHER: 90})  # stored, never signed
        result = self.apply(self.structure(violation(OTHER)))
        self.assertEqual(rules(result), [baselines.UNSIGNED, "function-length"])

    def test_growth_with_a_new_signed_version_passes(self):
        old = self.sign(self.seed)
        self.product.current({**SEED, OTHER: 90})
        self.sign(self.product.version({**SEED, OTHER: 90}))
        self.retire(old)
        self.assertEqual(self.apply(self.structure(violation(OTHER))).status, "PASS")

    def test_a_signature_of_the_agent_key_alone_does_not_sign_a_version(self):
        self.sign(self.seed, human=False)
        self.assertEqual(rules(self.apply()), [baselines.UNSIGNED, baselines.UNSIGNED, "function-length",
                                               "statement-count"])

    def test_the_agent_key_as_the_human_countersignature_does_not_sign_a_version(self):
        self.sign(self.seed, human_key=self.agent.key)
        self.assertEqual(self.apply().status, "FAIL")
        self.assertEqual(self.apply().metadata["baseline"]["signed_versions"], 0)

    def test_a_signed_version_of_another_product_check_or_kind_does_not_cover(self):
        self.sign(self.seed, product="other")
        self.sign(self.seed, check="symbols")
        self.sign(self.seed, kind="suppression")
        result = self.apply()
        self.assertEqual((result.status, result.metadata["baseline"]["unsigned"]), ("FAIL", 2))

    def test_tampered_content_renamed_to_its_new_sha256_is_not_signed(self):
        stem = self.sign(self.seed)
        folder = self.product.baselines / "structure.versions"
        os.unlink(folder / (self.seed + ".toml"))
        self.product.version({LONG: 999, LONG_STATEMENTS: 999})
        self.product.current({LONG: 999, LONG_STATEMENTS: 999})
        result = self.apply(GateResult("structure", [violation(LONG, 999), violation(LONG_STATEMENTS, 999)], {}))
        self.assertEqual(rules(result), [baselines.UNSIGNED, baselines.UNSIGNED, "function-length", "statement-count"])
        self.assertNotIn(stem, result.metadata.get("approvals_used", []))

    def test_a_gate_without_a_baseline_and_a_grade_without_baselines_are_untouched(self):
        other = GateResult("symbols", [finding("denied-symbol", symbol="getenv")], {})
        self.assertIs(self.apply(other), other)
        g = self.grading()
        g.args.baselines = None
        structure = self.structure()
        self.assertIs(baselines.apply(g, structure), structure)
        self.assertIsNone(baselines.apply(g, None))

    def test_run_gates_passes_every_gate_result_through_the_baseline(self):
        """No gate can bypass the helper: `grade.run_gates` applies it to whatever a step returns."""
        self.sign(self.seed)
        g = self.grading()
        steps = (("symbols", lambda _g: GateResult("symbols", [], {})), ("structure", lambda _g: self.structure()))
        with mock.patch.object(grade_pipeline, "GATES", steps):
            self.assertIsNone(grade.run_gates(g))
        document = read_json(os.path.join(g.results, "structure.json"))
        self.assertEqual(document["status"], "PASS")
        self.assertEqual(g.status, {"symbols": "PASS", "structure": "PASS"})
        self.assertEqual(sorted(f["rule"] for f in document["findings"]), [baselines.BASELINED] * 2)
        core = verdict.build_core(["symbols", "structure"], verdict.load_results(g.results, ["symbols", "structure"]))
        self.assertEqual([(e["id"], e["status"]) for e in core["gates"]],
                         [("symbols", "PASS"), ("structure", "BASELINED")])
        self.assertEqual(core["overall"], "PASS")

    def test_a_defect_in_the_snapshot_is_an_internal_error_of_that_gate(self):
        g = self.grading()
        Path(g.args.baselines, "structure.toml").write_text("not = = toml")
        with mock.patch.object(grade_pipeline, "GATES", (("structure", lambda _g: self.structure()),)):
            stopped = grade.run_gates(g)
        self.assertIsInstance(stopped, InternalError)


def plant(directory, scope, kind="ratchet"):
    """An approval file with no signature at all; returns its stem."""
    data = jsonio.canonical_dumps({"kind": kind, "scope": scope, "reason": "r", "repo_sha": "0" * 40})
    stem = jsonio.sha256_hex(data)
    (Path(directory) / (stem + ".json")).write_bytes(data)
    return stem


class OneVersion(Grading):
    """#343: at most one version of a product's baseline for a check is named by the approvals."""

    def conflicts(self, result):
        return [f for f in result.findings if f["rule"] == baselines.CONFLICT]

    def test_a_shrink_signed_with_the_old_approval_removed_cannot_grow_back(self):
        old = self.sign(self.seed)
        shrunk = {LONG: 40, LONG_STATEMENTS: 90}
        self.sign(self.product.version(shrunk))
        self.retire(old)
        self.product.current(shrunk)
        self.assertEqual(self.apply(self.structure()).status, "FAIL")
        self.assertEqual(self.apply(GateResult("structure", [violation(LONG, 40), violation(LONG_STATEMENTS)], {})).status,
                         "PASS")
        self.product.current(SEED)
        self.assertEqual(rules(self.apply()), [baselines.UNSIGNED, "function-length"])

    def test_two_signed_versions_are_an_error_whatever_entries_they_cover(self):
        for first, second in (({LONG: 40, LONG_STATEMENTS: 90}, SEED),
                              ({LONG: 90}, {LONG_STATEMENTS: 90}),
                              ({LONG: 95, LONG_STATEMENTS: 95}, SEED)):
            with self.subTest(first=first, second=second):
                for path in self.approvals.iterdir():
                    os.unlink(path)
                versions = sorted({self.product.version(first), self.product.version(second)})
                stems = sorted([self.sign(versions[0]), self.sign(versions[1])])
                result = self.apply()
                self.assertEqual(rules(result), [baselines.UNSIGNED, baselines.UNSIGNED, baselines.CONFLICT,
                                                 "function-length", "statement-count"])
                self.assertEqual(self.conflicts(result), [finding(baselines.CONFLICT, check="structure",
                                                                  versions=versions, approvals=stems)])
                self.assertEqual(result.metadata["baseline"]["signed_versions"], 0)

    def test_every_approval_naming_a_version_counts_before_any_signature_check(self):
        self.sign(self.seed)
        stem = plant(self.approvals, baselines.version_scope("p", "structure", "e" * 64), kind="suppression")
        result = self.apply()
        self.assertIn(baselines.CONFLICT, rules(result))
        self.assertIn(stem, self.conflicts(result)[0]["approvals"])

    def test_two_versions_named_without_a_baseline_file_are_still_an_error(self):
        os.unlink(self.product.baselines / "structure.toml")
        plant(self.approvals, baselines.version_scope("p", "structure", self.seed))
        plant(self.approvals, baselines.version_scope("p", "structure", "e" * 64))
        result = self.apply(GateResult("structure", [], {}))
        self.assertEqual(rules(result), [baselines.CONFLICT])

    def test_a_single_newly_signed_version_that_raises_a_measure_is_tolerated(self):
        old = self.sign(self.seed)
        raised = {LONG: 95, LONG_STATEMENTS: 90}
        self.sign(self.product.version(raised))
        self.retire(old)
        self.product.current(raised)
        result = self.apply(GateResult("structure", [violation(LONG, 95), violation(LONG_STATEMENTS)], {}))
        self.assertEqual((result.status, self.conflicts(result)), ("PASS", []))

    def test_one_version_named_twice_an_unsigned_version_file_and_other_products_are_no_conflict(self):
        self.sign(self.seed)
        plant(self.approvals, baselines.version_scope("p", "structure", self.seed))
        plant(self.approvals, baselines.version_scope("other", "structure", "e" * 64))
        plant(self.approvals, baselines.version_scope("p", "symbols", "e" * 64))
        plant(self.approvals, "p:baselines/structure.toml:sha256:short")
        self.product.version({**SEED, OTHER: 90})
        (self.approvals / "notes.json").write_text("{}")
        (self.approvals / ("f" * 64 + ".json")).write_text("not json")
        self.assertEqual(self.apply().status, "PASS")


class Verdict(TempDirTestCase):
    def test_baselined_counts_as_passed_and_fail_stays_fail(self):
        baselined = {"status": "PASS", "findings": [finding(baselines.BASELINED, "info", entry="e")]}
        failing = {"status": "FAIL", "findings": [finding(baselines.BASELINED, "info", entry="e"), finding("x")]}
        core = verdict.build_core(["a", "b"], {"a": baselined, "b": {"status": "PASS", "findings": []}})
        self.assertEqual([e["status"] for e in core["gates"]], ["BASELINED", "PASS"])
        self.assertEqual(core["overall"], "PASS")
        core = verdict.build_core(["a", "b"], {"a": baselined, "b": failing})
        self.assertEqual([e["status"] for e in core["gates"]], ["BASELINED", "FAIL"])
        self.assertEqual(core["overall"], "FAIL")


class SeedCommand(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.product = Product(self.tmp / "products" / "p")
        os.rmdir(self.product.baselines)

    def result(self, findings, gate="structure"):
        path = self.tmp / "structure.json"
        path.write_bytes(GateResult(gate, findings, {}).to_json_bytes())
        return path

    def seed(self, *extra, result=None, check="structure"):
        return run_rigor(["baseline", "seed", "--product", self.product.dir / "product.toml", "--check", check,
                          "--result", result or self.result([violation(LONG), violation(LONG_STATEMENTS, 70),
                                                             finding("recursion", module="//a:a")])] + list(extra))

    def test_seed_writes_the_file_and_its_version_and_prints_what_to_sign(self):
        outcome = self.seed()
        self.assertExit(outcome, 0)
        data = (self.product.baselines / "structure.toml").read_bytes()
        sha = jsonio.sha256_hex(data)
        self.assertEqual(baselines.parse("structure", data.decode()), {LONG: 90, LONG_STATEMENTS: 70})
        self.assertEqual((self.product.baselines / "structure.versions" / (sha + ".toml")).read_bytes(), data)
        self.assertIn("sha256: %s" % sha, outcome.stdout)
        self.assertIn("scope: %s" % baselines.version_scope("p", "structure", sha), outcome.stdout)

    def test_seed_with_a_key_writes_the_approval_that_needs_the_human_countersignature(self):
        repo = Repo(self.tmp / "repo")
        sha_commit = repo.commit("first")
        agent = Signer(self.tmp / "agent", name="agent", principal="orchestrator")
        out = self.sub("approvals")
        outcome = self.seed("--repo-sha", sha_commit, "--key", agent.key, "--approvals", out)
        self.assertExit(outcome, 0)
        written = sorted(p.name for p in out.iterdir())
        self.assertEqual(len(written), 2)                # <sha256>.json and its agent signature, no human one
        document = read_json(out / written[0])
        sha = jsonio.sha256_hex((self.product.baselines / "structure.toml").read_bytes())
        self.assertEqual((document["kind"], document["scope"]), ("ratchet", baselines.version_scope("p", "structure", sha)))
        self.assertIn("countersign --approval", outcome.stdout)

    def test_seed_says_to_remove_the_previous_approval_and_names_it(self):
        out = self.sub("approvals")
        previous = plant(out, baselines.version_scope("p", "structure", "e" * 64))
        plant(out, baselines.version_scope("other", "structure", "d" * 64))
        outcome = self.seed("--approvals", out)
        self.assertExit(outcome, 0)
        self.assertIn("then remove the approval of the previous version of p structure", outcome.stdout)
        self.assertEqual([line for line in outcome.stdout.splitlines() if line.startswith("remove: ")],
                         ["remove: %s" % (out / (previous + ".json"))])
        outcome = self.seed()
        self.assertIn("then remove the approval of the previous version", outcome.stdout)
        self.assertNotIn("remove: ", outcome.stdout)

    def test_seed_keeps_what_is_already_baselined_with_its_measure(self):
        found, _, _ = baselines.judge("structure", [violation(LONG, 60), violation(LONG_STATEMENTS), violation(OTHER)],
                                      dict(SEED), [("s" * 64, SEED)])
        self.assertExit(self.seed(result=self.result(found)), 0)
        self.assertEqual(baselines.parse("structure", (self.product.baselines / "structure.toml").read_text()),
                         {LONG: 60, LONG_STATEMENTS: 90, OTHER: 90})

    def test_a_result_of_another_gate_an_unknown_check_or_a_key_without_a_commit_is_exit_2(self):
        self.assertExit(self.seed(result=self.result([], gate="symbols")), 2)
        self.assertExit(self.seed(result=self.result([], gate="symbols"), check="symbols"), 2)
        self.assertExit(self.seed("--key", self.tmp / "nokey"), 2)


class Verify(TempDirTestCase):
    """`rigor verify` names every BASELINED gate and pins the baselines with `--expect-baselines-sha`."""

    def setUp(self):
        super().setUp()
        self.signer = Signer(self.tmp / "verdict-key", name="verdict", principal="grader",
                             namespaces="c-rigor-gate-verdict")
        self.signers = self.signer.write_allowed_signers(self.tmp / "verdict_signers")
        self.verdict = self.tmp / "verdict.json"
        self.fixture = Fixture(str(self.tmp))

    def make(self, bound, structure_findings):
        self.fixture.file_hashes["baselines_sha256"] = bound
        results = {"symbols": {"status": "PASS", "findings": []},
                   "structure": {"status": "PASS", "findings": structure_findings}}
        core = verdict.build_core(["symbols", "structure"], results)
        core["uncached"] = False
        core["inputs"] = self.fixture.inputs()
        document = {"core": core, "core_sha256": jsonio.sha256_hex(jsonio.canonical_dumps(core)), "metadata": {}}
        self.verdict.write_bytes(jsonio.canonical_dumps(document))
        self.signer.sign_file(self.verdict, "c-rigor-gate-verdict")

    def verify(self, *extra):
        return run_rigor(["verify", "--verdict", self.verdict, "--allowed-signers", self.signers, *extra])

    def test_a_pass_that_holds_a_baselined_gate_says_so(self):
        self.make("b" * 64, [finding(baselines.BASELINED, "info", entry="e")])
        outcome = self.verify()
        self.assertExit(outcome, 0)
        self.assertIn("rigor verify: BASELINED structure\n", outcome.stdout)
        self.assertNotIn("BASELINED symbols", outcome.stdout)

    def test_a_plain_pass_names_no_baselined_gate(self):
        self.make(None, [])
        self.assertNotIn("BASELINED", self.verify().stdout)

    def test_expect_baselines_sha_accepts_only_that_digest(self):
        self.make("b" * 64, [])
        self.assertExit(self.verify("--expect-baselines-sha", "b" * 64), 0)
        outcome = self.verify("--expect-baselines-sha", "c" * 64)
        self.assertExit(outcome, 1)
        self.assertIn("baselines_sha256 is %s, expected %s" % ("b" * 64, "c" * 64), outcome.stdout)
        self.assertIn("expected none", self.verify("--expect-baselines-sha", "none").stdout)

    def test_none_accepts_only_a_grade_without_baselines(self):
        self.make(None, [])
        self.assertExit(self.verify("--expect-baselines-sha", "none"), 0)
        outcome = self.verify("--expect-baselines-sha", "b" * 64)
        self.assertExit(outcome, 1)
        self.assertIn("baselines_sha256 is null (no baselines/), expected %s" % ("b" * 64), outcome.stdout)


class DigestCommand(TempDirTestCase):
    def test_digest_prints_what_a_grade_binds_or_none(self):
        product = Product(self.tmp / "products" / "p")
        toml = str(product.dir / "product.toml")
        os.rmdir(product.baselines)
        outcome = run_rigor(["baseline", "digest", "--product", toml])
        self.assertExit(outcome, 0)
        self.assertEqual(outcome.stdout, "none\n")
        product.baselines.mkdir()
        product.version(SEED)
        product.current(SEED)
        outcome = run_rigor(["baseline", "digest", "--product", toml])
        self.assertExit(outcome, 0)
        self.assertEqual(outcome.stdout.strip(), baselines.snapshot(str(product.dir), str(self.tmp / "snap")))
        product.current({LONG: 80})
        self.assertNotEqual(run_rigor(["baseline", "digest", "--product", toml]).stdout, outcome.stdout)
