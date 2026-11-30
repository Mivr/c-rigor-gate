"""Shrink-only baselines (#35): the violations a check found when it landed, which a product is still allowed.

One gate-owned file per check and product, `products/<p>/baselines/<check>.toml` beside `product.toml`, where `<check>`
is the gate id of `gate/order.txt`. It lists, per rule of the check, the violations by path and symbol (never by line,
so an unrelated edit does not churn it), each with its measured value (the quantity the rule's limit applies to):

    [function-length."//util:util"]
    util_long = 90

`CHECKS` says which rules of which check can be baselined, and which fields of their findings are the path, the symbol
and the measure. A file for another check, or a rule or field that is not there, is exit 2 (InternalError).

Signed versions (owner decision 2026-11-30, no git history). The human signs a version of the file with the key of
#270: an approval of kind `ratchet` (it needs a human countersignature) whose scope is
`<product>:baselines/<check>.toml:sha256:<sha256 of the version's bytes>`. The signed bytes are kept beside the file as
`baselines/<check>.versions/<sha256>.toml` (the name is checked against the bytes), so every byte that counts is bound by
the signature through its hash. One signed version per product and check (#343, owner decision 2026-11-30): the
approvals directory may name at most one version of a product's baseline for a check. Every approval whose scope names
one counts, whatever its kind, signature or `repo_sha`; a second version named is the error `baseline-version-conflict`
and the grade judges against no version. The current file is accepted entry by entry: an entry is covered when the
signed version holds the same key with a measure at least as large. Removing an entry or lowering its measure passes;
it is recorded only when the owner signs the smaller version and removes the old approval. Adding a key or raising a
measure past the signed one needs a new signed version, which replaces the old approval (docs/baselines.md).

`rigor grade` copies the files before any gate runs (`snapshot`) and reads only the copies; the approvals and the human
signers file are the grade's snapshots too. Every gate result passes through `apply` (one function, in
`grade.run_gates`), so no gate reads a baseline by itself. For a check with a file:
  * an error finding whose entry is covered and whose measure is at most the recorded one becomes the info finding
    `baselined` (the verdict shows the gate as BASELINED, not PASS);
  * any other error finding stays an error: an unlisted one, a second finding with a listed key (an entry tolerates one
    violation), one whose measure grew past the recorded one (field `baseline_measure`), one whose entry is not covered;
  * a listed entry that the gate did not find is the error `stale-baseline`: the fix lands with a file that drops it;
  * a listed entry that no signed version covers is the error `baseline-unsigned`. A file without a signed version
    tolerates nothing.
  * two or more versions named by the approvals are the error `baseline-version-conflict`, with or without a file.
docs/baselines.md.
"""

import json
import os
import re
import tempfile
import tomllib

from rigor_lib import approvals, jsonio, product_layout
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_ERROR, SEVERITY_INFO, GateResult, finding

DIR_NAME = "baselines"
SUFFIX = ".toml"
VERSIONS_SUFFIX = ".versions"
BASELINED = "baselined"
GATE_STATUS = "BASELINED"   # the verdict status of a PASS gate result that holds a `baselined` finding
STALE = "stale-baseline"
UNSIGNED = "baseline-unsigned"
CONFLICT = "baseline-version-conflict"
NO_BASELINES = "none"   # `rigor baseline digest` and `rigor verify --expect-baselines-sha` for a product without one
APPROVAL_KIND = approvals.KIND_RATCHET   # a baseline is a ratchet that may only shrink; the kind needs a human
_FUNCTION = ("module", "function", "value")
_FILE = ("module", "file", "value")
# check (gate id) -> rule -> (path field, symbol field, measure field) of its findings. Only these rules can be baselined.
CHECKS = {
    "structure": {"function-length": _FUNCTION, "statement-count": _FUNCTION, "parameter-count": _FUNCTION,
                  "nesting-depth": _FUNCTION, "cyclomatic-complexity": _FUNCTION, "file-length": _FILE,
                  "line-length": _FILE},
}
_BARE = re.compile(r"[A-Za-z0-9_-]+")      # a TOML bare key
_PART = re.compile(r"[^\s\x00-\x1f\x7f]+")   # a path or a symbol: no whitespace, so a key's text is unambiguous
_SHA256 = re.compile(r"[0-9a-f]{64}")
_JSON = ".json"
HEADER = ("# The violations of check `%s` this product is still allowed, with their measures (docs/baselines.md).\n"
          "# Written by `rigor baseline seed`. Removing an entry or lowering a measure needs nothing; adding or raising\n"
          "# one needs a version the human signed (an approval of kind `ratchet`, countersigned, #270).\n")


def key_text(key):
    """`<rule> <path> <symbol>`: the text of a key in findings."""
    return " ".join(key)


def version_scope(product, check, sha256):
    """The scope of the approval that signs one version of a product's baseline for a check."""
    return "%s:%s/%s%s:sha256:%s" % (product, DIR_NAME, check, SUFFIX, sha256)


def _rules(check):
    rules = CHECKS.get(check)
    if rules is None:
        raise InternalError("baselines: %r is not a check that can be baselined (%s)" % (check, ", ".join(sorted(CHECKS))))
    return rules


def _is_measure(value):
    return isinstance(value, int) and not isinstance(value, bool) and value >= 0


def parse(check, text, where="baseline"):
    """-> {(rule, path, symbol): measure}. Any defect is an InternalError."""
    rules = _rules(check)
    try:
        document = tomllib.loads(text)
    except ValueError as exc:
        raise InternalError("%s is not valid TOML: %s" % (where, exc)) from exc
    entries = {}
    for rule, table in document.items():
        if rule not in rules:
            raise InternalError("%s: rule %r of check %s cannot be baselined" % (where, rule, check))
        if not isinstance(table, dict):
            raise InternalError("%s: [%s] must hold [%s.\"<path>\"] tables" % (where, rule, rule))
        for path, symbols in table.items():
            if not _PART.fullmatch(path) or not isinstance(symbols, dict) or not symbols:
                raise InternalError("%s: [%s.%s] must be a non-empty table of symbol = measure" % (where, rule, path))
            for symbol, measure in symbols.items():
                if not _PART.fullmatch(symbol) or not _is_measure(measure):
                    raise InternalError("%s: [%s.%s] %r must be a symbol = a measure (an integer >= 0)"
                                        % (where, rule, path, symbol))
                entries[(rule, path, symbol)] = measure
    return entries


def _decode(data, where):
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise InternalError("%s: not UTF-8" % where) from exc


def _toml_key(text):
    return text if _BARE.fullmatch(text) else json.dumps(text)


def render(check, entries):
    """The file that lists exactly `entries` ({key: measure}); `parse(check, render(check, e)) == e`, the same bytes
    every time."""
    rules = _rules(check)
    tables = {}
    for (rule, path, symbol), measure in entries.items():
        if rule not in rules or not _PART.fullmatch(path) or not _PART.fullmatch(symbol) or not _is_measure(measure):
            raise InternalError("baselines: %r cannot be baselined in check %s" % (key_text((rule, path, symbol)), check))
        tables.setdefault((rule, path), {})[symbol] = measure
    out = [HEADER % check]
    for rule, path in sorted(tables):
        body = "".join("%s = %d\n" % (_toml_key(symbol), measure) for symbol, measure in sorted(tables[(rule, path)].items()))
        out.append("[%s.%s]\n%s" % (_toml_key(rule), json.dumps(path), body))
    return "\n".join(out)


def finding_entry(check, item):
    """(key, measure) of a finding of `check` that can be baselined, or None (another rule, an unusable field).
    The measure is None when the finding has no usable one: such a finding is never tolerated."""
    fields = CHECKS.get(check, {}).get(item.get("rule"))
    if fields is None:
        return None
    path, symbol, measure = item.get(fields[0]), item.get(fields[1]), item.get(fields[2])
    if not (isinstance(path, str) and _PART.fullmatch(path) and isinstance(symbol, str) and _PART.fullmatch(symbol)):
        return None
    return (item["rule"], path, symbol), (measure if _is_measure(measure) else None)


# ---------------------------------------------------------------- snapshot and load (rigor grade)

def _regular(path):
    if os.path.islink(path) or not os.path.isfile(path):
        raise InternalError("baselines: %s is not a regular file" % path)
    return jsonio.read_bytes(path)


def _copy(source, target):
    data = _regular(source)
    with open(target, "xb") as handle:
        handle.write(data)
    return data


def _snapshot_versions(check, source, destination):
    """Copy `<check>.versions/`; every file is `<sha256 of its bytes>.toml` and parses. -> [[name, sha256], ...]."""
    if os.path.islink(source) or not os.path.isdir(source):
        raise InternalError("baselines: %s is not a directory" % source)
    os.mkdir(destination)
    bound = []
    for name in sorted(os.listdir(source)):
        stem = name[:-len(SUFFIX)] if name.endswith(SUFFIX) else ""
        data = _copy(os.path.join(source, name), os.path.join(destination, name)) if _SHA256.fullmatch(stem) else None
        if data is None or jsonio.sha256_hex(data) != stem:
            raise InternalError("baselines: %s/%s is not a version named <sha256 of its bytes>.toml" % (source, name))
        parse(check, _decode(data, name), os.path.join(source, name))
        bound.append([name, stem])
    return bound


def snapshot(product_dir, destination):
    """Copy `baselines/` beside product.toml (`<check>.toml` and `<check>.versions/<sha256>.toml`) to `destination`;
    return the sha256 that binds every copied byte, or None when the product has no `baselines/`. Anything else in
    the directory, or a file that does not parse, is an InternalError (exit 2 before `clone`)."""
    source = os.path.join(product_dir, DIR_NAME)
    if not os.path.lexists(source):
        return None
    if os.path.islink(source) or not os.path.isdir(source):
        raise InternalError("baselines: %s is not a directory" % source)
    os.makedirs(destination)
    bound = []
    for name in sorted(os.listdir(source)):
        path = os.path.join(source, name)
        if name.endswith(VERSIONS_SUFFIX):
            check = name[:-len(VERSIONS_SUFFIX)]
            _rules(check)
            bound.append([name, _snapshot_versions(check, path, os.path.join(destination, name))])
        elif name.endswith(SUFFIX):
            data = _copy(path, os.path.join(destination, name))
            parse(name[:-len(SUFFIX)], _decode(data, name), path)
            bound.append([name, jsonio.sha256_hex(data)])
        else:
            raise InternalError("baselines: %s is neither <check>.toml nor <check>.versions/" % path)
    return jsonio.sha256_hex(jsonio.canonical_dumps(bound))


def digest(product_dir):
    """The `baselines_sha256` a grade of the product beside `product_dir` binds (None without `baselines/`): what
    `rigor verify --expect-baselines-sha` is given."""
    with tempfile.TemporaryDirectory() as scratch:
        return snapshot(product_dir, os.path.join(scratch, DIR_NAME))


def load(directory, check):
    """(listed entries, {sha256: entries of that version}) of `check` from the snapshot `directory`, or None when the
    product has no file for it."""
    path = os.path.join(directory, check + SUFFIX)
    if not os.path.isfile(path):
        return None
    listed = parse(check, _decode(_regular(path), path), path)
    versions = {}
    folder = os.path.join(directory, check + VERSIONS_SUFFIX)
    for name in sorted(os.listdir(folder)) if os.path.isdir(folder) else ():
        data = _regular(os.path.join(folder, name))
        sha = jsonio.sha256_hex(data)
        if name != sha + SUFFIX:
            raise InternalError("baselines: the version %s does not have the sha256 its name says" % name)
        versions[sha] = parse(check, _decode(data, name), name)
    return listed, versions


# ---------------------------------------------------------------- the judgement

def judge(check, findings, listed, signed):
    """-> (findings, counts, approvals used). `listed`: {key: measure}; `signed`: [(approval stem, entries)], the
    versions a human signed."""

    def cover(key, measure):
        return next((stem for stem, entries in signed if entries.get(key, -1) >= measure), None)

    out, seen, used = [], set(), set()
    for item in findings:
        known = finding_entry(check, item) if item.get("severity") == SEVERITY_ERROR else None
        if known is None or known[0] not in listed or known[0] in seen:   # one entry tolerates one violation
            out.append(item)
            continue
        key, measure = known
        seen.add(key)
        stem = cover(key, listed[key])
        if measure is None or measure > listed[key]:
            out.append(dict(item, baseline_measure=listed[key]))
        elif stem is None:
            out.append(item)
        else:
            used.add(stem)
            fields = {k: v for k, v in item.items() if k not in ("rule", "severity", "violation", "entry")}
            out.append(finding(BASELINED, severity=SEVERITY_INFO, violation=key[0], entry=key_text(key), **fields))
    stale = sorted(set(listed) - seen)
    out.extend(finding(STALE, check=check, entry=key_text(key), measure=listed[key]) for key in stale)
    unsigned = sorted(key for key in seen if cover(key, listed[key]) is None)
    out.extend(finding(UNSIGNED, check=check, entry=key_text(key), measure=listed[key]) for key in unsigned)
    counts = {"listed": len(listed), "baselined": sum(1 for f in out if f["rule"] == BASELINED),
              "stale": len(stale), "unsigned": len(unsigned), "signed_versions": len(signed)}
    return out, counts, sorted(used)


def signed_versions(g, check, versions):
    """[(stem, entries)] of the versions a human signed for this product and check: a valid `ratchet` approval of the
    grade's snapshot (human-countersigned, #270, `repo_sha` an ancestor of the head) with exactly the version's scope."""
    approvals_dir, head = getattr(g.args, "approvals", None), getattr(g, "head", "")
    if not versions or approvals_dir is None or not head:
        return []
    loaded = approvals.load_approvals(
        approvals_dir, g.src, head, g.args.allowed_signers,
        human_signers=getattr(g.args, "human_signers", None) or approvals.DEFAULT_HUMAN_SIGNERS)
    signed = []
    for sha, entries in sorted(versions.items()):
        approval = loaded.covering(APPROVAL_KIND, version_scope(g.product.name, check, sha))
        if approval is not None:
            signed.append((approval.stem, entries))
    return signed


def _approval_scope(path):
    if os.path.islink(path) or not os.path.isfile(path):
        return None
    try:
        document = jsonio.strict_loads(jsonio.read_bytes(path))
    except ValueError:
        return None
    return document.get("scope") if isinstance(document, dict) else None


def _named_version(directory, name, prefix):
    if not (name.endswith(_JSON) and _SHA256.fullmatch(name[:-len(_JSON)])):
        return None
    scope = _approval_scope(os.path.join(directory, name))
    sha = scope[len(prefix):] if isinstance(scope, str) and scope.startswith(prefix) else ""
    return sha if _SHA256.fullmatch(sha) else None


def approved_versions(directory, product, check):
    """{sha256: [approval stems]} of every approval in `directory` whose scope names a version of the product's baseline
    for `check`, read before any signature check: its kind, signatures and `repo_sha` do not matter."""
    prefix = version_scope(product, check, "")
    named = {}
    for name in sorted(os.listdir(directory)) if directory is not None and os.path.isdir(directory) else ():
        sha = _named_version(directory, name, prefix)
        if sha is not None:
            named.setdefault(sha, []).append(name[:-len(_JSON)])
    return named


def conflict(check, named):
    """The `baseline-version-conflict` findings of the versions the approvals name: none for at most one."""
    if len(named) < 2:
        return []
    stems = sorted(stem for group in named.values() for stem in group)
    return [finding(CONFLICT, check=check, versions=sorted(named), approvals=stems)]


def apply(g, result):
    """THE baseline step of `rigor grade`: `result` judged against the product's baseline for its gate, or `result`
    itself when the product has none (or the grade has no snapshot of baselines)."""
    directory = getattr(g.args, "baselines", None)
    if result is None or directory is None or result.gate not in CHECKS:
        return result
    conflicts = conflict(result.gate, approved_versions(getattr(g.args, "approvals", None), g.product.name, result.gate))
    loaded = load(directory, result.gate)
    if loaded is None and not conflicts:
        return result
    listed, versions = loaded or ({}, {})
    signed = [] if conflicts else signed_versions(g, result.gate, versions)
    found, counts, used = judge(result.gate, result.findings, listed, signed)
    found.extend(conflicts)
    metadata = dict(result.metadata)
    metadata["baseline"] = counts
    if used:
        metadata["approvals_used"] = sorted(set(metadata.get("approvals_used", [])) | set(used))
    return GateResult(result.gate, found, metadata)


def is_baselined(document):
    """True when a PASS gate result holds a `baselined` finding: the verdict shows it as BASELINED."""
    return any(item.get("rule") == BASELINED for item in document["findings"])


# ---------------------------------------------------------------- `rigor baseline seed`

def seed_entries(check, document):
    """{key: measure} of a gate result: every finding that can be baselined (an error, or one already `baselined`),
    with its measure; for two findings of one key, the larger."""
    if not isinstance(document, dict) or document.get("gate") != check or not isinstance(document.get("findings"), list):
        raise InternalError("baseline seed: not a result of gate %s" % check)
    entries = {}
    for item in document["findings"]:
        if not isinstance(item, dict):
            raise InternalError("baseline seed: a finding is not an object")
        if item.get("rule") == BASELINED:
            item = dict(item, rule=item.get("violation"), severity=SEVERITY_ERROR)
        if item.get("severity") != SEVERITY_ERROR:
            continue
        known = finding_entry(check, item)
        if known is None:
            continue
        if known[1] is None:
            raise InternalError("baseline seed: %s has no measure" % key_text(known[0]))
        entries[known[0]] = max(known[1], entries.get(known[0], 0))
    return entries


def run_seed(args):
    if args.key is not None and (args.repo_sha is None or args.approvals is None):
        raise InternalError("baseline seed: --key needs --repo-sha and --approvals")
    product = product_layout.load_product(args.product)
    document = jsonio.strict_loads(jsonio.read_bytes(args.result))
    data = render(args.check, seed_entries(args.check, document)).encode("utf-8")
    folder = os.path.join(os.path.dirname(args.product), DIR_NAME)
    os.makedirs(os.path.join(folder, args.check + VERSIONS_SUFFIX), exist_ok=True)
    sha = jsonio.sha256_hex(data)
    jsonio.write_atomic(os.path.join(folder, args.check + SUFFIX), data)
    jsonio.write_atomic(os.path.join(folder, args.check + VERSIONS_SUFFIX, sha + SUFFIX), data)
    scope = version_scope(product.name, args.check, sha)
    print("wrote %s and %s" % (os.path.join(folder, args.check + SUFFIX),
                               os.path.join(folder, args.check + VERSIONS_SUFFIX, sha + SUFFIX)))
    print("sha256: %s" % sha)
    print("scope: %s" % scope)
    previous = previous_approvals(args.approvals, product.name, args.check, sha)
    if args.key is None:
        print("sign: gate/rigor approve --kind %s --scope '%s' --reason REASON --repo-sha %s --key KEY --out DIR"
              % (APPROVAL_KIND, scope, args.repo_sha or "<graded commit>"))
    else:
        path = approvals.create_approval(APPROVAL_KIND, scope, args.reason, args.repo_sha, args.key, args.approvals)
        print("approval: %s" % path)
        print("needs a human countersignature: gate/rigor countersign --approval %s --key <the human key of "
              "gate/human_signers>" % path)
    print("then remove the approval of the previous version of %s %s: one signed version per product and check "
          "(docs/baselines.md)" % (product.name, args.check))
    for path in previous:
        print("remove: %s" % path)
    return 0


def previous_approvals(directory, product, check, sha):
    """The approval files in `directory` that name another version of the product's baseline for `check`."""
    named = approved_versions(directory, product, check)
    return [os.path.join(directory, stem + _JSON) for other in sorted(named) if other != sha for stem in named[other]]


def run_digest(args):
    product_layout.load_product(args.product)
    print(digest(os.path.dirname(os.path.abspath(args.product))) or NO_BASELINES)
    return 0


def add_parser(subparsers):
    parser = subparsers.add_parser("baseline", allow_abbrev=False, help="shrink-only baselines of a check (#35)")
    actions = parser.add_subparsers(dest="action", required=True)
    seed = actions.add_parser("seed", allow_abbrev=False,
                              help="write a product's baseline for a check from a gate result and print what to sign")
    seed.add_argument("--product", required=True, help="products/<p>/product.toml; the file goes to products/<p>/baselines/")
    seed.add_argument("--check", required=True, help="the gate id (%s)" % ", ".join(sorted(CHECKS)))
    seed.add_argument("--result", required=True, help="<work>/results/<check>.json of a grade of the product")
    seed.add_argument("--repo-sha", help="the graded product commit the approval is for")
    seed.add_argument("--key", help="sign the approval with this agent key (it still needs the human countersignature)")
    seed.add_argument("--approvals", help="the approvals directory: the approval is written to it (with --key), and the "
                                          "approval of the previous version found in it is named for removal")
    seed.add_argument("--reason", default="baseline seeded when the check landed (#35)")
    seed.set_defaults(handler=run_seed, gate_id=None)
    shown = actions.add_parser("digest", allow_abbrev=False,
                               help="print the baselines_sha256 a grade of the product binds (`none` without baselines/)")
    shown.add_argument("--product", required=True, help="products/<p>/product.toml")
    shown.set_defaults(handler=run_digest, gate_id=None)
