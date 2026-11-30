"""Shrink-only baselines (#35): the violations a check found when it landed, which a product is still allowed.

One gate-owned file per check and product, `products/<p>/baselines/<check>.toml` beside `product.toml`, where `<check>`
is the gate id of `gate/order.txt`. It lists, per rule of the check, the violations by path and symbol (never by line,
so an unrelated edit does not churn it):

    [function-length]
    "//util:util" = ["util_long"]

`CHECKS` says which rules of which check can be baselined and which two fields of their findings are the path and the
symbol. A file for another check, or a rule or field that is not there, is exit 2 (InternalError).

`rigor grade` copies the files before any gate runs (`snapshot`) and reads only the copies; every gate result passes
through `apply` (one function, in `grade.run_gates`), so no gate reads a baseline by itself. For a check with a file:
  * an error finding whose key the file lists becomes the info finding `baselined` (the verdict shows the gate as
    BASELINED, not PASS);
  * an error finding whose key it does not list stays an error: nothing new gets in. Nor does a second finding with
    a listed key (two static functions of one name in one module): an entry tolerates one violation;
  * a listed key that the gate did not find is the error `stale-baseline`: the fix lands with a file that drops it;
  * a listed key that was not in EVERY committed version of the file since it was created is the error
    `baseline-grew`, unless a `ratchet` approval (which needs a human countersignature, #270) covers exactly
    `<product>:baselines/<check>.toml:<rule> <path> <symbol>`. The history is read from git, from the repository
    that tracks the product directory (the gate's), at its HEAD: the file the seeding command wrote is the first
    version, and an entry once removed never comes back without a signed approval. A file git does not track has
    no history, so every entry of it is growth; a shallow clone is exit 2.
docs/baselines.md.
"""

import json
import os
import re
import tomllib

from rigor_lib import approvals, gitrun, jsonio
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_ERROR, SEVERITY_INFO, GateResult, finding

DIR_NAME = "baselines"
SUFFIX = ".toml"
HISTORY_SUFFIX = ".history.json"
BASELINED = "baselined"
STALE = "stale-baseline"
GREW = "baseline-grew"
APPROVAL_KIND = approvals.KIND_RATCHET   # a baseline is a ratchet that may only shrink; the kind needs a human
_FUNCTION = ("module", "function")
_FILE = ("module", "file")
# check (gate id) -> rule -> (path field, symbol field) of its findings. Only these rules can be baselined.
CHECKS = {
    "structure": {"function-length": _FUNCTION, "statement-count": _FUNCTION, "parameter-count": _FUNCTION,
                  "nesting-depth": _FUNCTION, "cyclomatic-complexity": _FUNCTION, "file-length": _FILE,
                  "line-length": _FILE},
}
_BARE = re.compile(r"[A-Za-z0-9_-]+")      # a TOML bare key
_PART = re.compile(r"[^\s\x00-\x1f\x7f]+")   # a path or a symbol: no whitespace, so a key's text is unambiguous
HEADER = ("# The violations of check `%s` this product is still allowed (docs/baselines.md).\n"
          "# Written once by `rigor baseline seed` when the check landed. Entries are only ever removed; an entry\n"
          "# that was not in every earlier version of this file needs a human-signed `ratchet` approval.\n")


def key_text(key):
    """`<rule> <path> <symbol>`: the text of a key in findings and in approval scopes."""
    return " ".join(key)


def approval_scope(product, check, key):
    return "%s:%s/%s%s:%s" % (product, DIR_NAME, check, SUFFIX, key_text(key))


def _rules(check):
    rules = CHECKS.get(check)
    if rules is None:
        raise InternalError("baselines: %r is not a check that can be baselined (%s)" % (check, ", ".join(sorted(CHECKS))))
    return rules


def parse(check, text, where="baseline"):
    """-> frozenset of (rule, path, symbol) keys. Any defect is an InternalError."""
    rules = _rules(check)
    try:
        document = tomllib.loads(text)
    except ValueError as exc:
        raise InternalError("%s is not valid TOML: %s" % (where, exc)) from exc
    keys = set()
    for rule, table in document.items():
        if rule not in rules:
            raise InternalError("%s: rule %r of check %s cannot be baselined" % (where, rule, check))
        if not isinstance(table, dict):
            raise InternalError("%s: [%s] must be a table of path = [symbols]" % (where, rule))
        for path, symbols in table.items():
            if not _PART.fullmatch(path):
                raise InternalError("%s: [%s] has a bad path %r" % (where, rule, path))
            if not isinstance(symbols, list) or not symbols or \
                    not all(isinstance(s, str) and _PART.fullmatch(s) for s in symbols):
                raise InternalError("%s: [%s] %r must be a non-empty list of symbols" % (where, rule, path))
            if symbols != sorted(set(symbols)):
                raise InternalError("%s: [%s] %r must be sorted and without duplicates" % (where, rule, path))
            keys.update((rule, path, symbol) for symbol in symbols)
    return frozenset(keys)


def _decode(data, where):
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise InternalError("%s: not UTF-8" % where) from exc


def render(check, keys):
    """The file that tolerates exactly `keys`; `parse(check, render(check, keys)) == keys`, the same bytes every time."""
    rules = _rules(check)
    by_rule = {}
    for rule, path, symbol in keys:
        if rule not in rules or not _PART.fullmatch(path) or not _PART.fullmatch(symbol):
            raise InternalError("baselines: %r cannot be baselined in check %s" % (key_text((rule, path, symbol)), check))
        by_rule.setdefault(rule, {}).setdefault(path, set()).add(symbol)
    out = [HEADER % check]
    for rule in sorted(by_rule):
        lines = ["[%s]\n" % (rule if _BARE.fullmatch(rule) else json.dumps(rule))]
        for path in sorted(by_rule[rule]):
            lines.append("%s = [%s]\n" % (json.dumps(path), ", ".join(json.dumps(s) for s in sorted(by_rule[rule][path]))))
        out.append("".join(lines))
    return "\n".join(out)


def finding_key(check, item):
    """The key of an error finding of `check`, or None when its rule cannot be baselined or a field is unusable."""
    fields = CHECKS.get(check, {}).get(item.get("rule"))
    if fields is None or item.get("severity") != SEVERITY_ERROR:
        return None
    path, symbol = item.get(fields[0]), item.get(fields[1])
    if not (isinstance(path, str) and _PART.fullmatch(path) and isinstance(symbol, str) and _PART.fullmatch(symbol)):
        return None
    return item["rule"], path, symbol


# ---------------------------------------------------------------- history (git)

def history(product_dir, name):
    """(commits, kept) of `baselines/<name>` beside product.toml: the commits of the repository holding `product_dir`
    that changed it (from HEAD, every branch merged in), and the keys present in every version they left. No commit
    (git does not track the file, or the directory is in no repository) means nothing is kept."""
    check = name[:-len(SUFFIX)]
    if not gitrun.inside_work_tree(product_dir) or \
            not gitrun.git_yes_no(product_dir, ["rev-parse", "--verify", "--quiet", "HEAD^{commit}"]):
        return [], frozenset()
    if gitrun.run_git(product_dir, ["rev-parse", "--is-shallow-repository"]).strip() != b"false":
        raise InternalError("baselines: the repository holding %s is a shallow clone, so the history of %s is unknown"
                            % (product_dir, name))
    rel = DIR_NAME + "/" + name
    commits = gitrun.run_git(product_dir, ["log", "--format=%H", "--full-history", "--", rel]).decode("ascii").split()
    kept = None
    for commit in commits:
        data = gitrun.blob_at(product_dir, commit, "./" + rel)
        keys = frozenset() if data is None else parse(check, _decode(data, rel), "%s at %s" % (rel, commit[:12]))
        kept = keys if kept is None else kept & keys
    return commits, kept if kept is not None else frozenset()


# ---------------------------------------------------------------- snapshot and load (rigor grade)

def _regular(path):
    if os.path.islink(path) or not os.path.isfile(path):
        raise InternalError("baselines: %s is not a regular file" % path)
    return jsonio.read_bytes(path)


def snapshot(product_dir, destination):
    """Copy every `baselines/<check>.toml` beside product.toml to `destination` with its history
    (`<check>.history.json`); return the sha256 that binds them, or None when the product has no `baselines/`.
    Anything else in the directory, or a file that does not parse, is an InternalError (exit 2 before `clone`)."""
    source = os.path.join(product_dir, DIR_NAME)
    if not os.path.lexists(source):
        return None
    if os.path.islink(source) or not os.path.isdir(source):
        raise InternalError("baselines: %s is not a directory" % source)
    os.makedirs(destination)
    bound = []
    for name in sorted(os.listdir(source)):
        if not name.endswith(SUFFIX):
            raise InternalError("baselines: %s/%s is not a <check>.toml file" % (source, name))
        check = name[:-len(SUFFIX)]
        data = _regular(os.path.join(source, name))
        current = parse(check, _decode(data, name), os.path.join(source, name))
        commits, kept = history(product_dir, name)
        record = jsonio.canonical_dumps({"check": check, "commits": commits,
                                         "kept": sorted(key_text(k) for k in kept)})
        for target, content in ((name, data), (check + HISTORY_SUFFIX, record)):
            with open(os.path.join(destination, target), "xb") as handle:
                handle.write(content)
        bound.append([name, jsonio.sha256_hex(data), jsonio.sha256_hex(record), len(current)])
    return jsonio.sha256_hex(jsonio.canonical_dumps(bound))


def load(directory, check):
    """(listed, kept) keys of `check` from the snapshot `directory`, or None when the product has no file for it."""
    path = os.path.join(directory, check + SUFFIX)
    if not os.path.isfile(path):
        return None
    listed = parse(check, _decode(_regular(path), path), path)
    try:
        record = jsonio.strict_loads(_regular(os.path.join(directory, check + HISTORY_SUFFIX)))
        kept = frozenset(tuple(text.split(" ")) for text in record["kept"])
    except (ValueError, KeyError, TypeError) as exc:
        raise InternalError("baselines: the history of %s is unreadable: %s" % (check, exc)) from exc
    return listed, kept


# ---------------------------------------------------------------- the judgement

def judge(check, findings, listed, kept, covering):
    """-> (findings, counts, approvals used). `covering(key)` is the stem of an approval for a grown key, or None."""
    out, seen, used = [], set(), []
    for item in findings:
        key = finding_key(check, item)
        if key is None or key not in listed or key in seen:   # one entry tolerates one violation, never a second
            out.append(item)
            continue
        seen.add(key)
        fields = {name: value for name, value in item.items() if name not in ("rule", "severity", "violation", "entry")}
        out.append(finding(BASELINED, severity=SEVERITY_INFO, violation=key[0], entry=key_text(key), **fields))
    stale = sorted(listed - seen)
    out.extend(finding(STALE, check=check, entry=key_text(key)) for key in stale)
    grown = 0
    for key in sorted(listed - kept):
        grown += 1
        stem = covering(key)
        if stem is None:
            out.append(finding(GREW, check=check, entry=key_text(key)))
        else:
            used.append(stem)
    counts = {"listed": len(listed), "baselined": len(seen), "stale": len(stale), "grown": grown,
              "grown_approved": len(used)}
    return out, counts, sorted(set(used))


def _covering(g, check):
    """The approval lookup for grown keys: the snapshot's approvals against the graded head (none without them)."""
    loaded = []

    def covering(key):
        if not loaded:
            approvals_dir, head = getattr(g.args, "approvals", None), getattr(g, "head", "")
            loaded.append(approvals.load_approvals(
                approvals_dir, g.src, head, g.args.allowed_signers,
                human_signers=getattr(g.args, "human_signers", None) or approvals.DEFAULT_HUMAN_SIGNERS)
                if approvals_dir is not None and head else approvals.EMPTY)
        approval = loaded[0].covering(APPROVAL_KIND, approval_scope(g.product.name, check, key))
        return None if approval is None else approval.stem
    return covering


def apply(g, result):
    """THE baseline step of `rigor grade`: `result` judged against the product's baseline for its gate, or `result`
    itself when the product has none (or the grade has no snapshot of baselines)."""
    directory = getattr(g.args, "baselines", None)
    if result is None or directory is None:
        return result
    loaded = load(directory, result.gate)
    if loaded is None:
        return result
    found, counts, used = judge(result.gate, result.findings, loaded[0], loaded[1], _covering(g, result.gate))
    metadata = dict(result.metadata)
    metadata["baseline"] = counts
    if used:
        metadata["approvals_used"] = sorted(set(metadata.get("approvals_used", [])) | set(used))
    return GateResult(result.gate, found, metadata)


def is_baselined(document):
    """True when a PASS gate result holds a `baselined` finding: the verdict shows it as BASELINED."""
    return any(item.get("rule") == BASELINED for item in document["findings"])


# ---------------------------------------------------------------- `rigor baseline seed`

def seed_keys(check, document):
    """The keys of a gate result: every error finding that can be baselined, and every finding already baselined."""
    if not isinstance(document, dict) or document.get("gate") != check or not isinstance(document.get("findings"), list):
        raise InternalError("baseline seed: not a result of gate %s" % check)
    keys = set()
    for item in document["findings"]:
        if not isinstance(item, dict):
            raise InternalError("baseline seed: a finding is not an object")
        if item.get("rule") == BASELINED:
            parts = tuple(str(item.get("entry", "")).split(" "))
            if len(parts) != 3:
                raise InternalError("baseline seed: a baselined finding without an entry")
            keys.add(parts)
            continue
        key = finding_key(check, item)
        if key is not None:
            keys.add(key)
    return keys


def run_seed(args):
    document = jsonio.strict_loads(jsonio.read_bytes(args.result))
    text = render(args.check, seed_keys(args.check, document))
    if args.out:
        jsonio.write_atomic(args.out, text.encode("utf-8"))
    else:
        print(text, end="")
    return 0


def add_parser(subparsers):
    parser = subparsers.add_parser("baseline", allow_abbrev=False, help="shrink-only baselines of a check (#35)")
    actions = parser.add_subparsers(dest="action", required=True)
    seed = actions.add_parser("seed", allow_abbrev=False,
                              help="print the baseline of a gate result: run once, when the check lands")
    seed.add_argument("--check", required=True, help="the gate id (%s)" % ", ".join(sorted(CHECKS)))
    seed.add_argument("--result", required=True, help="<work>/results/<check>.json of a grade of the product")
    seed.add_argument("--out", help="write the file here instead of standard output")
    seed.set_defaults(handler=run_seed, gate_id=None)
