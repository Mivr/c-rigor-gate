"""The secret patterns of `rigor suppressions` (#215): the test-key marker, the entropy filter, real keys."""

from argparse import Namespace

from rigor_lib import grade_tree, patterns, suppressions
from tests import secret_samples
from tests.helpers import HumanSigner, Signer, run_rigor
from tests.test_suppressions import SuppressionCase, scope_of

MARKER = patterns.TEST_KEY_MARKER
KEY_LABEL = "PRIVATE KEY"


def pem_lines(label=KEY_LABEL):
    return [secret_samples.pem_begin(label), secret_samples.fake(secret_samples.ALNUM, 64),
            secret_samples.pem_end(label)]


def text(lines):
    return "".join(line + "\n" for line in lines)


class MarkerTableTests(SuppressionCase):
    def test_marker_is_the_comment_of_the_gate_test_pki(self):
        self.assertEqual(MARKER, "THROWAWAY TEST KEY")

    def test_every_secret_pattern_is_accepted_under_the_marker(self):
        secret_ids = [p.pattern_id for p in patterns.FORBIDDEN_PATTERNS if p.secret]
        self.assertEqual(sorted(secret_ids),
                         ["bearer-token", "cloud-api-key", "password-assignment", "private-key"])
        for pattern_id in secret_ids:
            for sample in secret_samples.RED[pattern_id]:
                with self.subTest(sample=sample):
                    self.assertIn(pattern_id, patterns.matching_pattern_ids("x.conf", sample))
                    self.assertEqual(patterns.matching_pattern_ids("x.conf", sample + " # " + MARKER), [])
                    self.assertEqual(patterns.matching_pattern_ids("x.conf", sample, "# " + MARKER), [])

    def test_marker_does_not_accept_a_non_secret_pattern(self):
        self.assertEqual(patterns.matching_pattern_ids("src/x.c", "x(); // NOLINT " + MARKER), ["nolint"])
        self.assertEqual(patterns.matching_pattern_ids("src/x.c", "-Wno-error", MARKER), ["wno-flag"])

    def test_marker_must_be_spelled_exactly(self):
        line = secret_samples.pem_begin(KEY_LABEL)
        for above in ("# throwaway test key", "# THROWAWAY  TEST KEY", "# TEST KEY", "# THROWAWAY"):
            self.assertEqual(patterns.matching_pattern_ids("k.pem", line, above), ["private-key"], above)

    def test_is_secret_pattern(self):
        self.assertTrue(patterns.is_secret_pattern("private-key"))
        self.assertFalse(patterns.is_secret_pattern("nolint"))
        self.assertFalse(patterns.is_secret_pattern("no-such-pattern"))


class EntropyTests(SuppressionCase):
    def test_shannon_entropy(self):
        self.assertEqual(patterns.shannon_entropy(""), 0.0)
        self.assertEqual(patterns.shannon_entropy("aaaa"), 0.0)
        self.assertAlmostEqual(patterns.shannon_entropy("abab"), 1.0)
        self.assertAlmostEqual(patterns.shannon_entropy("0123456789abcdef"), 4.0)

    def test_looks_random(self):
        self.assertTrue(patterns.looks_random(secret_samples.fake(secret_samples.URLSAFE, 20)))
        self.assertTrue(patterns.looks_random(secret_samples.fake("0123456789abcdef", 32)))
        self.assertFalse(patterns.looks_random(secret_samples.fake(secret_samples.URLSAFE, 19)))
        self.assertFalse(patterns.looks_random("x" * 40))
        self.assertFalse(patterns.looks_random("tokentokentokentokentoken"))
        self.assertFalse(patterns.looks_random("deadbeef" * 4))

    def test_hex_tokens_have_their_own_floor(self):
        token = "0123456789abcdef0123456789abcdef"[:20] + "00000000"  # hex, entropy between the two floors
        entropy = patterns.shannon_entropy(token)
        self.assertGreaterEqual(entropy, patterns.RANDOM_MIN_ENTROPY_HEX)
        self.assertLess(entropy, patterns.RANDOM_MIN_ENTROPY)
        self.assertTrue(patterns.looks_random(token))
        self.assertFalse(patterns.looks_random(token.replace("0", "g")))  # not hex any more: the higher floor

    def test_one_random_token_on_a_line_with_a_placeholder_is_found(self):
        bearer = secret_samples.word("Bea", "rer ")
        line = bearer + "x" * 30 + " " + bearer + secret_samples.TOKEN
        self.assertEqual(patterns.matching_pattern_ids("src/x.c", line), ["bearer-token"])
        self.assertEqual(patterns.matching_pattern_ids("src/x.c", bearer + "x" * 30), [])


class SecretDiffTests(SuppressionCase):
    def test_key_without_marker_is_flagged_on_its_begin_line(self):
        self.repo.write("conf/server.example.toml", text(["[tls]", 'key = """'] + pem_lines() + ['"""']))
        self.assertFlags([("forbidden-pattern", "conf/server.example.toml", 3, "private-key")])

    def test_key_with_marker_on_the_line_above_is_clean(self):
        self.repo.write("tests/peer.key.pem", text(["# " + MARKER + ". Public test data."] + pem_lines()))
        self.assertClean()

    def test_marker_two_lines_above_does_not_count(self):
        self.repo.write("tests/peer.key.pem", text(["# " + MARKER, "#"] + pem_lines()))
        self.assertFlags([("forbidden-pattern", "tests/peer.key.pem", 3, "private-key")])

    def test_marker_below_or_in_another_file_does_not_count(self):
        self.repo.write("tests/peer.key.pem", text(pem_lines() + ["# " + MARKER]))
        self.repo.write("tests/marker.txt", "# " + MARKER + "\n")
        self.assertFlags([("forbidden-pattern", "tests/peer.key.pem", 1, "private-key")])

    def test_unchanged_marker_line_above_a_changed_line_is_read_from_head(self):
        self.repo.git("checkout", "-q", "main")
        self.repo.write("tests/peer.key.pem", text(["# " + MARKER] + pem_lines("CERTIFICATE")))
        new_base = self.repo.commit("certificate under the marker")
        self.repo.git("checkout", "-q", "task")
        self.repo.git("merge", "-q", "--ff-only", "main")
        self.repo.write("tests/peer.key.pem", text(["# " + MARKER] + pem_lines()))
        self.assertClean(base=new_base)

    def test_unchanged_line_above_without_marker_still_flags(self):
        self.repo.git("checkout", "-q", "main")
        self.repo.write("tests/peer.key.pem", text(["# a key"] + pem_lines("CERTIFICATE")))
        new_base = self.repo.commit("certificate")
        self.repo.git("checkout", "-q", "task")
        self.repo.git("merge", "-q", "--ff-only", "main")
        self.repo.write("tests/peer.key.pem", text(["# a key"] + pem_lines()))
        self.assertFlags([("forbidden-pattern", "tests/peer.key.pem", 2, "private-key")], base=new_base)

    def test_removing_the_marker_flags_the_unchanged_key(self):
        self.repo.git("checkout", "-q", "main")
        self.repo.write("tests/peer.key.pem", text(["# " + MARKER] + pem_lines()))
        new_base = self.repo.commit("marked key")
        self.repo.git("checkout", "-q", "task")
        self.repo.git("merge", "-q", "--ff-only", "main")
        self.repo.write("tests/peer.key.pem", text(["# no longer marked"] + pem_lines()))
        head = self.repo.commit("marker dropped")
        graded = [e for e in grade_tree.list_tree(str(self.repo.root), head) if e.path == b"tests/peer.key.pem"]
        result = suppressions.run(Namespace(repo=str(self.repo.root), base=new_base, head=head,
                                            approvals=None, allowed_signers=None), graded)
        self.assertEqual(sorted((f["rule"], f["line"], f["pattern"]) for f in result.findings),
                         [("forbidden-pattern-in-tree", 2, "private-key")])

    def test_marked_key_committed_before_the_base_is_clean_in_the_tree_scan(self):
        self.repo.write("tests/peer.key.pem", text(["# " + MARKER] + pem_lines()))
        self.repo.write("tests/bare.key.pem", text(pem_lines()))
        graded_base = self.repo.commit("ungraded ancestor")
        self.repo.write("README.md", "changed\n")
        head = self.repo.commit("work")
        graded = [e for e in grade_tree.list_tree(str(self.repo.root), head) if e.path.startswith(b"tests/")]
        result = suppressions.run(Namespace(repo=str(self.repo.root), base=graded_base, head=head,
                                            approvals=None, allowed_signers=None), graded)
        self.assertEqual(sorted((f["rule"], f["path"], f["line"]) for f in result.findings),
                         [("forbidden-pattern-in-tree", "tests/bare.key.pem", 1)])

    def test_marker_on_the_last_line_is_not_above_the_first(self):
        # No newline at the end: the last line is the marker, and nothing wraps round to line 1.
        content = text(pem_lines()) + "# " + MARKER
        self.repo.write("tests/peer.key.pem", content)
        self.assertFlags([("forbidden-pattern", "tests/peer.key.pem", 1, "private-key")])
        self.repo.git("reset", "-q", "--hard", self.base)
        self.repo.write("tests/peer.key.pem", content)
        graded_base = self.repo.commit("ungraded ancestor")
        self.repo.write("README.md", "changed\n")
        head = self.repo.commit("work")
        graded = [e for e in grade_tree.list_tree(str(self.repo.root), head) if e.path.startswith(b"tests/")]
        result = suppressions.run(Namespace(repo=str(self.repo.root), base=graded_base, head=head,
                                            approvals=None, allowed_signers=None), graded)
        self.assertEqual(sorted((f["rule"], f["path"], f["line"]) for f in result.findings),
                         [("forbidden-pattern-in-tree", "tests/peer.key.pem", 1)])

    def test_bearer_token_in_source_is_flagged(self):
        line = 'static const char auth[] = "Authorization: %s%s";' % (secret_samples.word("Bea", "rer "),
                                                                     secret_samples.TOKEN)
        self.repo.write("src/a.c", "int a;\n%s\nint c;\nint d;\nint e;\nint f;\n" % line)
        self.assertFlags([("forbidden-pattern", "src/a.c", 2, "bearer-token")])

    def test_generated_ssh_key_is_flagged(self):
        signer = Signer(self.tmp / "keys")  # a throwaway key made by ssh-keygen for this test only
        self.repo.write("deploy/id_ed25519", signer.key.read_bytes())
        self.assertFlags([("forbidden-pattern", "deploy/id_ed25519", 1, "private-key")])

    def test_gate_test_pki_layout_is_clean(self):
        # The shape of third_party/tls_peer/pki/*.key.pem: the marker comment, then the PEM block.
        note = "# %s (c-rigor-gate T012). Public test data, never a secret, never reuse." % MARKER
        self.repo.write("pki/rsa_valid.key.pem", text([note] + pem_lines()))
        self.repo.write("pki/root_ca.pem", text(pem_lines("CERTIFICATE")))
        self.assertClean()


class SecretApprovalTests(SuppressionCase):
    def test_signed_suppression_naming_the_hit_turns_it_green(self):
        signer = Signer(self.tmp / "keys")
        allowed = signer.write_allowed_signers(self.tmp / "allowed_signers")
        approvals_dir = self.sub("approvals")
        self.repo.write("conf/app.ini", "[db]\n%s = \"%s\"\n" % (secret_samples.PASSWORD,
                                                                 secret_samples.fake(secret_samples.ALNUM, 12)))
        head = self.repo.commit("work")
        outcome, _ = self.grade(head=head)
        self.assertExit(outcome, 1)
        outcome = run_rigor(["approve", "--kind", "suppression", "--scope",
                             scope_of("conf/app.ini", 2, "password-assignment"), "--reason", "ok",
                             "--repo-sha", self.base, "--key", signer.key, "--out", approvals_dir])
        self.assertExit(outcome, 0)
        human = HumanSigner(self.tmp / "human")  # #270: a suppression loosens a check
        human.countersign(outcome.stdout.strip())
        outcome, result = self.grade(["--approvals", approvals_dir, "--allowed-signers", allowed,
                                      "--human-signers", human.write_human_signers(self.tmp / "humans")], head=head)
        self.assertExit(outcome, 0)
        self.assertEqual(result["findings"], [])
        self.assertEqual(len(result["metadata"]["approvals_used"]), 1)
