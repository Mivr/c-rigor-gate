"""The gate's own programs as tools of its rules, and all of them in one directory.

A tool is compiled from its sources, except in a grading tree. There the driver has built it before and wrote it beside its other
inputs, and the generated `.buckconfig` names that package (`[rigor] tools`). Compiling them in every tree costs about 0.5 s of cache lookups.
The generated `.buckconfig` is the tree's root configuration, so nothing of a product can name another package.
"""

TOOLS = {
    "bin2c": "//native/generate:bin2c",
    "enum2c": "//native/generate:enum2c",
    "fuzz_supervise": "//native/fuzz:fuzz_supervise",
    "mutate_gen": "//native/mutate:mutate_gen",
    "mutate_tool": "//native/mutate:mutate_tool",
    "po2c": "//native/generate:po2c",
    "rigor-scan": "//native/scan:rigor-scan",
    "sim_merge": "//native/generate:sim_merge",
}

def _built_before_impl(ctx: AnalysisContext) -> list[Provider]:
    return [DefaultInfo(default_output = ctx.attrs.src), RunInfo(args = cmd_args(ctx.attrs.src))]

_built_before = rule(impl = _built_before_impl, attrs = {"src": attrs.source()})

def gate_tools():
    package = read_root_config("rigor", "tools") or ""
    for name, source in TOOLS.items():
        if package:
            _built_before(name = name, src = "{}:{}".format(package, name), visibility = ["PUBLIC"])
        else:
            native.alias(name = name, actual = source, visibility = ["PUBLIC"])

def _programs_impl(ctx: AnalysisContext) -> list[Provider]:
    files = {name: dep[DefaultInfo].default_outputs[0] for name, dep in ctx.attrs.programs.items()}
    return [DefaultInfo(default_output = ctx.actions.copied_dir("programs", files))]

# What the driver copies into a grading tree: `buck2 build gate//native:programs --out DIR`.
gate_programs = rule(impl = _programs_impl, attrs = {"programs": attrs.dict(attrs.string(), attrs.exec_dep())})
