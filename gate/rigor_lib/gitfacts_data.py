"""`gitfacts.json`: everything a grade learns from the product's git history (#358).

docs/grade.md, "Git facts and resolved approvals".

`rigor gitfacts` (gitfacts.py) is the one reader of the history. It writes a directory:

    gitfacts.json   the commits, the changed paths with their added lines, the head's tree listing and the files of
                    the merge base that the frozen interfaces of `decoupling` are compared with
    blobs/<id>      the bytes of every blob a gate reads, named by its git blob id

This module reads that directory and runs no git, so a gate that reads it never touches the clone. Byte strings
(paths, added lines) are stored as latin-1 text, one code point per byte, so they come back exactly.
"""

import os
import re
from dataclasses import dataclass

from rigor_lib import jsonio, paths, product_layout
from rigor_lib.errors import InternalError

FILE_NAME = "gitfacts.json"
BLOBS = "blobs"
VERSION = 1
GITLINK_MODE = "160000"
PLAIN_FILE_MODES = ("100644", "100755")
_BLOB_ID = re.compile(r"[0-9a-f]{40}")
_TOP_KEYS = {"version", "base", "head", "merge_base", "changed", "tree", "frozen"}


@dataclass(frozen=True)
class Change:
    """One path of `git diff --raw merge_base head`. `added`: (new line number, bytes) of each added line of the path's
    zero-context patch; `patch_error`: why that patch could not be read (the `suppressions` gate raises it), or None."""
    old_mode: str
    new_mode: str
    status: str
    path: bytes
    old_blob: str
    new_blob: str
    added: tuple
    patch_error: object = None


@dataclass(frozen=True)
class Entry:
    """One entry of `git ls-tree -r head`."""
    mode: str
    kind: str
    blob: str
    path: bytes


@dataclass(frozen=True)
class GitFacts:
    base: str
    head: str
    merge_base: str
    changed: tuple    # Change, sorted by raw path bytes
    tree: tuple       # Entry, in ls-tree order
    frozen: object    # None, {"error": text}, or {"paths": [merge-base files], "files": {path: blob id}}
    blobs: object     # blob id -> bytes

    def blob(self, blob_id):
        try:
            return self.blobs[blob_id]
        except KeyError:
            raise InternalError("gitfacts holds no blob %s" % blob_id) from None

    def tree_paths(self):
        return [entry.path for entry in self.tree]


class BlobDirectory:
    """The `blobs/` directory of a written gitfacts, read one blob at a time."""

    def __init__(self, directory):
        self.directory = directory

    def __getitem__(self, blob_id):
        if not _BLOB_ID.fullmatch(blob_id):
            raise KeyError(blob_id)
        try:
            return jsonio.read_bytes(os.path.join(self.directory, blob_id))
        except FileNotFoundError:
            raise KeyError(blob_id) from None


def copied(product, entries):
    """The entries the product's layout copies into a grading tree: plain files with a safe UTF-8 path that it includes."""
    found = []
    for entry in entries:
        try:
            text = entry.path.decode("utf-8")
        except UnicodeDecodeError:
            continue
        if paths.unsafe_path_reason(text) is None and product_layout.classify(product, text) == product_layout.COPY \
                and entry.mode in PLAIN_FILE_MODES:
            found.append(entry)
    return found


def _text(raw):
    return raw.decode("latin-1")


def _raw(text):
    if not isinstance(text, str):
        raise InternalError("gitfacts.json: a byte string is not text")
    return text.encode("latin-1")


def to_document(facts):
    return {
        "version": VERSION, "base": facts.base, "head": facts.head, "merge_base": facts.merge_base,
        "changed": [{"old_mode": c.old_mode, "new_mode": c.new_mode, "status": c.status, "path": _text(c.path),
                     "old_blob": c.old_blob, "new_blob": c.new_blob,
                     "added": [[number, _text(line)] for number, line in c.added], "patch_error": c.patch_error}
                    for c in facts.changed],
        "tree": [{"mode": e.mode, "kind": e.kind, "blob": e.blob, "path": _text(e.path)} for e in facts.tree],
        "frozen": facts.frozen,
    }


def from_document(document, blobs):
    if not isinstance(document, dict) or set(document) != _TOP_KEYS or document["version"] != VERSION:
        raise InternalError("gitfacts.json: not a version %d document" % VERSION)
    try:
        changed = tuple(Change(c["old_mode"], c["new_mode"], c["status"], _raw(c["path"]), c["old_blob"],
                               c["new_blob"], tuple((n, _raw(line)) for n, line in c["added"]), c["patch_error"])
                        for c in document["changed"])
        tree = tuple(Entry(e["mode"], e["kind"], e["blob"], _raw(e["path"])) for e in document["tree"])
    except (KeyError, TypeError, ValueError) as exc:
        raise InternalError("gitfacts.json: malformed entry: %s" % exc) from exc
    return GitFacts(document["base"], document["head"], document["merge_base"], changed, tree, document["frozen"],
                    blobs)


def write(directory, facts):
    """Write `facts` (with its blobs in memory) as a gitfacts directory; `directory` must not hold one yet. Its files
    are left read-only: nothing in a grade writes them again (prepare_work clears them before the next). The directories
    stay writable, so a plain `rm -rf` of a work directory still works."""
    blob_dir = os.path.join(directory, BLOBS)
    os.makedirs(blob_dir)
    for blob_id in sorted(facts.blobs):
        if not _BLOB_ID.fullmatch(blob_id):
            raise InternalError("gitfacts: odd blob id %r" % blob_id)
        with open(os.path.join(blob_dir, blob_id), "xb") as handle:
            handle.write(facts.blobs[blob_id])
    jsonio.write_atomic(os.path.join(directory, FILE_NAME), jsonio.canonical_dumps(to_document(facts)))
    for name in os.listdir(blob_dir):
        os.chmod(os.path.join(blob_dir, name), 0o444)
    os.chmod(os.path.join(directory, FILE_NAME), 0o444)


def load(directory):
    """The GitFacts of a gitfacts directory; its blobs are read when asked for."""
    document = jsonio.strict_loads(jsonio.read_bytes(os.path.join(directory, FILE_NAME)))
    return from_document(document, BlobDirectory(os.path.join(directory, BLOBS)))
