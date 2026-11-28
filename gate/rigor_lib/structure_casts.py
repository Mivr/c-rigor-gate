"""`pointer-cast` (docs/structure.md): explicit pointer casts outside the one module the policy names `cast_module`.

The scanner (structure_scan.classify_cast) records every explicit cast that changes what a pointer points to or
turns it into an integer or back; this decides where they may stand. Test and fuzz targets are not graded and are
not in `graded`. A cast written in a header is charged to every graded module whose unit read that header.
"""

from rigor_lib.findings import finding


def pointer_cast_findings(graded, cast_module):
    """`graded`: label -> Structure (graded kinds only). One finding per module, file, line and class."""
    found = {}
    for label, structure in sorted(graded.items()):
        if label == cast_module:
            continue
        for unit in structure.units:
            casts = list(unit.pointer_casts)
            for func in unit.functions:
                casts += func.pointer_casts
            for cast in casts:
                found[(label, cast.file, cast.line, cast.kind, cast.src, cast.dst)] = cast
    return [finding("pointer-cast", module=key[0], file=cast.file, line=cast.line, cast=cast.kind,
                    source=cast.src, target=cast.dst)
            for key, cast in sorted(found.items())]
