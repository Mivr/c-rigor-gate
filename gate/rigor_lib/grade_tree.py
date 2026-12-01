"""Clone the product, and assemble the grading tree from gate files plus allowed product files.

Files are read as git blobs (`ls-tree` + `cat-file`), never from a working directory, so
`.gitattributes` (export-ignore, export-subst, filters) and symlinks cannot change what is copied.
"""

import os
import re
import subprocess
from dataclasses import dataclass

from rigor_lib import cells, gitrun, jsonio, paths
from rigor_lib.errors import InternalError

CLONE_TIMEOUT_SECONDS = 600
_FILE_MODES = {"100644": 0o644, "100755": 0o755}
# Gate files that must not enter tree/gate: it is a Buck2 cell, not the project root.
_GATE_SKIPPED = (".buckconfig", ".buckroot")
# Sections copied verbatim from the gate's own .buckconfig, so RE settings stay in one place.
_COPIED_SECTIONS = ("buck2_re_client", "http")
# #363: the RE worker image the gate pins in its own .buckconfig (`[rbe] worker_image_digest`). toolchains/BUCK sends it
# as the platform property `sb.worker_image`, so it is part of every action key, and the farm runs an action only on a
# worker that advertises that image. Nothing else of `[rbe]` is copied (`cache_only` never reaches a grade).
_WORKER_IMAGE = re.compile(r"sha256:[0-9a-f]{64}")
_WORKER_IMAGE_KEY = "worker_image_digest"
# #407: every configuration key the gate's rules read, set here whether or not the gate pins it, so a `.buckconfig.d/`
# file (Buck2 reads a cell's; the layout keeps the product's out) cannot supply one: this file wins over the root's.
# `toolchains//:platforms` runs every action locally when `rbe.cache_only` is true. `rules/sim.bzl` reads the `rigor`
# keys with `read_root_config`, so these lines of the scaffold root cell hold for the product's cell in its own
# directory too (#402), and nothing in that cell can supply them; a grade sets them with `-c` when it needs them (the
# command line wins). `grade_root` (#362, rules/grade_packages.bzl) names the scaffold directory of the gate's generated
# packages: a product target is visible to its own cell's, and the gate macros read a generated package's labels.
_RBE = "[rbe]\n  cache_only = false\n  %s = %s\n\n"
_RIGOR = "[rigor]\n  sim_salt =\n  sim_soak_days = 0\n  grade_root = %s\n\n" % cells.grade_root()

# The tree's root is the gate-owned scaffold cell (`cells.SCAFFOLD`, #402); the product is the cell `{cell}` in the
# directory of the same name, named by the gate (#361, `cells`).
_BUCKCONFIG_HEAD = """\
[cells]
  {scaffold} = .
  {cell} = {cell}
  gate = gate
  toolchains = gate/toolchains
  prelude = prelude
  none = none

[cell_aliases]
  config = prelude
  ovr_config = prelude
  fbcode = none
  fbsource = none
  fbcode_macros = none
  buck = none

[external_cells]
  prelude = bundled

[project]
  ignore = .git, buck-out, cache

[build]
  execution_platforms = toolchains//:platforms

"""
_BUCKCONFIG_TAIL = """\
[parser]
  target_platform_detector_spec = target:{cell}//...->toolchains//:linux_release
"""


@dataclass(frozen=True)
class TreeEntry:
    mode: str
    kind: str
    blob: str
    path: bytes


def clone(source, dest):
    """`git clone --no-local --no-hardlinks` into `dest` with the hardened git environment."""
    if not os.path.isdir(source):
        raise InternalError("product repo is not a local directory: %s" % source)
    command = ["git", "--literal-pathspecs", "-c", "core.fsmonitor=false",
               "-c", "core.hooksPath=" + os.devnull, "-c", "protocol.allow=never",
               "-c", "protocol.file.allow=always", "clone", "--no-local", "--no-hardlinks",
               "--no-checkout", "--quiet", "--", source, dest]
    try:
        done = subprocess.run(command, env=gitrun.git_environment(), capture_output=True,
                              timeout=CLONE_TIMEOUT_SECONDS, stdin=subprocess.DEVNULL)
    except (OSError, subprocess.SubprocessError) as exc:
        raise InternalError("cannot run git clone: %s" % exc) from exc
    if done.returncode != 0:
        raise InternalError("git clone failed: %s" % done.stderr.decode("utf-8", "replace").strip())


def checkout_is_clean(root):
    """True if no tracked file of the checkout at `root` (the gate's own) differs from its HEAD."""
    return gitrun.run_git(root, ["status", "--porcelain=v1", "-z", "--untracked-files=no",
                                 "--ignore-submodules=none"]) == b""


def checkout_head(root):
    return gitrun.run_git(root, ["rev-parse", "--verify", "HEAD"]).decode("ascii").strip()


def checkout_detached(repo, head_sha):
    gitrun.run_git(repo, ["checkout", "--quiet", "--detach", "--force", head_sha])


def list_tree(repo, sha):
    """Every entry of the commit's tree (files, symlinks, gitlinks)."""
    raw = gitrun.run_git(repo, ["ls-tree", "-r", "-z", "--full-tree", sha])
    entries = []
    for item in raw.split(b"\0"):
        if item == b"":
            continue
        meta, separator, path = item.partition(b"\t")
        fields = meta.split(b" ")
        if separator == b"" or len(fields) != 3:
            raise InternalError("odd ls-tree entry")
        entries.append(TreeEntry(fields[0].decode("ascii"), fields[1].decode("ascii"),
                                 fields[2].decode("ascii"), path))
    return entries


def read_blob(repo, entry):
    return read_blobs(repo, [entry])[0]


def read_blobs(repo, entries):
    request = b"".join(entry.blob.encode("ascii") + b"\n" for entry in entries)
    command = gitrun.git_command(repo, ["cat-file", "--batch"])
    try:
        done = subprocess.run(command, env=gitrun.git_environment(), input=request, capture_output=True,
                              timeout=gitrun.GIT_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError) as exc:
        raise InternalError("cannot run git cat-file: %s" % exc) from exc
    if done.returncode != 0:
        raise InternalError("git cat-file --batch failed (%d): %s" % (
            done.returncode, done.stderr.decode("utf-8", "replace").strip()))
    return _split_batch(done.stdout, [entry.blob for entry in entries])


def _split_batch(raw, blobs):
    contents = []
    at = 0
    for blob in blobs:
        start, size = _batch_header(raw, at, blob)
        end = start + size
        if raw[end:end + 1] != b"\n":
            raise InternalError("git cat-file --batch cut blob %s short" % blob)
        contents.append(raw[start:end])
        at = end + 1
    if at != len(raw):
        raise InternalError("git cat-file --batch returned more than was asked")
    return contents


def _batch_header(raw, at, blob):
    end = raw.find(b"\n", at)
    fields = raw[at:end].split(b" ") if end >= 0 else []
    if len(fields) != 3 or fields[0] != blob.encode("ascii") or fields[1] != b"blob" or not fields[2].isdigit():
        raise InternalError("git cat-file has no blob %s" % blob)
    return end + 1, int(fields[2])


def write_file(root, rel_path, data, mode):
    """Create `root/rel_path` (it must not exist) and return the sha256 of its content."""
    reason = paths.unsafe_path_reason(rel_path)
    if reason is not None:
        raise InternalError("refusing to write %r: %s" % (rel_path, reason))
    target = os.path.join(root, rel_path)
    os.makedirs(os.path.dirname(target), exist_ok=True)
    with open(target, "xb") as handle:
        handle.write(data)
    os.chmod(target, mode)
    return jsonio.sha256_hex(data)


def write_symlink(root, rel_path, target):
    path = os.path.join(root, rel_path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    os.symlink(target, path)
    return jsonio.sha256_hex(target)


def copy_gate(repo, sha, tree):
    """Put the gate commit's files under tree/gate. Returns ({tree path: sha256}, .buckconfig bytes)."""
    manifest = {}
    buckconfig = None
    entries = list_tree(repo, sha)
    for entry, data in zip(entries, read_blobs(repo, entries)):
        text = paths.match_text(entry.path)
        if text == ".buckconfig":
            buckconfig = data
        if text in _GATE_SKIPPED:
            continue
        if entry.mode == "120000":  # gate-owned symlink (e.g. CLAUDE.md); never from a product
            manifest["gate/" + text] = write_symlink(os.path.join(tree, "gate"), text, data)
            continue
        if entry.mode not in _FILE_MODES:
            raise InternalError("gate commit holds an unsupported entry: %s" % text)
        manifest["gate/" + text] = write_file(os.path.join(tree, "gate"), text, data,
                                              _FILE_MODES[entry.mode])
    if buckconfig is None:
        raise InternalError("the gate commit has no .buckconfig")
    return manifest, buckconfig


def _section(text, name):
    lines = text.split("\n")
    header = "[%s]" % name
    for start, line in enumerate(lines):
        if line.strip() == header:
            end = start + 1
            while end < len(lines) and not lines[end].lstrip().startswith("["):
                end += 1
            return "\n".join(lines[start:end]).rstrip("\n") + "\n\n"
    raise InternalError("gate .buckconfig has no [%s] section" % name)


def worker_image(buckconfig):
    """The `[rbe] worker_image_digest` of a .buckconfig (bytes), `sha256:<64 hex>`; None if it is absent, set twice or
    anything else (#363)."""
    found, section = [], None
    for line in buckconfig.decode("utf-8").split("\n"):
        stripped = line.strip()
        if stripped.startswith("["):
            section = stripped
        elif section == "[rbe]" and stripped.partition("=")[0].strip() == _WORKER_IMAGE_KEY:
            found.append(stripped.partition("=")[2].strip())
    return found[0] if len(found) == 1 and _WORKER_IMAGE.fullmatch(found[0]) else None


def generated_buckconfig(gate_buckconfig, cell):
    """The only Buck2 configuration of a grading tree: the scaffold root cell, the product as the cell `cell` in the
    directory `cell/` (#361, #402), and the gate's pinned worker image (#363), or an empty pin. Nothing of the
    product's goes in."""
    text = gate_buckconfig.decode("utf-8")
    copied = "".join(_section(text, name) for name in _COPIED_SECTIONS)
    copied += _RBE % (_WORKER_IMAGE_KEY, worker_image(gate_buckconfig) or "") + _RIGOR
    cell = cells.checked(cell)
    return (_BUCKCONFIG_HEAD.format(scaffold=cells.SCAFFOLD, cell=cell) + copied
            + _BUCKCONFIG_TAIL.format(cell=cell)).encode("utf-8")
