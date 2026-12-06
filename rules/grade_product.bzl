"""What the product's packages hold: the targets of every gate rule, and the layout `mutants` and the witness gates read."""

LIBRARY_KINDS = ["cxx_library", "prebuilt_cxx_library"]
MODULE_KINDS = ["cxx_library", "cxx_binary", "cxx_test", "mutsrc"]
LINKS = ["deps", "exported_deps"]
READ_KINDS = MODULE_KINDS + ["c_android_facts", "c_facts", "ctest_results", "fuzz_run", "sim_run"]
READ = LINKS + ["binary", "facts_deps", "facts_name", "srcs", "real_stack", "system_libs", "test", "threads"]

def attribute(node, name, default = None):
    value = node.get_attr(name) if node.has_attr(name) else None
    return default if value == None else value

def _kind(node):
    return str(node.rule_type).rpartition(":")[2]

def _by_kind(nodes):
    kinds = {}
    for node in nodes:
        kinds.setdefault(_kind(node), {})[str(node.label)] = node
    return kinds

def _selects(nodes):
    """{target: why} where this script would read a `select`. The gate's macros write plain values, and `buckfiles` refuses a `select`
    in a product, so for the other judges such a product does not load."""
    found = {}
    for node in nodes:
        names = [name for name in READ if type(attribute(node, name)).startswith("bxl.Select")] if _kind(node) in READ_KINDS else []
        if names:
            found[str(node.label)] = "a select in " + ", ".join(names)
    return found

def load_product(ctx, cell, packages):
    """`kinds`: {rule: {label: node}}; `broken`: {package or target: why it does not load}; `generated`: the packages the driver wrote."""
    loaded, failed = ctx.lazy.unconfigured_target_nodes_keep_going(cell + "//...").resolve()
    selects = _selects(loaded)
    generated = {package: _by_kind(ctx.unconfigured_targets("project//grade/{}/{}:".format(cell, package))) for package in packages}
    return struct(
        cell = cell,
        kinds = _by_kind([node for node in loaded if str(node.label) not in selects]),
        broken = {str(package): error.message for package, error in failed.items()} | selects,
        generated = generated,
    )

def no_product(cell):
    """Where the driver wants no build: the tree is not whole, or the toolchain is not the pinned one."""
    return struct(cell = cell, kinds = {}, broken = {}, generated = {})

def labels_of(product, kind):
    return sorted(product.kinds.get(kind, {}).keys())

def shown_label(product, label):
    """A label as every result writes it: `root//pkg:name` for the product's, `root//gate-perf:name` for the gate's of this grade."""
    for prefix in [product.cell + "//", "project//grade/{}/".format(product.cell)]:
        if label.startswith(prefix):
            return "root//" + label[len(prefix):]
    return label

def module_label(product, label):
    """As the facts and the policy write it: `//pkg:name`; a label of another cell keeps its cell."""
    return shown_label(product, label).removeprefix("root")

def _links(product, node):
    return [module_label(product, str(dep)) for name in LINKS for dep in attribute(node, name, [])]

def _external(ctx, links):
    """{label: its links} of every library of another cell that the product reaches."""
    found, asked = {}, {}
    pending = [dep for deps in links.values() for dep in deps if not dep.startswith("//")]
    for _ in range(1000):
        pending = [dep for dep in {dep: True for dep in pending}.keys() if dep not in asked]
        if not pending:
            return found
        asked.update({dep: True for dep in pending})
        nodes = ctx.lazy.join_all([ctx.lazy.unconfigured_target_node(dep).catch() for dep in pending]).resolve()
        libraries = {dep: node.unwrap() for dep, node in zip(pending, nodes) if node.is_ok() and _kind(node.unwrap()) in LIBRARY_KINDS}
        found.update({dep: [str(link) for name in LINKS for link in attribute(node, name, [])] for dep, node in libraries.items()})
        pending = [link for dep in libraries for link in found[dep]]
    fail("the links of the product's libraries do not end")

def read_layout(ctx, product, apart, with_perf):
    """The layout of the mutants plan: `apart` are the integration and simulation tests, `with_perf` adds the binaries of `gate-perf`.
    None, which no judge takes, when it would not be whole: a package does not load, or a raw rule gives results of what is no test."""
    nodes = {}
    for kinds in [product.kinds] + ([product.generated["gate-perf"]] if with_perf and "gate-perf" in product.generated else []):
        for kind in MODULE_KINDS:
            nodes.update({module_label(product, label): (kind, node) for label, node in kinds.get(kind, {}).items()})
    behind = {module_label(product, str(node.get_attr("binary"))): True for kind in ["fuzz_run", "sim_run"] for node in product.kinds.get(kind, {}).values()}
    tests = {module_label(product, str(node.get_attr("test"))): True for node in product.kinds.get("ctest_results", {}).values()}
    if product.broken or [label for label in tests if label not in nodes]:
        return None
    libraries = [label for label in nodes if label + "_mutsrc" in nodes]
    binaries = [label for label, (kind, _) in nodes.items() if kind == "cxx_binary" and label not in behind]
    ours = {label: _links(product, nodes[label][1]) for label in {label: True for label in libraries + binaries + tests.keys()}}
    external = _external(ctx, {label: _links(product, node) for label, (_, node) in nodes.items()})
    return {
        "apart": sorted([label for label in apart if label in tests]),
        "binaries": sorted(binaries),
        "deps": {label: [dep for dep in links if dep.startswith("//")] for label, links in ours.items()},
        "external": sorted(external.keys()),
        "libs": sorted(libraries),
        "links": ours | external,
        "sourceless": sorted([label for label in libraries if not attribute(nodes[label + "_mutsrc"][1], "srcs", [])]),
        "tests": sorted(tests.keys()),
    }
