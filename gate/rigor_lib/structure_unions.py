"""`union-not-allowed` and `untagged-union` (docs/structure.md): where a union may be declared.

The scanner (structure_scan.Measure.declared_union) records every union definition with whether it is a member of a
struct whose immediately preceding member is an enum (the tag). A union in a graded module the policy does not list in
`[global] allow_unions` is `union-not-allowed`; in a listed module a union that is not tagged is `untagged-union`.
Test and fuzz targets are not graded and are not in `graded`. A union written in a header is charged to every graded
module whose unit read that header.
"""

from rigor_lib.findings import finding


def union_findings(graded, allow_unions):
    """`graded`: label -> Structure (graded kinds only). One finding per module, file, line and rule."""
    found = {}
    for label, structure in sorted(graded.items()):
        allowed = label in allow_unions
        for unit in structure.units:
            decls = list(unit.unions)
            for func in unit.functions:
                decls += func.unions
            for decl in decls:
                if not allowed:
                    found[(label, decl.file, decl.line, "union-not-allowed")] = decl
                elif not decl.tagged:
                    found[(label, decl.file, decl.line, "untagged-union")] = decl
    return [finding(key[3], module=key[0], file=decl.file, line=decl.line) for key, decl in sorted(found.items())]
