"""`multiple-side-effects` and `side-effect-in-condition` (docs/structure.md): what one full expression may modify.

The scanner (structure_scan.side_effects) records, per function, every full expression with more than one
assignment, compound assignment, `++` or `--` (kind `multiple`), and every one with such an operator in a condition,
a call argument or an operand of `&&`, `||` or `?:` (kind `condition`). Both are errors at every level. Test and fuzz
targets are not graded and are not in `graded`. A line written in a header is charged to every graded module whose
unit read that header.
"""

from rigor_lib.findings import finding

RULES = {"multiple": "multiple-side-effects", "condition": "side-effect-in-condition"}


def side_effect_findings(graded):
    """`graded`: label -> Structure (graded kinds only). One finding per module, file, line and rule."""
    found = set()
    for label, structure in sorted(graded.items()):
        for unit in structure.units:
            for func in unit.functions:
                for fact in func.side_effects:
                    found.add((label, fact.file, fact.line, RULES[fact.kind]))
    return [finding(rule, module=label, file=file, line=line) for label, file, line, rule in sorted(found)]
