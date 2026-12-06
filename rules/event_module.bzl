"""`event_glue_gen`: the wiring of an event module and the scans of its catalogs -> its glue (docs/events.md, G4c).

One Buck2 action runs the gate-owned `event_glue` (native/generate). Its inputs are the wiring, as the macro `c_event_module`
(rules/c.bzl) writes it, and the scan of each catalog the module names, from a `c_catalog_unit` of the same mode. The glue lives in
buck-out only; the macro compiles it with the author's sources in one library. Every bad wiring is a build error of this action.
"""

def _glue_impl(ctx: AnalysisContext) -> list[Provider]:
    header = ctx.actions.declare_output(ctx.attrs.stem + "_glue.h")
    source = ctx.actions.declare_output(ctx.attrs.stem + "_glue.c")
    cmd = cmd_args(ctx.attrs._event_glue[RunInfo], "--module", ctx.attrs.module, "--prefix", ctx.attrs.stem, "--header", ctx.attrs.header)
    for include in ctx.attrs.includes:
        cmd.add("--include", include)
    for scan in ctx.attrs.scans:
        cmd.add("--catalog", scan)
    for option in ("state", "scratch"):
        if getattr(ctx.attrs, option):
            cmd.add("--" + option, getattr(ctx.attrs, option))
    for option, values in (("slot", ctx.attrs.slots), ("handle", ctx.attrs.handles), ("selector", ctx.attrs.selectors), ("read", ctx.attrs.reads)):
        for value in values:
            cmd.add("--" + option, value)
    cmd.add("--out-h", header.as_output(), "--out-c", source.as_output())
    ctx.actions.run(cmd, category = "event_glue")
    return [DefaultInfo(
        default_output = source,
        sub_targets = {
            "c": [DefaultInfo(default_output = source)],
            "h": [DefaultInfo(default_output = header)],
        },
    )]

event_glue_gen = rule(
    impl = _glue_impl,
    attrs = {
        "handles": attrs.list(attrs.string(), default = []),
        "header": attrs.string(),
        "includes": attrs.list(attrs.string(), default = []),
        "module": attrs.string(),
        "reads": attrs.list(attrs.string(), default = []),
        "scans": attrs.list(attrs.source(), default = []),
        "scratch": attrs.string(default = ""),
        "selectors": attrs.list(attrs.string(), default = []),
        "slots": attrs.list(attrs.string(), default = []),
        "state": attrs.string(default = ""),
        "stem": attrs.string(),
        "_event_glue": attrs.exec_dep(default = "gate//native:event_glue", providers = [RunInfo]),
    },
)
