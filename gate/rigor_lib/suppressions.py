"""`rigor suppressions`: no added line may switch off a check, plus no build products."""

from rigor_lib import approval_args, approvals, diffparse, gitfacts, gitfacts_data, paths, patterns
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from rigor_lib.runner import gate_handler

GATE_ID = "suppressions"


def violation_scope(path, line, pattern_id):
    """The text an approval must carry to cover one violation."""
    return "%s:%d-%s" % (path, line, pattern_id)


def _line_ids(path_text, line_text, line_above):
    """Pattern ids of one line; `line_above()` gives the line above, asked for only when a secret was hit."""
    ids = patterns.matching_pattern_ids(path_text, line_text)
    if any(patterns.is_secret_pattern(pattern_id) for pattern_id in ids):
        ids = patterns.matching_pattern_ids(path_text, line_text, line_above())
    return ids


def patch_violations(path_text, patch, head_text=lambda: b""):
    """(line number, pattern id) for every forbidden pattern on every added line of a zero-context patch."""
    return added_violations(path_text, diffparse.added_lines(patch), head_text)


def added_violations(path_text, added_lines, head_text=lambda: b""):
    """(line number, pattern id) for every forbidden pattern on every added line ((number, bytes) pairs).

    A secret's hit is accepted when the test-key marker is on the line directly above it. That line is
    read from the added lines when it was added too, otherwise from `head_text()`, the whole file at head.
    """
    added = {number: raw_line.decode("latin-1")  # lossless: every byte becomes one character
             for number, raw_line in added_lines}
    head_lines = []

    def line_at(number):
        if number in added:
            return added[number]
        if not head_lines:
            head_lines.append(head_text().split(b"\n"))
        lines = head_lines[0]
        return lines[number - 1].decode("latin-1") if 1 <= number <= len(lines) else ""

    found = []
    for number, line_text in added.items():
        for pattern_id in _line_ids(path_text, line_text, lambda above=number - 1: line_at(above)):
            found.append((number, pattern_id))
    return found


def _head_text(facts, change):
    """The file `change` at head, as bytes (a submodule entry has no text)."""
    if change.new_mode == gitfacts_data.GITLINK_MODE:
        return b""
    return facts.blob(change.new_blob)


def entry_findings(facts, change, approval_set, used, seen):
    """Findings for one changed path. Ids of approvals that cover a violation go in `used`;
    every diff violation (reported or approved) goes in `seen` as (path, line, pattern)."""
    if change.status == "D":
        return []
    shown = paths.display_path(change.path)
    text = paths.match_text(change.path)
    found = []
    if patterns.is_binary_artifact_name(text):
        found.append(finding("binary-artifact", path=shown))
    if change.patch_error is not None:
        raise InternalError(change.patch_error)
    for number, pattern_id in added_violations(text, change.added, lambda: _head_text(facts, change)):
        seen.add((shown, number, pattern_id))
        approval = approval_set.covering(approvals.KIND_SUPPRESSION,
                                         violation_scope(shown, number, pattern_id))
        if approval is None:
            found.append(finding("forbidden-pattern", path=shown, line=number,
                                 pattern=pattern_id))
        else:
            used.add(approval.stem)
    return found


def text_violations(path_text, data):
    """(line number, pattern id) for every forbidden pattern on every line of a whole file."""
    found = []
    lines = [raw_line.decode("latin-1") for raw_line in data.split(b"\n")]
    for index, line_text in enumerate(lines):
        above = lines[index - 1] if index > 0 else ""
        for pattern_id in patterns.matching_pattern_ids(path_text, line_text, above):
            found.append((index + 1, pattern_id))
    return found


def tree_findings(facts, entries, seen, approval_set, used):
    """`forbidden-pattern-in-tree` findings for lines of the graded tree the diff scan did not see.

    `entries` have `.path` (bytes) and `.blob`, read from `facts`; `seen` holds the (path, line, pattern) triples the
    diff scan already handled (reported or approved), so a hit is never reported twice.
    """
    found = []
    for entry in entries:
        shown = paths.display_path(entry.path)
        data = facts.blob(entry.blob)
        for number, pattern_id in text_violations(paths.match_text(entry.path), data):
            if (shown, number, pattern_id) in seen:
                continue
            approval = approval_set.covering(approvals.KIND_SUPPRESSION,
                                             violation_scope(shown, number, pattern_id))
            if approval is None:
                found.append(finding("forbidden-pattern-in-tree", path=shown, line=number,
                                     pattern=pattern_id))
            else:
                used.add(approval.stem)
    return found


def judge(facts, approval_set, tree_entries=()):
    """The gate over the git facts of the change (gitfacts_data.GitFacts) with the grade's approvals; `tree_entries`
    are the graded files of the head (their blobs are in `facts`)."""
    used = set()
    seen = set()
    found = list(approval_set.problems)
    for change in facts.changed:
        found.extend(entry_findings(facts, change, approval_set, used, seen))
    found.extend(tree_findings(facts, tree_entries, seen, approval_set, used))
    found.extend(approvals.approval_lookalike_findings(facts.tree_paths()))
    metadata = {"merge_base": facts.merge_base, "head": facts.head, "approvals_used": sorted(used)}
    return GateResult(GATE_ID, found, metadata)


def run(args):
    facts = gitfacts.read_range(args.repo, args.base, args.head)
    return judge(facts, approval_args.load_from_args(args))


def add_parser(subparsers):
    parser = subparsers.add_parser("suppressions", allow_abbrev=False,
                                   help="no added line may suppress a check")
    parser.add_argument("--repo", required=True)
    parser.add_argument("--base", required=True)
    parser.add_argument("--head", required=True)
    parser.add_argument("--out")
    approval_args.add_approval_arguments(parser, repo_and_head_optional=False)
    parser.set_defaults(handler=gate_handler(run), gate_id=GATE_ID)
