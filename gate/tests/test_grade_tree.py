"""`grade_tree.read_blobs` (one `git cat-file --batch`) against the per-file reads it replaced (#356)."""

import os
import shutil
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from rigor_lib import gitrun, grade_context, grade_steps, grade_tree, jsonio, paths, product_layout
from rigor_lib.errors import InternalError
from tests.helpers import Repo, TempDirTestCase

ROOT = Path(grade_context.GATE_ROOT)
LEGACY_MODES = {"100644": 0o644, "100755": 0o755}


def legacy_read_blob(repo, entry):
    return gitrun.run_git(repo, ["cat-file", "blob", entry.blob])


def legacy_copy_gate(repo, sha, tree):
    manifest = {}
    buckconfig = None
    for entry in grade_tree.list_tree(repo, sha):
        text = paths.match_text(entry.path)
        data = legacy_read_blob(repo, entry)
        if text == ".buckconfig":
            buckconfig = data
        if text in (".buckconfig", ".buckroot"):
            continue
        if entry.mode == "120000":
            manifest["gate/" + text] = grade_tree.write_symlink(os.path.join(tree, "gate"), text, data)
            continue
        if entry.mode not in LEGACY_MODES:
            raise InternalError("gate commit holds an unsupported entry: %s" % text)
        manifest["gate/" + text] = grade_tree.write_file(os.path.join(tree, "gate"), text, data,
                                                         LEGACY_MODES[entry.mode])
    return manifest, buckconfig


def gate_head():
    return gitrun.run_git(str(ROOT), ["rev-parse", "--verify", "HEAD"]).decode("ascii").strip()


def assemble_bytes(g, tree):
    found, _, full = grade_steps.assemble_tree(g, tree)
    metadata = {"manifest": [[path, full[path]] for path in sorted(full)]}
    return jsonio.canonical_dumps({"findings": found, "metadata": metadata})


def files_under(root):
    found = {}
    for base, _dirs, names in os.walk(root):
        for name in names:
            path = os.path.join(base, name)
            found[os.path.relpath(path, root)] = (os.lstat(path).st_mode, _content(path))
    return found


def _content(path):
    if os.path.islink(path):
        return os.readlink(path).encode()
    with open(path, "rb") as handle:
        return handle.read()


class LegacyGate:
    cached = {}

    @classmethod
    def copy(cls, sha, scratch):
        cls.cached[sha] = legacy_copy_gate(str(ROOT), sha, scratch)
        return cls.cached[sha]

    @classmethod
    def result(cls, sha, scratch):
        return cls.cached[sha] if sha in cls.cached else cls.copy(sha, scratch)


def git_subcommand(call):
    argv = [os.fsdecode(part) for part in call.args[0]]
    return argv[argv.index("-C") + 2]


class GateCommit(TempDirTestCase):
    def test_the_gate_copy_is_byte_identical_to_one_process_per_file(self):
        sha = gate_head()
        new = grade_tree.copy_gate(str(ROOT), sha, str(self.tmp / "new"))
        old = LegacyGate.copy(sha, str(self.tmp / "old"))
        self.assertEqual(jsonio.canonical_dumps(new[0]), jsonio.canonical_dumps(old[0]))
        self.assertEqual(new[1], old[1])
        self.assertEqual(files_under(self.tmp / "new"), files_under(self.tmp / "old"))

    def test_the_gate_copy_runs_one_git_process_for_every_blob(self):
        sha = gate_head()
        with mock.patch.object(grade_tree.subprocess, "run", wraps=grade_tree.subprocess.run) as run:
            manifest, _ = grade_tree.copy_gate(str(ROOT), sha, str(self.tmp / "new"))
        self.assertGreater(len(manifest), 1000)
        self.assertEqual([git_subcommand(call) for call in run.call_args_list], ["ls-tree", "cat-file"])


class Products(TempDirTestCase):
    def grading(self, repo, layout):
        (self.tmp / "product.toml").write_text(layout, encoding="utf-8")
        product = product_layout.load_product(str(self.tmp / "product.toml"))
        # `root`: the product cell's name before #361, so the generated `.buckconfig` is the legacy code's byte for byte
        return SimpleNamespace(src=str(repo.root), head=repo.commit(), gate_sha=gate_head(), product=product,
                               product_cell="root")

    def assert_same_assembly(self, g):
        legacy = LegacyGate.result(g.gate_sha, str(self.sub("legacy-gate")))
        new = assemble_bytes(g, str(self.tmp / "new"))
        with mock.patch.object(grade_tree, "copy_gate", return_value=legacy), \
                mock.patch.object(grade_tree, "read_blob", legacy_read_blob):
            old = assemble_bytes(g, str(self.tmp / "old"))
        self.assertEqual(new, old)
        self.assertGreater(new.count(b'"gate/'), 1000)

    def test_the_canary_base_product(self):
        shutil.copytree(ROOT / "canaries" / "_base" / "product", self.tmp / "base")
        layout = (ROOT / "canaries" / "_base" / "product.toml").read_text(encoding="utf-8")
        self.assert_same_assembly(self.grading(Repo(self.tmp / "base"), layout))

    def test_the_examples_as_one_product(self):
        shutil.copytree(ROOT / "examples", self.tmp / "examples")
        g = self.grading(Repo(self.tmp / "examples"), 'name = "examples"\n[layout]\ninclude = ["**"]\n')
        self.assert_same_assembly(g)

    def test_a_product_with_every_kind_of_entry(self):
        repo = Repo(self.tmp / "odd")
        repo.write("core/a.c", "same\n")
        repo.write("core/b.c", "same\n")
        repo.write("core/empty.c", b"")
        repo.write("core/run.sh", "#!/bin/sh\n", mode=0o755)
        repo.write("core/bytes.bin", bytes(range(256)) * 64 + b"\n0123456789abcdef blob 9\n")
        repo.write("core/no-newline.h", "x")
        repo.write(b"core/caf\xe9.c", "latin-1 name\n")
        repo.write(".buckconfig", "[x]\n")
        repo.write("tools/t.sh", "t\n")
        repo.write("outside/o.c", "o\n")
        repo.symlink("core/link.c", "a.c")
        g = self.grading(repo, 'name = "odd"\n[layout]\ninclude = ["core/**", ".buckconfig", "tools/**"]\n')
        self.assert_same_assembly(g)


class WorkerImage(TempDirTestCase):
    """#363: a grading tree pins the worker image of the gate commit, whatever the product's files say, and `assemble`
    records it for the verdict."""

    grading = Products.grading

    def test_the_tree_pins_the_gate_commits_worker_image(self):
        repo = Repo(self.tmp / "odd")
        repo.write("core/a.c", "a\n")
        repo.write(".buckconfig", "[rbe]\n  worker_image_digest = sha256:%s\n" % ("0" * 64))
        g = self.grading(repo, 'name = "odd"\n[layout]\ninclude = ["core/**", ".buckconfig"]\n')
        g.tree = str(self.tmp / "tree")
        pinned = grade_tree.worker_image(gitrun.run_git(str(ROOT), ["show", g.gate_sha + ":.buckconfig"]))
        self.assertIsNotNone(pinned)
        result = grade_steps.assemble_gate(g)
        self.assertEqual(result.metadata["worker_image"], pinned)
        tree_config = (Path(g.tree) / ".buckconfig").read_bytes()
        self.assertEqual(grade_tree.worker_image(tree_config), pinned)
        self.assertEqual(dict(result.metadata["manifest"])[".buckconfig"], jsonio.sha256_hex(tree_config))


class Batch(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.repo = Repo(self.tmp / "r")
        self.repo.write("a", "one\n")
        self.repo.write("b", b"")
        self.repo.write("c", "three\n")
        self.entries = grade_tree.list_tree(str(self.repo.root), self.repo.commit())

    def reply(self, entry):
        data = grade_tree.read_blob(str(self.repo.root), entry)
        return b"%s blob %d\n%s\n" % (entry.blob.encode(), len(data), data)

    def test_blobs_come_back_in_the_order_asked(self):
        backwards = list(reversed(self.entries))
        self.assertEqual(grade_tree.read_blobs(str(self.repo.root), backwards), [b"three\n", b"", b"one\n"])

    def test_replies_in_another_order_are_an_internal_error(self):
        first, _, third = self.entries
        with self.assertRaises(InternalError):
            grade_tree._split_batch(self.reply(third) + self.reply(first), [first.blob, third.blob])

    def test_a_well_formed_reply_for_another_blob_is_an_internal_error(self):
        first, _, third = self.entries
        with self.assertRaises(InternalError):
            grade_tree._split_batch(self.reply(third), [first.blob])

    def test_git_failing_is_an_internal_error(self):
        with self.assertRaises(InternalError):
            grade_tree.read_blobs(str(self.tmp / "no-such-repo"), self.entries)

    def test_no_entries_reads_nothing(self):
        self.assertEqual(grade_tree.read_blobs(str(self.repo.root), []), [])

    def test_a_missing_blob_is_an_internal_error(self):
        gone = grade_tree.TreeEntry("100644", "blob", "0" * 40, b"x")
        with self.assertRaises(InternalError):
            grade_tree.read_blobs(str(self.repo.root), self.entries + [gone])

    def test_a_commit_is_not_a_blob(self):
        head = self.repo.git("rev-parse", "HEAD")
        with self.assertRaises(InternalError):
            grade_tree.read_blob(str(self.repo.root), grade_tree.TreeEntry("160000", "commit", head, b"x"))

    def test_a_reply_cut_short_or_too_long_is_an_internal_error(self):
        blob = self.entries[0].blob
        replies = (b"blob 4\none", b"blob 4\none\n", b"blob 4\none\nX", b"blob 4\none\n\nX", b"blob x\n",
                   b"tree 4\none\n\n", b"missing")
        for raw in [blob.encode() + b" " + reply for reply in replies] + [b""]:
            with self.subTest(raw=raw), self.assertRaises(InternalError):
                grade_tree._split_batch(raw, [blob])


if __name__ == "__main__":
    unittest.main()
