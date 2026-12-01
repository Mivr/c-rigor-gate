"""The product's cell in a grading tree (#361): its name, and how a label of that cell is written in every result.

The generated `.buckconfig` (`grade_tree.generated_buckconfig`) makes the product the cell `<name>` in the directory
`<name>/` of the tree (#402), beside the gate-owned scaffold root cell `project` (the tree's root: generated files only)
and the cells `gate`, `toolchains`, `prelude` and `none`. The gate chooses the name (`rigor grade --product-cell`,
default `product`); a product never names it, and it is never a name the generated `.buckconfig` gives another cell
or alias, nor a directory of the scaffold or a path Buck2 ignores there (`RESERVED`).

Buck2 prints a label of the product with the cell's name (`product//core:core`, `cn_x//core:core`). Results write it
as a grade wrote it when the product was the cell `root` (`root//core:core`; facts and policy files write `//core:core`),
whatever the name is, so a result never depends on it. The translation happens once, where the driver talks to Buck2
(`grade_build`): `buck_label` on every argument, `displayed` on what Buck2 prints and on the keys of a build report.
Nothing else in the driver knows the name.

Whether a file or a label is the gate's own is never decided here: the scanners compare a cell of the action's real
output root, or of a label, with the product cell their rule hands them (`--product-cell`, #317, docs/trust.md).
"""

import re

from rigor_lib.errors import InternalError

DEFAULT = "product"
# How a label of the product cell is written in results (`root//pkg:name`): the name of the cell before #361.
DISPLAY = "root"
# The scaffold root cell of a grading tree (#402): the tree's root, which holds only what the gate generates.
SCAFFOLD = "project"
# The scaffold's directory of the gate's generated packages (#362, `grade_packages`): `grade/<cell>/<package>/`.
GRADE = "grade"
# The cells and cell aliases of the generated `.buckconfig` (`grade_tree`): a product cell of one of these names would
# make the product's targets the gate's, the toolchain's, the prelude's or the scaffold's. Also reserved (#402): the
# scaffold's directory `grade` (the generated packages) and `cache`, a path Buck2 ignores at the root.
RESERVED = (SCAFFOLD, "gate", "toolchains", "prelude", "none", "config", "ovr_config", "fbcode", "fbsource",
            "fbcode_macros", "buck", GRADE, "cache")
NAME = re.compile(r"[a-z][a-z0-9_]{0,31}")


def checked(name):
    """`name` if it can be the product cell's name, else an internal error."""
    if not isinstance(name, str) or not NAME.fullmatch(name) or name in RESERVED:
        raise InternalError("not a product cell name: %r (a lower-case identifier, not one of %s)"
                            % (name, ", ".join(RESERVED)))
    return name


def grade_root():
    """The scaffold's directory of the generated packages as a label prefix (`project//grade`): the root key
    `rigor.grade_root` of the generated `.buckconfig`, which rules/grade_packages.bzl reads (#362)."""
    return "%s//%s" % (SCAFFOLD, GRADE)


def cell_root(name):
    """The product cell's directory in a grading tree as Buck2 renders `ctx.label.cell_root` for its actions (`./<name>`):
    what a judge in the driver gives `cscan.ProductRoot` for a path a product action wrote (`fuzz_gate`)."""
    return "./" + checked(name)


def buck_label(text, cell):
    """A command-line argument for Buck2: a label written for the product cell (`root//...`) in the cell's real name."""
    prefix = DISPLAY + "//"
    return cell + "//" + text[len(prefix):] if text.startswith(prefix) else text


def displayed(text, cell):
    """Buck2's output with every label of the product cell (`<cell>//...`, not part of a longer word) written for
    results (`root//...`). Labels of other cells and paths (`buck-out/v2/art/<cell>/...`) are left as they are."""
    if cell == DISPLAY:
        return text
    return re.sub(r"(?<![A-Za-z0-9_.-])" + re.escape(cell) + r"//", DISPLAY + "//", text)
