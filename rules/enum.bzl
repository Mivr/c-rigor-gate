"""`c_enum_gen`: an enum's names and values -> the C header and source of the enum and its decoder (T069).

One Buck2 action runs the gate-owned, stdlib-only `gate/rigor_lib/enum2c.py` (`python3 -I -B`, like the catalog
generator `po2c.py`). Its output is a pure function of the inputs. The generated files live in buck-out only; the macro
`c_enum` (rules/c.bzl) compiles them as a `c_library`. Every bad input is a build error of this action.
"""

def _enum_impl(ctx: AnalysisContext) -> list[Provider]:
    header = ctx.actions.declare_output(ctx.attrs.stem + ".h")
    source = ctx.actions.declare_output(ctx.attrs.stem + ".c")
    cmd = cmd_args(
        "/usr/bin/env",
        "python3",
        "-I",
        "-B",
        ctx.attrs._enum2c,
        "--symbol",
        ctx.attrs.symbol,
        "--header",
        ctx.attrs.header,
    )
    for value in ctx.attrs.values:
        cmd.add("--value", value)
    cmd.add("--out-h", header.as_output(), "--out-c", source.as_output())
    ctx.actions.run(cmd, category = "enum2c")
    return [DefaultInfo(
        default_output = source,
        sub_targets = {
            "c": [DefaultInfo(default_output = source)],
            "h": [DefaultInfo(default_output = header)],
        },
    )]

c_enum_gen = rule(
    impl = _enum_impl,
    attrs = {
        "header": attrs.string(),
        "stem": attrs.string(),
        "symbol": attrs.string(),
        # `NAME=VALUE`, in declaration order (a list keeps the order the product wrote).
        "values": attrs.list(attrs.string()),
        "_enum2c": attrs.source(default = "gate//gate/rigor_lib:enum2c.py"),
    },
)
