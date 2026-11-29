"""`plain-char-arithmetic` (docs/structure.md): plain `char` holds text; bytes are `uint8_t`.

The scanner (structure_scan.char_uses) records, per function, every use of a plain `char` (computed type, typedefs
expanded) as an operand of arithmetic, a relational comparison or a shift, as an array index, or converted to a wider
integer type. The finding is an error at every level; test and fuzz targets are not graded. A line written in a
header is charged to every graded module whose unit read that header.
"""

from rigor_lib.findings import finding

RULE = "plain-char-arithmetic"


def plain_char_findings(graded):
    """`graded`: label -> Structure (graded kinds only). One finding per module, file and line."""
    found = set()
    for label, structure in sorted(graded.items()):
        for unit in structure.units:
            for func in unit.functions:
                for fact in func.plain_chars:
                    found.add((label, fact.file, fact.line))
    return [finding(RULE, module=label, file=file, line=line) for label, file, line in sorted(found)]
