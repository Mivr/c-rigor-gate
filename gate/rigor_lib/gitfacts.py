"""`rigor gitfacts`: the one reader of the product's git history in a grade (#358).

docs/grade.md, "Git facts and resolved approvals".

`clone` resolves the base and the head, and this module reads, from the hardened clone, everything a later gate learns
from history: the merge base, the changed paths (modes, blob ids, the added lines of each), the head's tree listing,
the blobs a gate reads (the files `assemble` copies and the head side of every changed path), and, for a product with
frozen interfaces, the merge base's files the `decoupling` gate compares the head with. gitfacts_data writes them.

The number of git processes does not grow with the change: `merge-base`, `diff --raw`, ONE `diff -U0` for every path
(cut at its `diff --git` lines, each of which must be the line git prints for the next path, else exit 2), `ls-tree`
of the head, one `cat-file --batch`, and with frozen interfaces `ls-tree` of the merge base and a second
`cat-file --batch` for their headers. Each path keeps the added lines its own `git diff -- <path>` gave before: that
patch also holds the paths below it (a literal pathspec matches a directory), so they are joined the same way.
"""

import bisect
import posixpath

from rigor_lib import buckfiles, decoupling_config, decoupling_iface, decoupling_model, diffparse, gitfacts_data
from rigor_lib import gitrun, grade_tree, product_layout
from rigor_lib.errors import InternalError
from rigor_lib.runner import EXIT_PASS

_ESCAPES = {0x07: b"a", 0x08: b"b", 0x09: b"t", 0x0a: b"n", 0x0b: b"v", 0x0c: b"f", 0x0d: b"r", 0x22: b'"',
            0x5c: b"\\"}


def commit(repo, rev):
    """The full commit id of `rev` in `repo`."""
    return gitrun.resolve_commit(repo, rev)


def quoted(raw):
    """`raw` as a `diff --git` line spells it with core.quotePath=true: bare, or C-quoted when a byte needs it."""
    if not any(byte < 0x20 or byte >= 0x7f or byte in _ESCAPES for byte in raw):
        return raw
    out = bytearray(b'"')
    for byte in raw:
        if byte in _ESCAPES:
            out += b"\\" + _ESCAPES[byte]
        elif byte < 0x20 or byte >= 0x7f:
            out += b"\\%03o" % byte
        else:
            out.append(byte)
    return bytes(out + b'"')


def header(path):
    return b"diff --git " + quoted(b"a/" + path) + b" " + quoted(b"b/" + path)


def sections(patch):
    """The lines of each file section of a patch (each starts with its `diff --git` line), in order."""
    lines = patch.split(b"\n")
    if lines[-1] == b"":
        lines.pop()
    found = []
    for line in lines:
        if line.startswith(b"diff --git "):
            found.append([line])
        elif not found:
            raise InternalError("git diff printed text before its first diff --git line")
        else:
            found[-1].append(line)
    return found


def owned_sections(raw, patch):
    """[[section lines]] per entry of `raw` (git's order): the next sections whose `diff --git` line is the entry's.
    A type change prints two. A section that belongs to no entry, or an entry without one, is exit 2."""
    found = sections(patch)
    owned, at = [], 0
    for entry in raw:
        expected, mine = header(entry.path), []
        while at < len(found) and found[at][0] == expected:
            mine.append(found[at])
            at += 1
        if not mine:
            raise InternalError("git diff has no section for %r" % entry.path)
        owned.append(mine)
    if at != len(found):
        raise InternalError("git diff printed a section for no changed path")
    return owned


def _below(raw):
    """For each entry (git's order), the indexes a literal pathspec of its path matches: itself and every entry under it."""
    order = sorted(range(len(raw)), key=lambda i: raw[i].path)
    keys = [raw[i].path for i in order]
    found = []
    for entry in raw:
        prefix = entry.path + b"/"
        start = end = bisect.bisect_left(keys, prefix)
        while end < len(keys) and keys[end].startswith(prefix):
            end += 1
        found.append(sorted(order[start:end]))
    return found


def path_patches(raw, patch):
    """{index: (added lines, error)} for every entry of `raw` that is not a deletion, as `git diff -- <path>` gave them."""
    owned = owned_sections(raw, patch)
    below = _below(raw)
    found = {}
    for index, entry in enumerate(raw):
        if entry.status == "D":
            continue
        text = b"\n".join(line for i in sorted([index] + below[index]) for section in owned[i] for line in section)
        try:
            found[index] = (tuple(diffparse.added_lines(text)), None)
        except InternalError as exc:
            found[index] = ((), str(exc))
    return found


def _changes(repo, merge, head):
    raw = gitrun.raw_changes(repo, merge, head)
    patches = path_patches(raw, gitrun.full_patch(repo, merge, head))
    changed = []
    for index, entry in enumerate(raw):
        added, error = patches.get(index, ((), None))
        changed.append(gitfacts_data.Change(entry.old_mode, entry.new_mode, entry.status, entry.path, entry.old_blob,
                                            entry.new_blob, added, error))
    return tuple(sorted(changed, key=lambda change: change.path))


def _read_blobs(repo, ids):
    wanted = sorted(set(ids))
    if not wanted:
        return {}
    holders = [gitfacts_data.Entry("100644", "blob", blob_id, b"") for blob_id in wanted]
    return dict(zip(wanted, grade_tree.read_blobs(repo, holders)))


def _head_side_blobs(changed):
    """The head blobs of the changed paths `suppressions` may read whole (a line above a secret)."""
    return [c.new_blob for c in changed if c.status != "D" and c.new_mode != gitfacts_data.GITLINK_MODE]


def _frozen_headers(model, config):
    """Every header the frozen-interface comparison can read: the headers of each frozen module."""
    found = set()
    for label in decoupling_iface.frozen_modules(model, config):
        target = model.targets[label]
        found.update(path for path in target.headers + target.public_headers if path in model.paths)
    return found


def _frozen(repo, listing, blobs, config):
    """The merge-base files of the frozen-interface comparison, or {"error": ...} when its model cannot be built
    (the `decoupling` gate raises it where it used to). `blobs` already holds the BUCK files and gains the headers."""
    builds = {path for path in listing if posixpath.basename(path) == buckfiles.BUILD_FILE}

    def read(path):
        if path not in builds:
            raise InternalError("gitfacts: the merge-base model read %s before it was fetched" % path)
        return blobs[listing[path].blob]
    try:
        model = decoupling_model.load(listing, read)
        headers = _frozen_headers(model, config) - builds
    except InternalError as exc:
        return {"error": str(exc)}
    blobs.update(_read_blobs(repo, [listing[path].blob for path in headers]))
    return {"paths": sorted(listing), "files": {path: listing[path].blob for path in sorted(builds | headers)}}


def read(repo, base, head, product=None, frozen=None):
    """GitFacts of `merge-base(base, head)..head` (full commit ids). `product` (a ProductConfig) adds the blobs of every
    file its layout copies; `frozen` (a decoupling Config with something to freeze) adds the merge-base model."""
    merge = gitrun.merge_base(repo, base, head)
    changed = _changes(repo, merge, head)
    tree = tuple(gitfacts_data.Entry(e.mode, e.kind, e.blob, e.path) for e in grade_tree.list_tree(repo, head))
    wanted = _head_side_blobs(changed)
    if product is not None:
        wanted += [entry.blob for entry in gitfacts_data.copied(product, tree)]
    listing = {}
    if frozen is not None:
        listing = {e.path.decode("utf-8"): e for e in gitfacts_data.copied(product, grade_tree.list_tree(repo, merge))}
        wanted += [e.blob for path, e in listing.items() if posixpath.basename(path) == buckfiles.BUILD_FILE]
    blobs = _read_blobs(repo, wanted)
    model = _frozen(repo, listing, blobs, frozen) if frozen is not None else None
    return gitfacts_data.GitFacts(base, head, merge, changed, tree, model, blobs)


def read_range(repo, base_rev, head_rev, product=None, frozen=None):
    """`read` for two revisions, resolved as the gates' own command lines always did: the head, then the base."""
    head = commit(repo, head_rev)
    return read(repo, commit(repo, base_rev), head, product, frozen)


def frozen_config(config):
    """`config` when it declares an interface to freeze (contracts or frozen modules), else None."""
    return config if config is not None and (config.contract or config.frozen) else None


def run(args):
    product = product_layout.load_product(args.product) if args.product else None
    config = decoupling_config.load_for_product(args.product) if args.product else None
    facts = read_range(args.repo, args.base, args.head, product, frozen_config(config))
    gitfacts_data.write(args.dir, facts)
    print("gitfacts: %d changed paths, %d blobs in %s" % (len(facts.changed), len(facts.blobs), args.dir))
    return EXIT_PASS


def add_parser(subparsers):
    parser = subparsers.add_parser("gitfacts", allow_abbrev=False,
                                   help="read what a grade learns from git history into a directory (docs/grade.md)")
    parser.add_argument("--repo", required=True)
    parser.add_argument("--base", required=True)
    parser.add_argument("--head", required=True)
    parser.add_argument("--product", help="products/<name>/product.toml: also the files its layout copies, and the "
                                          "merge-base model of its frozen interfaces (decoupling.toml next to it)")
    parser.add_argument("--dir", required=True, help="directory to create (must not exist)")
    parser.set_defaults(handler=run, gate_id=None)
