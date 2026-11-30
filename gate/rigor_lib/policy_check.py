"""`rigor policy-check`: a policy may add profiles to what the facts force, never drop below it (P003 10.1).

    rigor policy-check --policy P.toml --facts DIR --structure DIR [--require-profiles] [--emit-profiles] [--out F]

The policy key is `[module."//pkg:name"] profile = ["pure", "parser"]` (a single string is accepted). Findings:
`profile-unknown` (error), `profile-missing` (info; error with `--require-profiles`), `profile-below-floor` (error:
module, the missing profile, the floor rule, the symbol or function that triggered it), `structure-missing` (error: a
judged module with compiled units and no structure facts; F-parser cannot be decided), `facts-missing` (error: a policy
module with no facts), `level-key-obsolete` (error: a module table that still carries `level`; there are no rigor
levels, #31) and the info `profile-floor` per module. Any defect in an input is
exit 2. `--emit-profiles` prints the floor of every policy module as a `[module]` table with a `profile` line, sorted,
for pasting into a policy; the summary then goes to stderr. Floors are computed in `profiles`; see docs/profiles.md.
"""

import sys

from rigor_lib import facts_data, facts_third_party, grade_policy, jsonio, obsolete_level, profiles, structure_data
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_ERROR, SEVERITY_INFO, GateResult, finding
from rigor_lib.runner import EXIT_FAIL, EXIT_PASS

GATE_ID = "policy-check"
PRODUCT_KINDS = ("c_library", "c_binary", "c_sim")


def declared_profiles(label, table):
    """The tuple of profile names of a module table, None when the key is absent or empty. A wrong shape is exit 2."""
    if "profile" not in table:
        return None
    value = table["profile"]
    names = [value] if isinstance(value, str) else value
    if not isinstance(names, list) or not all(isinstance(n, str) for n in names):
        raise InternalError("policy: module %s: profile must be a name or a list of names" % label)
    if len(set(names)) != len(names):
        raise InternalError("policy: module %s: profile has duplicates" % label)
    return tuple(names) or None


def _module_tables(document):
    tables = document.get("module", {})
    if not isinstance(tables, dict) or not all(isinstance(t, dict) for t in tables.values()):
        raise InternalError("policy: [module] must be a table of tables")
    for label in tables:
        if not facts_data.LABEL.fullmatch(label):
            raise InternalError("policy: bad module label %r" % label)
    return tables


def _floor_findings(label, table, declared, reasons, floor, require):
    found = [finding("profile-floor", severity=SEVERITY_INFO, module=label, floor=sorted(floor),
                     declared=sorted(declared or ()))]
    if declared is None:
        found.append(finding("profile-missing", severity=SEVERITY_ERROR if require else SEVERITY_INFO, module=label))
        return found
    for name in declared:
        if name not in profiles.PROFILES:
            found.append(finding("profile-unknown", module=label, profile=name))
    if any(name not in profiles.PROFILES for name in declared):
        return found
    for profile in profiles.FLOORED:
        if profile in declared:
            continue
        for rule, detail in reasons.get(profile, []):
            key = "function" if rule == profiles.RULE_PARSER else "symbol"
            found.append(finding("profile-below-floor", module=label, profile=profile, floor_rule=rule, **{key: detail}))
    return found


def decide(document, facts_by_label, structures=None, require=False, third=None):
    """(GateResult, {label: floor}) for the parsed policy `document`."""
    tables = _module_tables(document)
    prefixes = tuple(third.prefixes) if third else ()
    third_labels = frozenset(third.trusted) if third else frozenset()
    structures = {} if structures is None else structures
    judged = [label for label in sorted(tables) if label in facts_by_label
              and facts_by_label[label].kind in PRODUCT_KINDS]
    floors = {}
    found = obsolete_level.findings(obsolete_level.OBSOLETE_RULE, obsolete_level.carriers(tables))
    found.extend(finding("facts-missing", module=label) for label in sorted(tables) if label not in facts_by_label)
    for label in judged:
        table = tables[label]
        if facts_by_label[label].units and label not in structures:
            found.append(finding("structure-missing", module=label))
        reasons = profiles.floor_reasons(facts_by_label[label], structures.get(label), prefixes,
                                         third_labels)
        floors[label] = set(reasons) or {"pure"}
        found.extend(_floor_findings(label, table, declared_profiles(label, table), reasons, floors[label], require))
    return GateResult(GATE_ID, found, {"modules": len(judged)}), floors


def emit_lines(floors):
    """The pasteable text: a `[module]` table with a `profile` line per module, sorted by label."""
    lines = []
    for label in sorted(floors):
        lines.append('[module."%s"]' % label)
        lines.append("profile = [%s]" % ", ".join('"%s"' % name for name in sorted(floors[label])))
    return lines


def summary(result, stream):
    print("%s: %s (%d findings)" % (result.gate, result.status, len(result.findings)), file=stream)
    for item in result.sorted_findings():
        print("  " + jsonio.canonical_dumps(item).decode("ascii").rstrip("\n"), file=stream)


def handle(args):
    document = grade_policy.load_document(args.policy)
    facts_by_label = facts_data.load_facts_dir(args.facts)
    structures = structure_data.load_structure_dir(args.structure)
    result, floors = decide(document, facts_by_label, structures, args.require_profiles, facts_third_party.load())
    if args.out:
        jsonio.write_atomic(args.out, result.to_json_bytes())
    if args.emit_profiles:
        sys.stdout.write("".join(line + "\n" for line in emit_lines(floors)))
        summary(result, sys.stderr)
    else:
        summary(result, sys.stdout)
    return EXIT_PASS if result.status == "PASS" else EXIT_FAIL


def add_parser(subparsers):
    parser = subparsers.add_parser("policy-check", allow_abbrev=False,
                                   help="the profiles of a policy against the floors computed from facts")
    parser.add_argument("--policy", required=True)
    parser.add_argument("--facts", required=True)
    parser.add_argument("--structure", required=True)
    parser.add_argument("--require-profiles", action="store_true")
    parser.add_argument("--emit-profiles", action="store_true")
    parser.add_argument("--out")
    parser.set_defaults(handler=handle, gate_id=GATE_ID)
