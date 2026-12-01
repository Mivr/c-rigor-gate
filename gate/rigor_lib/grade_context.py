"""State shared by the steps of `rigor grade`, and the checks done before any step runs."""

import os
import select
import shutil
import subprocess
import time
from dataclasses import dataclass, field

from rigor_lib import cells, grade_tree, jsonio
from rigor_lib.errors import InternalError

# gate/rigor_lib/grade_context.py -> the gate repository root
GATE_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
ORDER_FILE = os.path.join(GATE_ROOT, "gate", "order.txt")
MODES = ("release", "san")
SEALED_PATH = "/usr/local/bin:/usr/bin:/bin"
# P002: the witness tree (assembled with the witness bundle overlaid) and its work subdirectory.
WITNESS_TREE = "tree-witness"
WITNESS_WORK = "witness"
# #358: what `clone` reads from git once, for every later gate (gitfacts_data, approvals.load_resolved).
GITFACTS_DIR = "gitfacts"
APPROVALS_RESOLVED = "approvals.resolved.json"
# #359: the manifest and plan files of every judge (grade_judge).
JUDGES_DIR = "judges"
# #359: the `perf.jsonl` of every perf target, copied out of buck-out for the judge (perf_gate)
PERF_RECORDS_DIR = "perf-records"


@dataclass
class Grading:
    args: object          # parsed command line (paths already absolute)
    product: object       # ProductConfig
    gate_sha: str
    work: str
    src: str              # clone of the product repository
    tree: str             # the grading tree Buck2 builds in
    results: str          # one <gate id>.json per gate
    test_results: str     # per mode: a directory of *.jsonl
    base: str = ""
    head: str = ""
    # mode -> directory of results files; set by the build step only for a clean build
    built: dict = field(default_factory=dict)
    # gate id -> "PASS" | "FAIL" for the gates that have finished
    status: dict = field(default_factory=dict)
    # relative paths of the product files copied into the tree (set by the assemble step)
    product_paths: list = field(default_factory=list)
    # the facts build, done once for both fact gates (set by grade_checks)
    facts: object = None
    # T021: hashes of the snapshotted input files (verdict_inputs.snapshot_inputs), the bytes of the
    # order file the verdict is built from, and whether the gate checkout was clean.
    inputs: dict = field(default_factory=dict)
    order_bytes: bytes = b""
    gate_clean: bool = False
    # T037: the witness bundle loaded from its snapshot in <work>/inputs/witness (witness_bundle.Bundle),
    # or None without --witness.
    witness: object = None
    # B13: the perf bundle loaded from its snapshot in <work>/inputs/perf (perf_bundle.Bundle), or None.
    perf: object = None
    # `--only`: the ids of the gates this grade runs, or None for every gate
    selected: object = None
    # #34: the path of the applicability table (set by grade_applicability), or None before that step ran
    applicability: object = None
    # #34: labels of the modules with product sources, whose structure facts `structure` builds (set by grade_structure)
    structure_modules: object = None
    # #361: the name of the product's cell in every tree of this grading (`cells`, `grade_tree.generated_buckconfig`)
    product_cell: str = cells.DEFAULT

    @property
    def gitfacts(self):
        """The git facts directory `clone` writes (gitfacts_data)."""
        return os.path.join(self.work, GITFACTS_DIR)

    @property
    def approvals_resolved(self):
        """The approvals `clone` verified once for the head (approvals.load_resolved)."""
        return os.path.join(self.work, APPROVALS_RESOLVED)


def gate_checkout_sha():
    """Commit of the gate checkout this code runs from; refuse if tracked files differ from it."""
    return gate_checkout_state(False)[0]


def gate_checkout_state(allow_dirty, root=None):
    """(commit, clean) of the gate checkout this code runs from.

    Tracked files that differ from the commit are an error unless `allow_dirty`; then `clean` is
    False, which goes into the verdict and makes it unverifiable as a PASS.
    """
    root = GATE_ROOT if root is None else root
    clean = grade_tree.checkout_is_clean(root)
    if not clean and not allow_dirty:
        raise InternalError("the gate checkout has uncommitted changes to tracked files "
                            "(--allow-dirty-gate grades anyway, but the verdict can never verify)")
    return grade_tree.checkout_head(root), clean


def _make_writable(function, path, _info):
    os.chmod(os.path.dirname(path), 0o755)
    os.chmod(path, 0o755)
    function(path)


def remove_tree(path):
    shutil.rmtree(path, onerror=_make_writable)


def sealed_env(work):
    """The only environment any subprocess of a grading gets.

    Buck2 reads `$HOME/.buckconfig.local` and `$HOME/.buckconfig.d/*` (found by experiment;
    `~/.buckconfig` and XDG paths are not read), and honours BUCK*/LD_*/proxy variables, so HOME is an
    empty directory inside the work dir and nothing else is inherited.
    """
    home = os.path.join(work, "home")
    tmp = os.path.join(work, "tmp")
    os.makedirs(home, exist_ok=True)
    os.makedirs(tmp, exist_ok=True)
    return {"HOME": home, "PATH": SEALED_PATH, "LANG": "C.UTF-8", "TMPDIR": tmp}


def seal_process_environment(work):
    """Replace this process's environment (in-process git and ssh-keygen calls inherit it)."""
    env = sealed_env(work)
    os.environ.clear()
    os.environ.update(env)


# #357: tree -> the identity (daemon_identity) of the daemon that verified the cached toolchain trees
# (toolchain_verify.prepare). A tree keeps one daemon for the whole grade, so it is verified once. A daemon Buck2
# started anew by itself (out of memory, a crash, a `buck2 kill` from outside) has another identity and is primed
# again; `kill_daemon` forgets the tree.
_VERIFIED = {}


# #361: tree -> the name of the product's cell in it, recorded when the tree is assembled (`grade_steps.assemble_tree`
# writes the tree's `.buckconfig` with it). Every Buck2 command of a tree translates labels with it (`grade_build`).
_CELLS = {}


def set_tree_cell(tree, cell):
    _CELLS[os.path.realpath(tree)] = cells.checked(cell)


def tree_cell(tree):
    """The product cell of an assembled tree; an internal error for a tree this process did not assemble."""
    cell = _CELLS.get(os.path.realpath(tree))
    if cell is None:
        raise InternalError("no product cell is known for the tree %s" % tree)
    return cell


# #362: tree -> {product path: (sha256, inode, ctime in ns)} of the files `assemble` wrote into the product's directory
# (`record_product_files`). A grade writes nothing there afterwards (`require_unwritten`).
_PRODUCT_FILES = {}


def _stamp(path):
    """(inode, ctime in ns) of a file: any write, chmod or replacement after `assemble` changes one of them."""
    info = os.lstat(path)
    return info.st_ino, info.st_ctime_ns


def record_product_files(tree, manifest):
    """Remember the product files of an assembled tree: `manifest` is {product path: sha256}, as `assemble` wrote them."""
    product = product_dir(tree)
    _PRODUCT_FILES[os.path.realpath(tree)] = {
        path: (sha256, _stamp(os.path.join(product, path))) for path, sha256 in manifest.items()}


def product_files(tree):
    """{product path: sha256} of what `assemble` wrote into the product's directory of `tree`; None for a tree this
    process did not assemble."""
    recorded = _PRODUCT_FILES.get(os.path.realpath(tree))
    return None if recorded is None else {path: sha256 for path, (sha256, _) in recorded.items()}


def product_writes(tree):
    """The paths of the product's directory of `tree` that differ from what `assemble` wrote, sorted: a product file
    whose bytes, inode or ctime changed or that is gone, and anything there that `assemble` did not write. [] for a tree
    this process did not assemble."""
    recorded = _PRODUCT_FILES.get(os.path.realpath(tree))
    if recorded is None:
        return []
    product = product_dir(tree)
    directories = {"/".join(path.split("/")[:end]) for path in recorded for end in range(1, path.count("/") + 1)}
    found = set()
    for directory, subdirs, files in os.walk(product):
        for name in subdirs + files:
            relative = os.path.relpath(os.path.join(directory, name), product).replace(os.sep, "/")
            if relative not in recorded and relative not in directories:
                found.add(relative)
    for path, (sha256, stamp) in recorded.items():
        full = os.path.join(product, path)
        if not os.path.isfile(full) or os.path.islink(full) or _stamp(full) != stamp \
                or jsonio.sha256_hex(jsonio.read_bytes(full)) != sha256:
            found.add(path)
    return sorted(found)


def require_unwritten(tree):
    """Fail closed (#362) if anything was written into the product's directory of `tree` after `assemble`."""
    written = product_writes(tree)
    if written:
        raise InternalError("the grade wrote into the product's directory of %s: %s" % (tree, ", ".join(written[:20])))


def product_dir(tree):
    """Where the product's files are in an assembled tree (#402): the directory of its cell, `<tree>/<cell>`, beside the
    gate-owned scaffold at the tree's root. Every Buck2 command of the tree runs there, so `//...` is the product's cell
    (`grade_build`); every file the driver writes into the product's packages goes there."""
    return os.path.join(tree, tree_cell(tree))


def daemon_info_path(tree):
    """Where the pinned Buck2 records the daemon of `tree` under the sealed HOME (`buckd.info`: pid, endpoint, ...)."""
    root = os.path.realpath(tree)
    return os.path.join(os.path.dirname(tree), "home", ".buck", "buckd", root.lstrip(os.sep), "v2", "buckd.info")


def daemon_identity(tree):
    """(pid, daemon id) of the Buck2 daemon serving `tree` now, or None if there is none or it cannot be read.

    The pid is the one `buckd.info` records; the id is the `--daemon-id` (a fresh UUID per start) on that process's
    command line, so a reused pid is never taken for the old daemon. Two file reads, no `buck2` command."""
    try:
        document = jsonio.strict_loads(jsonio.read_bytes(daemon_info_path(tree)))
        pid = document["pid"] if isinstance(document, dict) else None
        if not isinstance(pid, int) or isinstance(pid, bool):
            return None
        with open("/proc/%d/cmdline" % pid, "rb") as handle:
            argv = handle.read().split(b"\0")
    except (OSError, ValueError, KeyError, InternalError):
        return None
    if b"--daemon-id" not in argv[:-1]:
        return None
    return pid, argv[argv.index(b"--daemon-id") + 1].decode("utf-8", "replace")


def daemon_verified(tree):
    """Whether the daemon serving `tree` now is the one that verified the toolchain trees in this process."""
    identity = daemon_identity(tree)
    return identity is not None and _VERIFIED.get(os.path.realpath(tree)) == identity


def mark_daemon_verified(tree):
    """Remember the daemon serving `tree` now as verified; one that cannot be identified is never remembered."""
    identity = daemon_identity(tree)
    if identity is not None:
        _VERIFIED[os.path.realpath(tree)] = identity


def kill_daemon(tree):
    """Stop the Buck2 daemon of a grading tree and wait until no process is left in it. Never raises: this runs on
    every exit path. Returns how many processes are still in the tree after `STOP_SECONDS`; a caller that needs the
    tree empty turns a non-zero count into an internal error (`require_stopped`).

    #357: a tree keeps one daemon from its first `buck2` command to its last; no gate stops it in between. The next
    daemon of the tree must verify the toolchain trees again."""
    _VERIFIED.pop(os.path.realpath(tree), None)
    script = os.path.join(tree, "gate", "tools", "buck2")
    if not os.path.isfile(script):
        return 0
    running = tree_processes(tree)
    try:
        subprocess.run(["bash", script, "kill"], cwd=tree, stdin=subprocess.DEVNULL,
                       env=sealed_env(os.path.dirname(tree)), capture_output=True, timeout=120)
    except (OSError, subprocess.SubprocessError):
        pass
    return wait_for_exit(running, STOP_SECONDS)


def require_stopped(tree, left):
    """Fail closed on what `kill_daemon` left: a process still in the tree after the wait is an internal error."""
    if left:
        raise InternalError("%d process(es) still running in %s %d s after `buck2 kill`" % (left, tree, STOP_SECONDS))


# `buck2 kill` can return while the daemon (or its forkserver) is still exiting. A grade must not end with a process
# in its tree (the leak checks of selftest/grade.sh and canaries/runner.py), so the stop waits for them, this long.
STOP_SECONDS = 30


def _inside(pid, root):
    try:
        cwd = os.path.realpath(os.readlink("/proc/%d/cwd" % pid))
    except OSError:
        return False
    return cwd == root or cwd.startswith(root + os.sep)


def tree_processes(tree):
    """pidfds of the processes whose working directory is inside `tree` (its Buck2 daemon and forkserver).

    canaries/runner.py `find_daemons` scans /proc the same way on purpose: it is the leak check that watches
    `rigor grade` from outside, so it shares no code with what it checks."""
    root = os.path.realpath(tree)
    found = []
    for name in os.listdir("/proc"):
        if not name.isdigit() or not _inside(int(name), root):
            continue
        try:
            handle = os.pidfd_open(int(name))
        except OSError:
            continue
        if _inside(int(name), root):   # the pidfd is for the process that was checked, not a reused pid
            found.append(handle)
        else:
            os.close(handle)
    return found


def wait_for_exit(handles, seconds):
    """Wait until every process of `handles` (pidfds) exited, at most `seconds`; close them. Returns how many are still
    running. A pidfd becomes readable when its process exits, so this waits on the kernel (`poll`, which has no
    descriptor limit, unlike `select`), never on a clock loop."""
    deadline = time.monotonic() + seconds
    poller = select.poll()
    left = set(handles)
    try:
        for handle in handles:
            poller.register(handle, select.POLLIN)
        while left:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            for handle, _ in poller.poll(remaining * 1000):
                left.discard(handle)
                poller.unregister(handle)
    finally:
        for handle in handles:
            os.close(handle)
    return len(left)


def prepare_work(work):
    """Create `work` and clear what an earlier run left in it (stopping its daemons first)."""
    os.makedirs(work, exist_ok=True)
    kill_daemon(os.path.join(work, "tree"))
    kill_daemon(os.path.join(work, WITNESS_TREE))
    for name in ("src", "tree", "results", "test-results", "facts", "mutants-reports", "mutants-perf", "fuzz",
                 "home", "tmp", "inputs", WITNESS_TREE, WITNESS_WORK, GITFACTS_DIR, JUDGES_DIR, PERF_RECORDS_DIR):
        path = os.path.join(work, name)
        if os.path.lexists(path):
            remove_tree(path)
    resolved = os.path.join(work, APPROVALS_RESOLVED)
    if os.path.lexists(resolved):
        os.unlink(resolved)
    os.makedirs(os.path.join(work, "results"))
    sealed_env(work)  # creates the empty HOME and TMPDIR
