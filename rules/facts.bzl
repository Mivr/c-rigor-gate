"""`<name>_facts`: what the compiler and the linker actually saw, as one cacheable JSON file.

`<name>_facts` is built in the release mode, `<name>_facts_san` (same rule, same scanner) in the `san`
mode (T023). Each also carries the called-function set of the preprocessed text as `[calls]`
(`gate/rigor_lib/facts_modes.py`); `rigor facts --modes` compares the two modes. For every source of the target the prelude already produces, with
the very same compile command, the `clang -E` output (`[objects][<unit>][preprocessed]`) and the
release object. A gate-owned Python script (`gate/rigor_lib/cscan.py`) scans the former and lists
the symbols of the latter with the pinned `llvm-nm`. The file is data; `rigor facts` decides.
"""

load("@prelude//cxx:comp_db.bzl", "CxxCompilationDbInfo")
load("@prelude//cxx:preprocessor.bzl", "CPreprocessorInfo")

def _label_text(label: Label, product_cell: str, name: str | None = None) -> str:
    """The label as the scanners take it: without a cell when it is in the product's cell (#361), so it prints as
    `//core:core` whatever the cell is named; `gate//ctest:ctest` for one of the gate's."""
    cell = "" if label.cell == product_cell else label.cell
    return "{}//{}:{}".format(cell, label.package, name if name else label.name)

def _exported_headers(dep: Dependency) -> list[Artifact]:
    """The header files a gate library exports itself (its `headers`), as Buck2 hands them to every dependent (#320)."""
    info = dep.get(CPreprocessorInfo)
    found = []
    if info != None and info.set != None and info.set.value != None:
        for pre in info.set.value:
            found += [header.artifact for header in pre.headers] + pre.raw_headers
    if not found:
        fail("{}: the gate library exports no header, so no include guard can be read (#320)".format(dep.label))
    return found

def _compile_commands(ctx: AnalysisContext) -> dict[str, cmd_args]:
    """{object file name: the command that compiled it, without its output} of the unit (#340), from the compilation database
    the prelude gives every C rule: the toolchain's compiler and flags, the rule's argsfile (with the headers of the deps
    as its inputs), the `pic` flavour's flags where the facts read position-independent objects, the source."""
    db = ctx.attrs.unit.get(CxxCompilationDbInfo)
    if db == None:
        fail("{}: {} has no compilation database, so its units cannot be preprocessed again (#340)".format(
            ctx.label, ctx.attrs.unit.label,
        ))
    flavours = db.toolchain.compiler_flavor_flags or {"pic": ["-fPIC"]}
    flavour = (flavours.get("pic") or []) if ctx.attrs.pic else []
    found = {}
    for src in db.info.values():
        if src.is_header:
            continue
        base = src.src.short_path if src.index == None else "{}_{}".format(src.src.short_path, src.index)
        found["{}.o".format(base)] = cmd_args(
            src.cxx_compile_cmd.base_compile_cmd,
            src.cxx_compile_cmd.argsfile.cmd_form,
            flavour,
            src.args,
        )
    return found

def _inert_run(ctx: AnalysisContext, name: str, preprocessed: Artifact, command: cmd_args, markers: cmd_args) -> Artifact:
    """#340: the unit preprocessed again with the same command, where no product macro expands (`facts_inert.py`)."""
    out = ctx.actions.declare_output("inert/{}.i".format(name))
    cmd = cmd_args(
        "/usr/bin/env",
        "python3",
        "-I",
        "-B",
        ctx.attrs._inert,
        "--cscan",
        ctx.attrs._scanner,
        ctx.attrs._roots[RunInfo],
        "--preprocessed",
        preprocessed,
        "--out",
        out.as_output(),
        markers,
        "--product-cell",
        ctx.attrs.product_cell,
        "--product-root",
        ctx.label.cell_root,
        "--",
        command,
    )
    ctx.actions.run(cmd, category = "c_inert", identifier = name)
    return out

def _facts_impl(ctx: AnalysisContext) -> list[Provider]:
    # The product's cell (#361): the cell of the package whose macro defined this target (`native.get_cell_name()` in
    # rules/c.bzl), which is this target's own. A file of any other cell of the output root is the gate's (`cscan`), so a
    # wrong name here would make product text the gate's: refused.
    product_cell = ctx.attrs.product_cell
    if product_cell != ctx.label.cell:
        fail("{}: product_cell {!r} is not the target's own cell {!r} (#361)".format(ctx.label, product_cell, ctx.label.cell))
    # Headers of the gate's own third-party libraries are not the product's text (T108), like the toolchain's:
    # their materialised tree is `buck-out/<version>/art/<gate cell>/third_party/...`; the scanners match this marker
    # only right after `buck-out/<version>` (T133), never as a fragment deeper in a path.
    vendor = "/art/{}/third_party/".format(ctx.attrs._ctest.label.cell)
    # The gate's own header tree (`gate//rt:require`, T131): `.../<cell>/<package>/__<name>__/...`. A file read from it is
    # the gate's, also when the gate is the root cell (the gate's own selftests), where no cell name tells it apart.
    require = ctx.attrs._require.label
    gate_marker = "/{}/{}/__{}__/".format(require.cell, require.package, require.name)
    # ctest's header tree is the gate's too (its macros, CHECK among them, are reviewed with the gate), by the same computed fact.
    ctest = ctx.attrs._ctest.label
    ctest_marker = "/{}/{}/__{}__/".format(ctest.cell, ctest.package, ctest.name)
    # The checked conversions (`gate//rt:conv`, T069) are the gate's header tree too.
    conv = ctx.attrs._conv.label
    conv_marker = "/{}/{}/__{}__/".format(conv.cell, conv.package, conv.name)
    # The cell Buck resolved the gate's own `gate//rt:require` to (`root` when the gate is the root cell, `gate` in a
    # product grade): the scanners write that target's label as `gate//rt:require` (and `gate//rt:conv`, its sibling in the
    # same package, T069) only when it is in this cell (#317, `cscan.bind_label`), so a product package spelled
    # `//rt:require` or `//rt:conv` stays the product's.
    gate_cell = require.cell
    subs = ctx.attrs.unit[DefaultInfo].sub_targets
    every = subs["objects"][DefaultInfo].sub_targets if "objects" in subs else {}

    # A library has a position-independent twin of each object; the plain one is what gets linked, except in a
    # shared object (`pic`, the Android facts), which only has the position-independent ones: they are named as the plain ones.
    objects = {}
    for name, unit in every.items():
        if ctx.attrs.pic and name.endswith(".pic.o"):
            objects[name[:-len(".pic.o")] + ".o"] = unit
        elif not ctx.attrs.pic and not name.endswith(".pic.o"):
            objects[name] = unit
    expected = len(ctx.attrs.srcs) + len(ctx.attrs.generated)
    if len(objects) != expected:
        fail("{}: expected {} compiled units, the compiler produced {}".format(
            ctx.label, expected, len(objects),
        ))
    facts = ctx.actions.declare_output("facts.json")
    cmd = cmd_args(
        "/usr/bin/env",
        "python3",
        "-I",
        "-B",
        ctx.attrs._scanner,
        "--label",
        _label_text(ctx.label, product_cell, ctx.attrs.facts_name),
        "--kind",
        ctx.attrs.kind,
        "--nm",
        ctx.attrs._nm[RunInfo],
        ctx.attrs._roots[RunInfo],
        "--vendor-marker",
        vendor,
        "--gate-marker",
        gate_marker,
        "--gate-marker",
        ctest_marker,
        "--gate-marker",
        conv_marker,
        "--gate-cell",
        gate_cell,
        "--product-cell",
        product_cell,
        # The directory of that cell as Buck2 renders it for the action (#402): `.`, or `./<cell>` for the product beside a
        # grading tree's scaffold root cell. Buck2 hands the compiler the cell's sources by their path from the project
        # root, and the scanners name them product-relative through the one helper (`cscan.ProductRoot`).
        "--product-root",
        ctx.label.cell_root,
        "--out",
        facts.as_output(),
    )
    # The headers of the same three header trees (#320): a product `#define` of one's include guard is a finding,
    # since it skips the header's text while the include still looks read. Read from the files, never listed by hand.
    for gate_lib in (ctx.attrs._require, ctx.attrs._ctest, ctx.attrs._conv):
        for header in _exported_headers(gate_lib):
            cmd.add("--gate-header", header)
    # #332: a product macro defined before a toolchain or vendored header is included renames that header's text in the
    # `-E` output, so the scanner reads the header's own file: the toolchain's include trees (`toolchains//:system-roots`)
    # and the header trees of the deps (as their dependents' compiles get them) are inputs, at the paths the line
    # markers name. The vendored libraries' reserved prefixes come from their own list, never a copy.
    cmd.add("--reserved-prefixes", ctx.attrs._reserved_prefixes)
    cmd.add(cmd_args(hidden = ctx.attrs._roots[DefaultInfo].other_outputs))
    for dep in ctx.attrs.facts_deps:
        cmd.add("--dep", _label_text(dep.label, product_cell))
        info = dep.get(CPreprocessorInfo)
        if info != None and info.set != None:
            cmd.add(cmd_args(hidden = info.set.project_as_args("args")))
    for lib in ctx.attrs.system_libs:
        cmd.add("--system-lib", lib)
    # #340: a name a toolchain or vendored header builds with `##` is in no header file; each unit is preprocessed a
    # second time with the product's macros inert, and the scanner compares what each header's text spells in both runs.
    commands = _compile_commands(ctx)
    markers = cmd_args("--vendor-marker", vendor, "--gate-marker", gate_marker, "--gate-marker", ctest_marker,
                       "--gate-marker", conv_marker)
    for name in sorted(objects.keys()):
        command = commands.get(name.removeprefix("__objects__/"))
        if command == None:
            fail("{}: no compile command for {} (#340); the compilation database has {}".format(
                ctx.label, name, sorted(commands.keys()),
            ))
        unit = objects[name][DefaultInfo]
        preprocessed = unit.sub_targets["preprocessed"][DefaultInfo].default_outputs[0]
        cmd.add("--unit", name, preprocessed, unit.default_outputs[0])
        cmd.add("--inert", name, _inert_run(ctx, name, preprocessed, command, markers))
    ctx.actions.run(cmd, category = "c_facts")

    # The called-function set per unit, from the same preprocessed text (for the mode comparison).
    calls = ctx.actions.declare_output("calls.json")
    calls_cmd = cmd_args(
        "/usr/bin/env",
        "python3",
        "-I",
        "-B",
        ctx.attrs._modes_scanner,
        "scan",
        "--label",
        _label_text(ctx.label, product_cell, ctx.attrs.facts_name),
        "--cscan",
        ctx.attrs._scanner,
        ctx.attrs._roots[RunInfo],
        "--vendor-marker",
        vendor,
        "--gate-cell",
        gate_cell,
        "--product-cell",
        product_cell,
        "--product-root",
        ctx.label.cell_root,
        "--out",
        calls.as_output(),
    )
    for name in sorted(objects.keys()):
        calls_cmd.add("--unit", name, objects[name][DefaultInfo].sub_targets["preprocessed"][DefaultInfo].default_outputs[0])
    ctx.actions.run(calls_cmd, category = "c_calls")
    return [DefaultInfo(default_output = facts, sub_targets = {"calls": [DefaultInfo(default_output = calls)]})]

_ATTRS = {
    "facts_deps": attrs.list(attrs.dep(), default = []),
    "facts_name": attrs.string(),
    # Names of sources generated by a gate rule (`c_catalog`, T105): compiled and scanned like `srcs`, but
    # they are no file of the package, so `rigor structure` gets none (it reads the `srcs` attribute only).
    "generated": attrs.list(attrs.string(), default = []),
    "kind": attrs.string(),
    "pic": attrs.bool(default = False),
    # The cell of the package whose macro defines the target (`native.get_cell_name()`, rules/c.bzl; #361).
    "product_cell": attrs.string(),
    "srcs": attrs.list(attrs.string(), default = []),
    "system_libs": attrs.list(attrs.string(), default = []),
    "unit": attrs.dep(),
    "_conv": attrs.dep(default = "gate//rt:conv"),
    "_ctest": attrs.dep(default = "gate//ctest:ctest"),
    "_inert": attrs.source(default = "gate//gate/rigor_lib:facts_inert.py"),
    "_modes_scanner": attrs.source(default = "gate//gate/rigor_lib:facts_modes.py"),
    "_require": attrs.dep(default = "gate//rt:require"),
    "_reserved_prefixes": attrs.source(default = "gate//third_party:RESERVED_PREFIXES"),
    "_nm": attrs.exec_dep(default = "toolchains//:llvm-nm", providers = [RunInfo]),
    "_roots": attrs.exec_dep(default = "toolchains//:system-roots", providers = [RunInfo]),
    "_scanner": attrs.source(default = "gate//gate/rigor_lib:cscan.py"),
}

c_facts = rule(impl = _facts_impl, attrs = _ATTRS)

# The same rule under another name for the `san` twin: `kind(c_facts, //...)` (what `rigor grade` builds,
# in the release platform) must not pick the san targets up, and a regex `c_facts` does not match this name.
c_san_facts = rule(impl = _facts_impl, attrs = _ATTRS)

# The Android twin (T-G2): the facts of a `c_android_so`, read from the android mode's own objects (the NDK's clang
# and headers, aarch64 objects listed by the same llvm-nm), with the NDK's header directories as the system roots.
# Its name matches neither `c_facts` nor `c_san_facts`, so `kind(c_facts, //...)` in a Linux grade never selects it.
_ANDROID_ATTRS = dict(_ATTRS)
_ANDROID_ATTRS["pic"] = attrs.bool(default = True)
_ANDROID_ATTRS["_roots"] = attrs.exec_dep(default = "toolchains//:ndk-system-roots", providers = [RunInfo])

c_android_facts = rule(impl = _facts_impl, attrs = _ANDROID_ATTRS)

# The msan and tsan twins (T138), for the `mode-divergence` gate: `__has_feature(memory_sanitizer)` and
# `__has_feature(thread_sanitizer)` code is in these compiles only.
c_msan_facts = rule(impl = _facts_impl, attrs = _ATTRS)

c_tsan_facts = rule(impl = _facts_impl, attrs = _ATTRS)
