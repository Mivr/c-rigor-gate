"""`unchecked-narrowing-cast` (docs/structure.md): explicit casts that can lose a value, outside the conversion module.

The scanner (structure_scan.classify_int_cast) records every explicit cast to a narrower integer type, from a floating
type to an integer type, or from an integer to an enum or `bool`, except an integer constant written in the source
that fits the target. This decides where they may stand: only in the one module the policy names `conv_module`
(`[global] conv_module`), the gate-owned conversion helpers that return a status when the value does not fit. A cast
written in a header is charged to every graded module whose unit read that header.
"""

from rigor_lib.findings import finding


def int_cast_findings(graded, conv_module):
    """`graded`: label -> Structure (graded kinds only). One finding per module, file, line and class."""
    found = {}
    for label, structure in sorted(graded.items()):
        if label == conv_module:
            continue
        for unit in structure.units:
            casts = list(unit.int_casts)
            for func in unit.functions:
                casts += func.int_casts
            for cast in casts:
                found[(label, cast.file, cast.line, cast.kind, cast.src, cast.dst)] = cast
    return [finding("unchecked-narrowing-cast", module=key[0], file=cast.file, line=cast.line, cast=cast.kind,
                    source=cast.src, target=cast.dst)
            for key, cast in sorted(found.items())]
