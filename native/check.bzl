"""`check`: run a built binary with arguments in an action; its stdout is the output, a non-zero exit fails the build."""

def _check_impl(ctx: AnalysisContext) -> list[Provider]:
    log = ctx.actions.declare_output(ctx.label.name + ".log")
    script = ctx.actions.write("run.sh", ['set -eu', 'out="$1"; shift', '"$@" > "$out"'], is_executable = True)
    ctx.actions.run(
        cmd_args("/bin/sh", script, log.as_output(), ctx.attrs.binary[RunInfo], ctx.attrs.args, hidden = ctx.attrs.data),
        category = "check",
        identifier = ctx.label.name,
    )
    return [DefaultInfo(default_output = log)]

check = rule(
    impl = _check_impl,
    attrs = {
        "args": attrs.list(attrs.arg(), default = []),
        "binary": attrs.dep(providers = [RunInfo]),
        "data": attrs.list(attrs.source(), default = []),
    },
)

def _script_check_impl(ctx: AnalysisContext) -> list[Provider]:
    log = ctx.actions.declare_output(ctx.label.name + ".log")
    programs = ctx.actions.symlinked_dir("programs", {name: dep[DefaultInfo].default_outputs[0] for name, dep in ctx.attrs.programs.items()})
    script = ctx.actions.write("run.sh", ['set -eu', 'out="$1"; shift', 'export TMPDIR="$(dirname "$out")"', '"$@" > "$out" || { cat "$out" >&2; exit 1; }'], is_executable = True)
    ctx.actions.run(
        cmd_args("/bin/sh", script, log.as_output(), ctx.attrs.script, programs, ctx.attrs.args, hidden = ctx.attrs.data),
        category = "script_check",
        identifier = ctx.label.name,
    )
    return [DefaultInfo(default_output = log)]

# A script of this repository, called with a directory of the programs it tests, and then `args`, which are files.
script_check = rule(
    impl = _script_check_impl,
    attrs = {
        "args": attrs.list(attrs.source(), default = []),
        "data": attrs.list(attrs.source(allow_directory = True), default = []),
        "programs": attrs.dict(key = attrs.string(), value = attrs.dep(providers = [RunInfo])),
        "script": attrs.source(),
    },
)
