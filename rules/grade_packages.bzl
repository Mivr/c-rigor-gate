"""The gate's generated packages of a grade (#362): `grade/<cell>/<package>/` of the gate-owned scaffold root cell, beside
the product's cell and never in its directory. `rigor grade` writes them (gate/rigor_lib/grade_packages.py).

The generated `.buckconfig` names that directory, as a label prefix, in the root key `rigor.grade_root` (`project//grade`).
Outside a grade the key is unset and nothing here changes anything. Nothing of the product's can set it: only the
scaffold's generated file binds a root key (#402, #407).

Three things follow from the key:
  * a product target is visible to the generated packages of its own cell's grade (`grade_visibility`), which build it;
    nothing of the product's can see a generated package (their targets keep the default visibility, or
    `generated_visibility`: the generated packages of the same grade);
  * a gate macro called in a generated package (`c_structure`, `c_mutants`, `c_perf`) reads `//pkg:name` as the product
    cell's (`product_label`), and a label of another generated package (`//gate-perf:x_perf`) as that package's
    (`generated_label`), so the generated BUCK files read exactly as they did when they lay in the product's directory;
  * a rule names a target of a generated package as one of the product's packages (`label_text`: `//gate-mutants:x`),
    as every result did before #362.
"""

def grade_root() -> str:
    """`rigor.grade_root` of the root cell: `<scaffold>//grade` in a grade, "" anywhere else."""
    return read_root_config("rigor", "grade_root", "")

# The generated packages results name as the product's own packages (gate/rigor_lib/grade_packages.py `SHOWN`), and the
# one that holds the `c_structure` targets.
_SHOWN = ["gate-mutants", "gate-perf", "gate-oracle"]
_STRUCTURE = "gate-structure"
# The package of the graph engine's stage E1 (#364, rules/grade_graph.bzl): it builds a product target in another mode
# than release, so it sees every target the gate builds as evidence.
_EVIDENCE = "gate-evidence"

def grade_visibility(visibility = None) -> list[str]:
    """What a product target adds to its visibility for the generated packages of its own cell's grade
    (`project//grade/<cell>/...`); [] outside a grade. Each generated package sees exactly what it saw before #362:

      * a target that names no visibility (`visibility = None`) was public through the `PACKAGE` file the gate wrote into
        the product's directory: it is visible to every generated package of its grade;
      * a target that names one (even `[]`, which Buck2 takes as given) kept it then: it is visible to the generated
        packages its own patterns named (`//...`, `//gate-mutants...`), and to `gate-structure`, whose targets were
        appended to the module's own package;
      * every target is visible to `gate-evidence` (#364), whose targets only pass a target's outputs on in another
        mode (rules/grade_graph.bzl `rigor_evidence`): the graph engine builds there what the in-process engine names
        on the command line, where Buck2 checks no visibility."""
    root = grade_root()
    if not root:
        return []
    mount = "{}/{}".format(root, native.get_cell_name())
    if visibility == None:
        return [mount + "/..."]
    added = [mount + "/" + _STRUCTURE + "/...", mount + "/" + _EVIDENCE + "/..."]
    for pattern in visibility:
        if pattern == "//...":
            added.append(mount + "/...")
        elif pattern.startswith("//") and pattern[2:].split(":")[0].split("/")[0] in _SHOWN:
            added.append(mount + "/" + pattern[2:])
    return added

def _mounted_cell():
    """The product cell whose generated package is being loaded (`<root>/<cell>/<package>`), or None for any other package."""
    root = grade_root()
    here = "{}//{}".format(native.get_cell_name(), native.package_name())
    if not root or not here.startswith(root + "/"):
        return None
    return here[len(root) + 1:].split("/")[0]

def _generated_prefix(cell):
    """`//grade/<cell>`: the generated packages of a product cell, from inside the scaffold cell."""
    return "//{}/{}".format(grade_root().partition("//")[2], cell)

def generated_visibility() -> list[str]:
    """In a generated package, the visibility of a target another generated package of the same grade depends on
    (`//grade/<cell>/...`); [] anywhere else."""
    cell = _mounted_cell()
    return [_generated_prefix(cell) + "/..."] if cell != None else []

def product_label(label: str) -> str:
    """In a generated package, a label the product's own BUCK files would write (`//pkg:name`) names the product cell's
    target (`<cell>//pkg:name`). Any other label, and every label outside a generated package, is unchanged."""
    cell = _mounted_cell()
    return cell + label if cell != None and label.startswith("//") else label

def generated_label(label: str) -> str:
    """In a generated package, a label of another generated package of the same grade, written as results write it
    (`//gate-perf:x_perf`), names that package's target (`//grade/<cell>/gate-perf:x_perf`). Unchanged elsewhere."""
    cell = _mounted_cell()
    if cell == None or not label.startswith("//"):
        return label
    return _generated_prefix(cell) + "/" + label[2:]

def label_text(label: Label, product_cell: str, root: str) -> str:
    """How a result names `label` (#361, #362): without a cell in the product's cell (`//pkg:name`); a target of a
    generated package of that cell's grade (`<root>/<product_cell>/...`) as one of the product's packages
    (`//gate-mutants:x`), as before #362; any other with its cell. `root` is `grade_root()` as the macro read it."""
    if label.cell == product_cell:
        return "//{}:{}".format(label.package, label.name)
    text = "{}//{}:{}".format(label.cell, label.package, label.name)
    mount = "{}/{}/".format(root, product_cell)
    if root and text.startswith(mount):
        return "//" + text[len(mount):]
    return text
