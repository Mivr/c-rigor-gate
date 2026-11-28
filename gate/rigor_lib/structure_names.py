"""`reserved-identifier` and `identifier-collision` (docs/structure.md): which names a product may declare.

The scanner (structure_scan.declared_names) records every named declaration the product's own text makes, with its
kind, scope (file, block, member) and linkage (external, internal, none). Reserved (C17 7.1.3, 7.31, DCL37-C):
  * `__x` and `_X` (underscore and a capital) at any scope, as member and parameter names too;
  * `_x` (underscore and a lowercase letter) at file scope or with external linkage;
  * for an external function or object the product defines (a prototype of a library function is not a definition),
    a name of the library's future directions: `str`, `mem`, `is` or `to` and a lowercase letter, `E` and a digit
    or a capital letter.
Collision (C17 5.2.4.1, 6.4.2.1): two distinct external functions or objects whose names are equal in their first 31
characters ignoring case. Both are errors at every level; one finding per module, name and rule, at the first place
the name is declared; test and
fuzz targets are not graded and are not in `graded`. A declaration written in a header is charged to every graded
module whose unit read it. The collision is decided over every graded module of the product together.
"""

import re

from rigor_lib.findings import finding

FUTURE = re.compile(r"(?:str|mem|is|to)[a-z]|E[0-9A-Z]")
SIGNIFICANT = 31
EXTERNAL_KINDS = ("function", "object")


def reserved_name(decl):
    name = decl.name
    if name.startswith("__") or (name[:1] == "_" and name[1:2].isupper()):
        return True
    if name[:1] == "_" and (decl.scope == "file" or decl.linkage == "external"):
        return True
    return (decl.linkage == "external" and decl.kind in EXTERNAL_KINDS and decl.defined
            and FUTURE.match(name) is not None)


def declarations(graded):
    """-> sorted [(module, NameDecl)], each once."""
    found = set()
    for label, structure in sorted(graded.items()):
        for unit in structure.units:
            found.update((label, decl) for decl in unit.names)
    return sorted(found, key=lambda item: (item[0], item[1].file, item[1].line, item[1].name, item[1].kind))


def clashes(decls):
    """-> {external name: the smallest other external name equal to it in the significant part, ignoring case}."""
    groups = {}
    for _, decl in decls:
        if decl.linkage == "external" and decl.kind in EXTERNAL_KINDS:
            groups.setdefault(decl.name[:SIGNIFICANT].lower(), set()).add(decl.name)
    clash = {}
    for names in groups.values():
        for name in names:
            others = sorted(names - {name})
            if others:
                clash[name] = others[0]
    return clash


def name_findings(graded):
    """`graded`: label -> Structure (graded kinds only)."""
    decls = declarations(graded)
    clash = clashes(decls)
    found = {}
    for label, decl in decls:
        place = {"module": label, "file": decl.file, "line": decl.line, "name": decl.name}
        if reserved_name(decl):
            found.setdefault((label, decl.name, "reserved-identifier"), place)
        if decl.linkage == "external" and decl.kind in EXTERNAL_KINDS and decl.name in clash:
            found.setdefault((label, decl.name, "identifier-collision"), dict(place, clashes=clash[decl.name]))
    return [finding(key[2], **place) for key, place in sorted(found.items())]
