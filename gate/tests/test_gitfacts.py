"""`rigor gitfacts` (#358): the one git reader of a grade, against the per-path reads it replaced (tests/legacy_gitreads.py)."""

import os
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from rigor_lib import approval_args, approvals, diffparse, gitfacts, gitfacts_data, gitrun, grade_steps, grade_tree
from rigor_lib import product_layout
from rigor_lib.errors import InternalError
from tests import legacy_gitreads
from tests.helpers import Repo, TempDirTestCase, read_json, run_rigor

ODD_NAMES = [b"tab\tname.c", b'quo"te.c', b"back\\slash.c", b"new\nline.c", b"caf\xc3\xa9.c", b"bad\xff.c",
             b"sp ace.c", b"a b/c b.c", b"x b/y.c", b"del\x7f.c", b"bell\x07.c", b"-dash.c", b":colon.c"]


def legacy_added(repo, base, head, entry):
    """(added lines, error) of one path as `suppressions` read it before #358: its own `git diff -U0 -- <path>`."""
    try:
        return tuple(diffparse.added_lines(legacy_gitreads.patch_for_path(repo, base, head, entry.path))), None
    except InternalError as exc:
        return (), str(exc)


def git_subcommands(calls):
    found = []
    for call in calls:
        argv = [os.fsdecode(part) for part in call.args[0]]
        rest = argv[argv.index("-C") + 2:]
        while rest[0] == "-c":
            rest = rest[2:]
        found.append(rest[0])
    return found


class Repository(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.repo = Repo(self.tmp / "repo")
        self.root = str(self.repo.root)

    def assert_same_patches(self, base, head):
        """Every path's added lines (or its error) equal what its own `git diff -- <path>` gave."""
        raw = gitrun.raw_changes(self.root, base, head)
        patches = gitfacts.path_patches(raw, gitrun.full_patch(self.root, base, head))
        self.assertTrue(raw)
        for index, entry in enumerate(raw):
            with self.subTest(path=entry.path, status=entry.status):
                if entry.status == "D":
                    self.assertNotIn(index, patches)
                else:
                    self.assertEqual(patches[index], legacy_added(self.root, base, head, entry))
        return raw, patches


class OddChanges(Repository):
    def test_odd_names_modes_and_contents_give_the_per_path_lines(self):
        self.repo.write("mode.sh", "x\n")
        self.repo.write("gone.c", "bye\n")
        self.repo.write("mod.c", "a\nb\nc\nd\n")
        self.repo.write("dir/f.c", "file under a directory\n")
        self.repo.write("file", "a file that becomes a directory\n")
        self.repo.write("type.c", "a file that becomes a symlink\n")
        self.repo.write("crlf.c", "one\r\n")
        base = self.repo.commit("base")
        for name in ODD_NAMES:
            self.repo.write(name, b"// NOLINT\n" + name + b"\n")
        os.chmod(self.repo.abs("mode.sh"), 0o755)
        self.repo.remove("gone.c")
        self.repo.write("mod.c", "a\nB\nc\nd\ne\n+++ x\n--- y\n@@ -1 +1 @@\n")
        self.repo.remove("dir/f.c")
        os.rmdir(self.repo.abs("dir"))
        self.repo.write("dir", "a directory that became a file\n")
        self.repo.remove("file")
        self.repo.write("file/inner.c", "inner\n")
        self.repo.remove("type.c")
        self.repo.symlink("type.c", "mod.c")
        self.repo.write("crlf.c", "one\r\ntwo\r\n")
        self.repo.write("bin.dat", b"\x00\x01\n\x00// NOLINT\n")
        self.repo.write("nonl.c", "no newline")
        self.repo.write("empty.c", b"")
        self.repo.symlink("link", "-Wno-error")
        self.repo.git("add", "-A")
        self.repo.add_gitlink("sub", "1" * 40)
        head = self.repo.commit("head", add_all=False)
        raw, patches = self.assert_same_patches(base, head)
        statuses = {entry.path: entry.status for entry in raw}
        self.assertEqual((statuses[b"type.c"], statuses[b"gone.c"], statuses[b"sub"]), ("T", "D", "A"))
        typed = [i for i, entry in enumerate(raw) if entry.path == b"type.c"][0]
        self.assertEqual(patches[typed], ((), "unexpected line inside a hunk"))   # as before: suppressions raises it

    def test_a_directory_that_became_a_file_keeps_the_lines_of_its_old_pathspec(self):
        self.repo.write("d/f.c", "old\n")
        self.repo.write("d/g.c", "old\n")
        self.repo.write("e/h.c", "kept\n")
        base = self.repo.commit("base")
        for path in ("d/f.c", "d/g.c"):
            self.repo.remove(path)
        os.rmdir(self.repo.abs("d"))
        self.repo.write("d", "now a file\n")
        self.repo.write("d.c", "next to it\n")
        head = self.repo.commit("head")
        raw, patches = self.assert_same_patches(base, head)
        index = [i for i, entry in enumerate(raw) if entry.path == b"d"][0]
        self.assertEqual(patches[index], ((), "unexpected line inside a hunk"))

    def test_a_modified_submodule_and_a_mode_only_change(self):
        self.repo.write("run.sh", "x\n")
        self.repo.git("add", "-A")
        self.repo.add_gitlink("sub", "1" * 40)
        base = self.repo.commit("base", add_all=False)
        os.chmod(self.repo.abs("run.sh"), 0o755)
        self.repo.git("add", "-A")
        self.repo.add_gitlink("sub", "2" * 40)
        head = self.repo.commit("head", add_all=False)
        _, patches = self.assert_same_patches(base, head)
        self.assertEqual(sorted(patches.values())[1][0], ((1, b"Subproject commit " + b"2" * 40),))

    def test_hostile_repository_config_changes_nothing(self):
        self.repo.write("a.c", "a\n")
        base = self.repo.commit("base")
        for key, value in (("core.quotePath", "false"), ("diff.noprefix", "true"), ("diff.mnemonicPrefix", "true"),
                           ("color.ui", "always"), ("diff.external", "/bin/false"), ("diff.renames", "copies")):
            self.repo.git("config", key, value)
        self.repo.write("a.c", "a\nb\n")
        self.repo.write("café.c", "x\n")
        self.repo.write(b"tab\there.c", "y\n")
        head = self.repo.commit("head")
        self.assert_same_patches(base, head)


class Sections(TempDirTestCase):
    def entry(self, path, status="M"):
        return gitrun.ChangedEntry("100644", "100644", status, path, "a" * 40, "b" * 40)

    def test_the_header_is_quoted_as_git_quotes_it(self):
        self.assertEqual(gitfacts.header(b"a.c"), b"diff --git a/a.c b/a.c")
        self.assertEqual(gitfacts.header(b"t\tx\"\\\xff"), b'diff --git "a/t\\tx\\"\\\\\\377" "b/t\\tx\\"\\\\\\377"')

    def test_a_section_for_no_entry_or_an_entry_without_one_is_an_internal_error(self):
        patch = b"diff --git a/x b/x\n@@ -1 +1 @@\n-a\n+b\n"
        self.assertEqual(gitfacts.path_patches([self.entry(b"x")], patch), {0: (((1, b"b"),), None)})
        for entries, text in (([self.entry(b"y")], patch), ([self.entry(b"x"), self.entry(b"y")], patch),
                              ([], patch), ([self.entry(b"x")], b"junk\n" + patch)):
            with self.subTest(entries=entries, text=text), self.assertRaises(InternalError):
                gitfacts.path_patches(entries, text)


class ProcessCount(Repository):
    def grow(self, count):
        for number in range(count):
            self.repo.write("core/f%d.c" % number, "int f%d;\n" % number)
        return self.repo.commit("grow %d" % count)

    def calls(self, base, head, product):
        with mock.patch.object(gitrun.subprocess, "run", wraps=gitrun.subprocess.run) as ran:
            facts = gitfacts.read(self.root, base, head, product)
        return git_subcommands(ran.call_args_list), facts

    def test_the_number_of_git_processes_does_not_grow_with_the_change(self):
        layout = self.tmp / "product.toml"
        layout.write_text('name = "p"\n[layout]\ninclude = ["core/**"]\n', encoding="utf-8")
        product = product_layout.load_product(str(layout))
        base = self.repo.commit("empty")
        small, small_facts = self.calls(base, self.grow(2), product)
        large, large_facts = self.calls(base, self.grow(60), product)
        self.assertEqual(small, ["merge-base", "diff", "diff", "ls-tree", "cat-file"])
        self.assertEqual(large, small)
        self.assertEqual((len(small_facts.changed), len(large_facts.changed)), (2, 60))
        self.assertEqual(len(large_facts.blobs), 60)


class Document(Repository):
    def facts(self):
        self.repo.write("core/a.c", "a\n")
        self.repo.write(b"core/caf\xe9.c", b"\xff latin\n")
        base = self.repo.commit("base")
        self.repo.write("core/a.c", "a\n// NOLINT\n")
        self.repo.write("docs/x.md", "x\n")
        head = self.repo.commit("head")
        layout = self.tmp / "product.toml"
        layout.write_text('name = "p"\n[layout]\ninclude = ["core/**"]\n', encoding="utf-8")
        self.product = product_layout.load_product(str(layout))
        return gitfacts.read(self.root, base, head, self.product)

    def test_written_facts_read_back_equal(self):
        facts = self.facts()
        directory = str(self.tmp / "facts")
        gitfacts_data.write(directory, facts)
        loaded = gitfacts_data.load(directory)
        self.assertEqual((loaded.base, loaded.head, loaded.merge_base, loaded.changed, loaded.tree, loaded.frozen),
                         (facts.base, facts.head, facts.merge_base, facts.changed, facts.tree, facts.frozen))
        for blob_id, data in facts.blobs.items():
            self.assertEqual(loaded.blob(blob_id), data)
        self.assertEqual([c.path for c in facts.changed], [b"core/a.c", b"docs/x.md"])
        self.assertEqual(facts.changed[0].added, ((2, b"// NOLINT"),))

    def test_only_the_blobs_a_gate_reads_are_kept(self):
        facts = self.facts()
        copied = gitfacts_data.copied(self.product, facts.tree)
        self.assertEqual([e.path for e in copied], [b"core/a.c"])   # the non-UTF-8 name is never copied
        wanted = {e.blob for e in copied} | {c.new_blob for c in facts.changed}
        self.assertEqual(set(facts.blobs), wanted)

    def test_a_missing_or_odd_blob_is_an_internal_error(self):
        directory = str(self.tmp / "facts")
        gitfacts_data.write(directory, self.facts())
        loaded = gitfacts_data.load(directory)
        for blob_id in ("0" * 40, "../gitfacts.json", "A" * 40):
            with self.subTest(blob=blob_id), self.assertRaises(InternalError):
                loaded.blob(blob_id)

    def test_a_document_of_another_shape_is_an_internal_error(self):
        directory = str(self.tmp / "facts")
        gitfacts_data.write(directory, self.facts())
        path = Path(directory) / gitfacts_data.FILE_NAME
        document = read_json(path)
        for broken in (dict(document, version=2), dict(document, extra=1), dict(document, changed=[{"path": 1}])):
            with self.subTest(broken=sorted(broken)), self.assertRaises(InternalError):
                gitfacts_data.from_document(broken, {})

    def test_the_command_writes_the_directory(self):
        facts = self.facts()
        out = self.tmp / "cli"
        outcome = run_rigor(["gitfacts", "--repo", self.root, "--base", facts.base, "--head", facts.head,
                             "--dir", out])
        self.assertExit(outcome, 0)
        loaded = gitfacts_data.load(str(out))
        self.assertEqual((loaded.merge_base, loaded.changed), (facts.merge_base, facts.changed))
        self.assertExit(run_rigor(["gitfacts", "--repo", self.root, "--base", "nope", "--head", facts.head,
                                   "--dir", self.tmp / "cli2"]), 2)


class ResolveCommand(TempDirTestCase):
    def test_it_writes_the_document_and_an_error_is_exit_2_with_the_document_kept(self):
        repo = Repo(self.tmp / "repo")
        head = repo.commit("one")
        out = self.tmp / "resolved.json"
        empty = self.sub("approvals")
        self.assertExit(run_rigor(["approvals", "resolve", "--repo", repo.root, "--head", head, "--approvals", empty,
                                   "--out", out]), 0)
        self.assertEqual(read_json(out), {"error": None, "problems": [], "valid": []})
        outcome = run_rigor(["approvals", "resolve", "--repo", repo.root, "--head", head,
                             "--approvals", self.tmp / "missing", "--out", out])
        self.assertExit(outcome, 2)
        self.assertIn("approvals path is not a directory", read_json(out)["error"])


class TreeOfTheHead(Repository):
    def test_the_tree_is_what_ls_tree_lists_with_gitlinks_and_symlinks(self):
        self.repo.write("a.c", "a\n")
        self.repo.symlink("l", "a.c")
        self.repo.git("add", "-A")
        self.repo.add_gitlink("vendor", "3" * 40)
        head = self.repo.commit("head", add_all=False)
        facts = gitfacts.read(self.root, head, head)
        self.assertEqual([(e.mode, e.kind, e.blob, e.path) for e in facts.tree],
                         [(e.mode, e.kind, e.blob, e.path) for e in grade_tree.list_tree(self.root, head)])
        self.assertEqual(facts.tree_paths(), legacy_gitreads.tree_paths(self.root, head))
        self.assertEqual(facts.changed, ())


class CloneStep(TempDirTestCase):
    """`clone` writes both files; an approvals error is kept and raised by the first gate that reads approvals."""

    def grading(self, approvals_dir):
        repo = Repo(self.tmp / "repo")
        repo.write("core/a.c", "int a;\n")
        base = repo.commit("base")
        repo.write("core/a.c", "int a;\nint b;\n")
        head = repo.commit("head")
        layout = self.tmp / "product.toml"
        layout.write_text('name = "p"\n[layout]\ninclude = ["core/**"]\n', encoding="utf-8")
        args = SimpleNamespace(product_repo=str(repo.root), base=base, head=head, approvals=approvals_dir,
                               allowed_signers=approval_args.DEFAULT_ALLOWED_SIGNERS, human_signers=None,
                               product=str(layout))
        work = self.sub("work")
        return SimpleNamespace(args=args, work=str(work), src=str(work / "src"),
                               product=product_layout.load_product(str(layout)), gitfacts=str(work / "gitfacts"),
                               approvals_resolved=str(work / "approvals.resolved.json"))

    def test_clone_writes_the_facts_and_the_approvals(self):
        g = self.grading(None)
        result = grade_steps.clone_gate(g)
        facts = gitfacts_data.load(g.gitfacts)
        self.assertEqual((result.metadata["merge_base"], facts.base, facts.head), (facts.merge_base, g.base, g.head))
        self.assertEqual(approvals.load_resolved(g.approvals_resolved).valid, [])
        self.assertEqual(grade_steps.suppressions_gate(g).status, "PASS")

    def test_both_files_are_read_only_and_the_next_grade_clears_them(self):
        g = self.grading(None)
        grade_steps.clone_gate(g)
        written = [g.approvals_resolved] + [str(p) for p in Path(g.gitfacts).rglob("*") if p.is_file()]
        self.assertGreater(len(written), 2)
        for path in written:
            with self.subTest(path=path):
                self.assertEqual(os.stat(path).st_mode & 0o222, 0)
        with self.assertRaises(PermissionError):
            Path(g.approvals_resolved).write_text("{}")
        with self.assertRaises(PermissionError):
            Path(written[-1]).write_bytes(b"")
        for directory in (g.gitfacts, os.path.join(g.gitfacts, gitfacts_data.BLOBS)):
            self.assertTrue(os.stat(directory).st_mode & 0o200, directory)
        work = os.path.dirname(g.gitfacts)
        grade_steps.grade_context.prepare_work(work)
        self.assertFalse(os.path.lexists(g.gitfacts) or os.path.lexists(g.approvals_resolved))

    def test_an_approvals_error_fails_the_first_reader_with_the_message_it_always_had(self):
        missing = str(self.tmp / "no-such-approvals")
        g = self.grading(missing)
        self.assertEqual(grade_steps.clone_gate(g).status, "PASS")
        with self.assertRaises(InternalError) as old:
            legacy_gitreads.load_approvals(missing, g.src, g.head, approval_args.DEFAULT_ALLOWED_SIGNERS)
        with self.assertRaises(InternalError) as new:
            grade_steps.suppressions_gate(g)
        self.assertEqual(str(new.exception), str(old.exception))
        with self.assertRaises(InternalError):
            approvals.load_resolved(g.approvals_resolved)
