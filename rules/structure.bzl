"""`c_structure`: the structure facts of one C module (T011), one cacheable Buck2 action per source.

For every source of the module, `structure_scan unit` runs the pinned clang with the module's exact compile
command (the argsfile Buck2 itself uses) and `-Xclang -ast-dump=json -fsyntax-only -H`, and reduces the JSON
AST to facts: functions with their extents, parameters, nesting, cyclomatic count and calls; files with their
line counts. One more action joins the units into `structure.json`; it also reads every source and header the module
declares and refuses a GNU line marker in any of them (#331), whatever build mode includes the file. The file is data;
`rigor structure` decides.

Headers of the gate's own third-party libraries (`buck-out/<version>/art/<gate cell>/third_party/`, T133) and of the toolchain are not the
product's: neither their files nor their functions are reported. The header trees of the gate's own libraries (`rt:require`,
`rt:conv`, `ctest`) are named to the scanner too (`--gate-marker`, as rules/facts.bzl does for cscan): a cast written there is
the gate's (T069, the checked conversions), which the scanner tells apart by where the compiler read the file.

Only the source being scanned and the module's headers are inputs of its action, as in the real compile, so an
`#include` of another `.c` file fails here exactly as it fails in the real build.

    c_structure(name = "core_structure", module = ":core", deps = [":json"], kind = "c_library")

The sources and headers are the module's own (#362): every module macro of rules/c.bzl defines `<name>_csrc`, whose
`CSources` holds the files it was given, and `c_structure` reads them from there (`sources`). The sources are checked
against the objects the module compiles (a missing or extra source fails the build). The grading driver writes the
targets into a generated package of the scaffold cell (rules/grade_packages.bzl), never into the product's packages.
"""

load("@prelude//cxx:cxx_toolchain_types.bzl", "CxxToolchainInfo")
load("@gate//rules:grade_packages.bzl", "product_label")

# The source files and headers of one module, exactly as its macro was given them (#362): what `c_structure` scans. `generated`:
# the names of the sources a gate rule writes into the module (the glue of a `c_event_module`), which it compiles and nobody scans.
# `contract`: the product-relative paths of the headers of an event contract (docs/events.md, G4d). When it is set, the scanner
# reports every use of them that the contract does not allow (`raw-contract-call`), in every file of the module's units but the
# contract's, the toolchain's, the gate's and `glue`: the product-relative path of the glue header the gate writes.
CSources = provider(fields = ["srcs", "headers", "generated", "contract", "glue", "scanned"])

def _csrc_impl(ctx: AnalysisContext) -> list[Provider]:
    return [DefaultInfo(), CSources(srcs = ctx.attrs.srcs, headers = ctx.attrs.headers, generated = ctx.attrs.generated, contract = ctx.attrs.contract, glue = ctx.attrs.glue, scanned = ctx.attrs.scanned)]

csrc = rule(
    impl = _csrc_impl,
    attrs = {
        "contract": attrs.list(attrs.string(), default = []),
        "generated": attrs.list(attrs.string(), default = []),
        "glue": attrs.list(attrs.string(), default = []),
        "headers": attrs.list(attrs.source(), default = []),
        "scanned": attrs.list(attrs.source(), default = []),
        "srcs": attrs.list(attrs.source(), default = []),
    },
)

def _label_text(label: Label, product_cell: str, name: str = "") -> str:
    """The label as the scanner takes it: without a cell when it is in the product's cell (#361, as rules/facts.bzl)."""
    cell = "" if label.cell == product_cell else label.cell
    return "{}//{}:{}".format(cell, label.package, name if name else label.name)

def _objects(dep: Dependency, pic: bool = False) -> dict[str, Artifact]:
    """The plain objects of a library; a shared object (`pic`) only has the position-independent ones, named as plain."""
    subs = dep[DefaultInfo].sub_targets
    if "objects" not in subs:
        fail("{}: no [objects] sub-target".format(dep.label))
    every = subs["objects"][DefaultInfo].sub_targets
    if pic:
        return {name[:-len(".pic.o")] + ".o": unit[DefaultInfo].default_outputs[0] for name, unit in every.items() if name.endswith(".pic.o")}
    return {name: unit[DefaultInfo].default_outputs[0] for name, unit in every.items() if not name.endswith(".pic.o")}

def _without_sources(ctx) -> dict[str, bool]:
    return {str(dep.label.raw_target()).removesuffix("_csrc"): True for dep in ctx.attrs.dep_sources if not dep[CSources].srcs and not dep[CSources].scanned}

def _compile_prefix(ctx, headers, toolchain):
    info = ctx.attrs.module[DefaultInfo].sub_targets["argsfiles"][DefaultInfo]
    argsfile = None
    for item in info.other_outputs:
        if type(item) == "Artifact" and item.basename.endswith(".cxx_compile_argsfile") and (ctx.attrs.pic or ".pic." not in item.basename):
            argsfile = item
    if argsfile == None:
        fail("{}: no compile argsfile found".format(ctx.attrs.module.label))
    return cmd_args(
        toolchain.c_compiler_info.compiler,
        cmd_args(argsfile, format = "@{}"),
        [cmd_args("-iquote", cmd_args(f, parent = 1)) for f in headers],
        hidden = info.other_outputs + headers,
    )

def _contract_options(sources) -> cmd_args:
    """`--contract` per contract header and `--glue` per glue header, only for a module with a contract."""
    contract = sources.contract or []
    options = cmd_args()
    for path in contract:
        options.add("--contract", path)
    for header in ((sources.glue or []) if contract else []):
        options.add("--glue", header)
    return options

def _structure_impl(ctx: AnalysisContext) -> list[Provider]:
    sources = ctx.attrs.sources[CSources]
    srcs = sorted(sources.srcs, key = lambda s: s.short_path)
    scanned = list(sources.scanned or [])
    if len(srcs) == 0 and len(scanned) == 0:
        fail("{}: the module has no sources".format(ctx.label))
    generated = [name + ".o" for name in (sources.generated or [])]
    objects = {name: unit for name, unit in _objects(ctx.attrs.module, ctx.attrs.pic).items() if name not in generated}
    wanted = sorted([s.short_path + ".o" for s in srcs])
    if sorted(objects.keys()) != wanted:
        fail("{}: srcs {} do not match the objects the module compiles {}".format(ctx.label, wanted, sorted(objects.keys())))
    toolchain = ctx.attrs._toolchain[CxxToolchainInfo]
    prefix = _compile_prefix(ctx, sources.headers, toolchain)
    # The product's cell (#361) is the module's: wherever this target is written (the grading driver writes it), what it
    # scans is the module's text, and a file of another cell of the output root is the gate's.
    product_cell = ctx.attrs.module.label.cell
    label = _label_text(ctx.attrs.module.label, product_cell, ctx.attrs.facts_name)
    # The gate's own header trees (`gate//rt:require`, which holds `rt/platform.h`, ctest, and `gate//rt:conv`, the checked
    # conversions of T069): a file read from them is the gate's, not the product's, also when the gate is the root cell
    # (T047; the same computed markers as facts.bzl). A cast written there is the gate's.
    require = ctx.attrs._require.label
    ctest = ctx.attrs._ctest.label
    conv = ctx.attrs._conv.label
    gate_markers = [
        "/{}/{}/__{}__/".format(require.cell, require.package, require.name),
        "/{}/{}/__{}__/".format(ctest.cell, ctest.package, ctest.name),
        "/{}/{}/__{}__/".format(conv.cell, conv.package, conv.name),
    ]
    units = []
    for src, generated_unit in [(src, False) for src in srcs] + [(src, True) for src in scanned]:
        out = ctx.actions.declare_output("unit/{}.json".format(src.short_path))
        ctx.actions.run(
            cmd_args(
                ctx.attrs._scan[RunInfo],
                "structure_scan",
                "unit",
                "--label",
                label,
                "--src",
                src,
                "--out",
                out.as_output(),
                ctx.attrs._roots[RunInfo],
                "--vendor-marker",
                "/art/{}/third_party/".format(ctx.attrs._ctest.label.cell),
                "--gate-marker",
                gate_markers[0],
                "--gate-marker",
                gate_markers[1],
                "--gate-marker",
                gate_markers[2],
                "--cscan",
                "unread",
                "--product-cell",
                product_cell,
                # The module's cell directory as Buck2 renders it (#402): the scanner names its sources product-relative.
                "--product-root",
                ctx.attrs.module.label.cell_root,
                cmd_args("--only-facts", "linked") if generated_unit else _contract_options(sources),
                "--",
                prefix,
                cmd_args("-DRIGOR_SCAN_TYPES") if generated_unit else cmd_args(),
            ),
            category = "c_structure_unit",
            identifier = src.short_path,
        )
        units.append(out)
    result = ctx.actions.declare_output("structure.json")
    join = cmd_args(
        ctx.attrs._scan[RunInfo],
        "structure_scan",
        "combine",
        "--cscan",
        "unread",
        # The cell Buck resolved the gate's own targets to (#317): the scanner writes `gate//rt:require` and
        # `gate//rt:conv` only for a dep in that cell, so a product package spelled `//rt:require` or `//rt:conv` stays the
        # product's.
        "--gate-cell",
        ctx.attrs._require.label.cell,
        "--product-cell",
        product_cell,
        "--product-root",
        ctx.attrs.module.label.cell_root,
        "--label",
        label,
        "--kind",
        ctx.attrs.kind,
        "--out",
        result.as_output(),
    )
    empty = _without_sources(ctx)
    for dep in ctx.attrs.deps:
        if str(dep.label.raw_target()) in empty or dep.label.cell not in [product_cell, ctx.attrs._ctest.label.cell]:
            continue
        join.add("--dep", _label_text(dep.label, product_cell))
    for src in srcs + scanned:
        join.add("--src", src)
    for declared in srcs + sources.headers + scanned:
        join.add("--declared", declared)
    join.add(units)
    ctx.actions.run(join, category = "c_structure")
    return [DefaultInfo(default_output = result)]

_ATTRS = {
    "dep_sources": attrs.list(attrs.dep(providers = [CSources]), default = []),
    "deps": attrs.list(attrs.dep(), default = []),
    "facts_name": attrs.string(default = ""),
    "kind": attrs.string(),
    "module": attrs.dep(),
    "pic": attrs.bool(default = False),
    "sources": attrs.dep(providers = [CSources]),
    "_conv": attrs.dep(default = "gate//rt:conv"),
    "_ctest": attrs.dep(default = "gate//ctest:ctest"),
    "_require": attrs.dep(default = "gate//rt:require"),
    "_roots": attrs.exec_dep(default = "toolchains//:system-roots", providers = [RunInfo]),
    "_scan": attrs.exec_dep(default = "gate//native:rigor-scan", providers = [RunInfo]),
    "_toolchain": attrs.toolchain_dep(default = "toolchains//:cxx", providers = [CxxToolchainInfo]),
}

c_structure_rule = rule(impl = _structure_impl, attrs = _ATTRS)

# The Android twin (a `c_android_so`): the NDK's clang (the `cxx` toolchain of the android mode), the NDK's header
# directories as the system roots, and the position-independent objects a shared object has.
_ANDROID_ATTRS = dict(_ATTRS)
_ANDROID_ATTRS["pic"] = attrs.bool(default = True)
_ANDROID_ATTRS["_roots"] = attrs.exec_dep(default = "toolchains//:ndk-system-roots", providers = [RunInfo])

c_android_structure_rule = rule(impl = _structure_impl, attrs = _ANDROID_ATTRS)

def _sources(module, facts_name):
    """The `<name>_csrc` target of a module: beside its unit, named after the module (`facts_name`, when the unit is a
    `<name>__facts_unit` or `<name>__lib`)."""
    package, _, unit = module.rpartition(":")
    return "{}:{}_csrc".format(package, facts_name if facts_name else unit)

def c_structure(name, module, deps = [], kind = "c_library", facts_name = ""):
    """Structure facts of `module` (a c_library, c_binary, c_test, c_fuzz or c_sim target); release mode only.

    `module` is the unit that compiles the module's sources; `facts_name` is the name the module is known by when it is
    not the unit's (a `c_fuzz` reads a `<name>__facts_unit` library but is `<name>`). In a generated package of a grade,
    `module` and `deps` are written as the product's BUCK files write them (rules/grade_packages.bzl)."""
    if kind not in ["c_library", "c_binary", "c_test", "c_fuzz", "c_sim"]:
        fail("c_structure: bad kind {!r}".format(kind))
    module = product_label(module)
    c_structure_rule(
        name = name,
        module = module,
        sources = _sources(module, facts_name),
        deps = [product_label(d) for d in deps],
        kind = kind,
        facts_name = facts_name,
        target_compatible_with = ["toolchains//:release"],
    )
