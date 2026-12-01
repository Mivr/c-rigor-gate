"""The module graph of the gate's Python library (#360, docs/rigor-py.md).

`rigor_py`: one module (or one import cycle) of a Python package, with the modules it imports (`deps`) and the gate
files it opens (`resources`). `tools/pydeps.py --check` requires `deps` to equal the imports.
`rigor_resource`: gate files a module opens, laid out at their path in the cell.
`rigor_py_closure`: the closure of an entry module as one directory, which is the whole input set of the action that
imports it on RE. A module left out of the closure is an `ImportError` there, never a stale hit.
"""

RigorPyInfo = provider(fields = {
    "files": dict[str, Artifact],
    "modules": list[str],
    "root": str,
})

RigorPyClosureInfo = provider(fields = {
    "manifest": Artifact,
    "modules": list[str],
    "root": str,
    "tree": Artifact,
})

_IMPORT = "\n".join([
    "import sys",
    "sys.path[:0] = [sys.argv[1]]",
    "try:",
    "    for name in sys.argv[3:]:",
    "        __import__(name)",
    "except ImportError as error:",
    "    sys.exit('ImportError: %s' % error)",
    "package = sys.argv[3].split('.')[0] + '.'",
    "loaded = sorted(name for name in sys.modules if name.startswith(package))",
    "with open(sys.argv[2], 'w') as out:",
    "    out.write(sys.version + '\\n' + '\\n'.join(loaded) + '\\n')",
])

def _placed(ctx: AnalysisContext, srcs: list[Artifact]) -> dict[str, Artifact]:
    return {"{}/{}".format(ctx.label.package, src.short_path): src for src in srcs}

def _module_name(package: str, src: Artifact) -> str:
    if not src.short_path.endswith(".py") or "/" in src.short_path:
        fail("{}: a module is a .py file directly in the package".format(src.short_path))
    return "{}.{}".format(package, src.short_path[:-len(".py")])

def _rigor_py_impl(ctx: AnalysisContext) -> list[Provider]:
    files = {}
    for dep in ctx.attrs.deps + ctx.attrs.resources:
        files.update(dep[RigorPyInfo].files)
    files.update(_placed(ctx, [ctx.attrs.init] + ctx.attrs.srcs))
    root, _, package = ctx.label.package.rpartition("/")
    modules = [_module_name(package, src) for src in ctx.attrs.srcs]
    return [DefaultInfo(), RigorPyInfo(files = files, modules = modules, root = root)]

_rigor_py = rule(
    impl = _rigor_py_impl,
    attrs = {
        "deps": attrs.list(attrs.dep(providers = [RigorPyInfo]), default = []),
        "init": attrs.source(),
        "resources": attrs.list(attrs.dep(providers = [RigorPyInfo]), default = []),
        "srcs": attrs.list(attrs.source()),
    },
)

def _rigor_resource_impl(ctx: AnalysisContext) -> list[Provider]:
    return [DefaultInfo(), RigorPyInfo(files = _placed(ctx, ctx.attrs.srcs), modules = [], root = "")]

_rigor_resource = rule(
    impl = _rigor_resource_impl,
    attrs = {"srcs": attrs.list(attrs.source())},
)

def _import_root(tree: Artifact, root: str) -> cmd_args:
    if root:
        return cmd_args(tree, format = "{}/" + root)
    return cmd_args(tree)

def _rigor_py_closure_impl(ctx: AnalysisContext) -> list[Provider]:
    main = ctx.attrs.main[RigorPyInfo]
    tree = ctx.actions.copied_dir("closure", main.files)
    manifest = ctx.actions.write_json("closure.json", sorted(main.files.keys()))
    imported = ctx.actions.declare_output("imported.txt")
    ctx.actions.run(
        cmd_args(
            "/usr/bin/env",
            "python3",
            "-I",
            "-S",
            "-B",
            "-c",
            _IMPORT,
            _import_root(tree, main.root),
            imported.as_output(),
            main.modules,
        ),
        category = "rigor_py_imports",
        identifier = ctx.label.name,
    )
    return [
        DefaultInfo(
            default_output = imported,
            other_outputs = [tree, manifest],
            sub_targets = {
                "manifest": [DefaultInfo(default_output = manifest)],
                "tree": [DefaultInfo(default_output = tree)],
            },
        ),
        RigorPyClosureInfo(manifest = manifest, modules = main.modules, root = main.root, tree = tree),
    ]

_rigor_py_closure = rule(
    impl = _rigor_py_closure_impl,
    attrs = {"main": attrs.dep(providers = [RigorPyInfo])},
)

def rigor_py(name: str, srcs: list[str] | None = None, deps: list[str] = [], resources: list[str] = []):
    _rigor_py(
        name = name,
        srcs = srcs or [name + ".py"],
        init = "__init__.py",
        deps = deps,
        resources = resources,
        visibility = ["PUBLIC"],
    )

def rigor_resource(name: str, srcs: list[str]):
    _rigor_resource(name = name, srcs = srcs, visibility = ["PUBLIC"])

def rigor_py_closure(name: str, main: str):
    _rigor_py_closure(name = name, main = main, visibility = ["PUBLIC"])
