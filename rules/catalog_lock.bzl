"""`c_catalog_unit`: the inputs of the catalog judge for one catalog in one build mode (docs/catalog.md, "The wiring").

`rigor grade` writes one target per catalog of the gate's `catalogs.toml` into the generated package `gate-catalogs`
(native/grade/packages.c), and builds it in every graded mode. Two actions:

  * `rigor-scan catalog_scan` reads every `.c` unit of the catalog's target and of the product libraries it depends on, as
    the mode's own compile command preprocesses them (from its compilation database, as the facts read it for #340).
    The product never lists units: they come from its build graph, so a unit the target does not link is never read;
  * `rules/catalog_compile.sh` compiles `rules/catalog_endian.c` and each check file the scan wrote, with the mode's own
    target and no other flag of a toolchain or of the product.

Its outputs are the judge's `scan.json` and `confirm.json` for the mode. A source the target does not compile itself is a
fault of `catalogs.toml`, and fails the analysis.
"""

load("@prelude//cxx:comp_db.bzl", "CxxCompilationDbInfo")
load("@gate//rules:grade_packages.bzl", "product_label")

def _commands(dep: Dependency) -> dict[str, cmd_args]:
    """{source in its package: the command that compiles it} of a C library, from the compilation database the prelude gives
    every C rule (as `rules/facts.bzl` reads it for #340): the mode's compiler and flags, the rule's argsfile with the headers of
    the deps as its inputs, the source."""
    db = dep.get(CxxCompilationDbInfo)
    found = {}
    for src in (db.info.values() if db != None else []):
        if not src.is_header:
            found[src.src.short_path] = cmd_args(src.cxx_compile_cmd.base_compile_cmd, src.cxx_compile_cmd.argsfile.cmd_form, src.args)
    return found

def _source_in_package(ctx: AnalysisContext) -> str:
    """The catalog's source as its target's package names it."""
    package = ctx.attrs.target.label.package
    inside = ctx.attrs.source.removeprefix(package + "/") if package else ctx.attrs.source
    if inside == ctx.attrs.source and package:
        fail("{}: the source {} is not in the package of {}".format(ctx.label, ctx.attrs.source, ctx.attrs.target.label))
    return inside

def _preprocessed(ctx: AnalysisContext, label: str, path: str, command: cmd_args) -> Artifact:
    """The unit as the mode's compile preprocesses it, with its line markers and without the macro definitions."""
    out = ctx.actions.declare_output("units/{}/{}.i".format(label.replace("//", "/").replace(":", "/"), path))
    ctx.actions.run(cmd_args(command, "-E", "-o", out.as_output()), category = "catalog_unit", identifier = "{}/{}".format(label, path))
    return out

def _units(ctx: AnalysisContext) -> list[Artifact]:
    """The units of the target and of every C library of the product it depends on, in label and name order."""
    cell = ctx.attrs.target.label.cell
    own = _commands(ctx.attrs.target)
    if _source_in_package(ctx) not in own:
        fail("{}: {} does not compile {}; it compiles {}".format(ctx.label, ctx.attrs.target.label, ctx.attrs.source, sorted(own.keys())))
    libraries = {str(dep.label.raw_target()): dep for dep in ctx.attrs.units if dep.label.cell == cell}
    units = []
    for label in sorted(libraries.keys()):
        found = _commands(libraries[label])
        units += [_preprocessed(ctx, label, path, found[path]) for path in sorted(found.keys())]
    return units

def _catalog_unit_impl(ctx: AnalysisContext) -> list[Provider]:
    scan = ctx.actions.declare_output("scan.json")
    checks = ctx.actions.declare_output("checks", dir = True)
    confirm = ctx.actions.declare_output("confirm.json")
    cmd = cmd_args(ctx.attrs._scan[RunInfo], "catalog_scan", "--name", ctx.attrs.catalog, "--out", scan.as_output())
    for unit in _units(ctx):
        cmd.add("--in", unit)
    cmd.add("--confirm", checks.as_output())
    ctx.actions.run(cmd_args("/bin/sh", "-c", 'mkdir -p "$1" && shift && exec "$@"', "sh", checks.as_output(), cmd), category = "catalog_scan")
    ctx.actions.run(
        cmd_args(
            "/bin/sh",
            ctx.attrs._compile,
            confirm.as_output(),
            ctx.attrs._endian,
            ctx.attrs.compiler[RunInfo],
            "--",
            checks,
        ),
        category = "catalog_compile",
    )
    return [DefaultInfo(default_outputs = [scan, confirm], sub_targets = {
        "confirm": [DefaultInfo(default_output = confirm)],
        "scan": [DefaultInfo(default_output = scan)],
    })]

_c_catalog_unit = rule(
    impl = _catalog_unit_impl,
    attrs = {
        "catalog": attrs.string(),
        "compiler": attrs.exec_dep(providers = [RunInfo]),
        "source": attrs.string(),
        "target": attrs.dep(),
        "units": attrs.query(),
        "_compile": attrs.source(default = "gate//rules:catalog_compile.sh"),
        "_endian": attrs.source(default = "gate//rules:catalog_endian.c"),
        "_scan": attrs.exec_dep(default = "gate//native:rigor-scan", providers = [RunInfo]),
    },
)

def c_catalog_unit(name, catalog, source, target, visibility = None):
    """One catalog of `catalogs.toml`: `catalog` its name, `source` the unit that defines it, `target` the library that
    compiles that unit, as the gate's file writes them."""
    label = product_label(target)
    _c_catalog_unit(
        name = name,
        catalog = catalog,
        source = source,
        target = label,
        units = "kind('^cxx_library$', deps('{}'))".format(label),
        compiler = select({"toolchains//:android": "toolchains//:ndk-check-cc", "DEFAULT": "toolchains//:check-cc"}),
        visibility = visibility,
    )
