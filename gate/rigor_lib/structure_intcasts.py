"""`unchecked-narrowing-cast` (docs/structure.md, docs/conv.md): explicit casts in product text that can lose a value.

The scanner (structure_scan.classify_int_cast) records every explicit cast to a narrower integer type, from a floating
type to an integer type, from an integer or another enum type to an enum, or to `bool`, except an integer constant
written in the source that fits the target, and except a cast the compiler read from the gate's own tree (the checked conversions of
`gate//rt:conv`, `rt/conv.h`: a computed fact of the scan, never a name the product or its policy declares). So every
recorded cast in a graded module is a finding: there is no exemption to declare. The product converts through the
helpers of `rt/conv.h`, which return CONV_RANGE when the value does not fit, and decodes an enum from an integer through
a `c_enum` decoder (a generated switch that rejects unknown values). A cast written in a header is charged to every
graded module whose unit read that header.
"""

from rigor_lib.findings import finding


def int_cast_findings(graded):
    """`graded`: label -> Structure (graded kinds only). One finding per module, file, line and class."""
    found = {}
    for label, structure in sorted(graded.items()):
        for unit in structure.units:
            casts = list(unit.int_casts)
            for func in unit.functions:
                casts += func.int_casts
            for cast in casts:
                found[(label, cast.file, cast.line, cast.kind, cast.src, cast.dst)] = cast
    return [finding("unchecked-narrowing-cast", module=key[0], file=cast.file, line=cast.line, cast=cast.kind,
                    source=cast.src, target=cast.dst)
            for key, cast in sorted(found.items())]
