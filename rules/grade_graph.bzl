"""The staged graph engine of `rigor grade` (#364, docs/design/grade-graph.md 2.3 and 2.4; docs/grade.md "Engines").

Two rules, used only in the generated packages of a grade (`grade/<cell>/gate-evidence`, `grade/<cell>/gate-judges`,
written by gate/rigor_lib/graph_*.py):

  * `rigor_evidence`: one target of the product in one mode, so that stage E1 builds the evidence of every mode in one
    `buck2 build`. The target is configured to the mode's platform by a transition, which gives it the configuration
    `--target-platforms` would (the same configuration hash, so the same actions, keys and output paths; checked by
    selftest/grade_engine.sh, where a graph grade after an in-process one executes no evidence action), and its
    `DefaultInfo` (sub-targets included, `[calls]`) is passed on unchanged. Release targets need none: E1 runs with
    `--target-platforms toolchains//:linux_release` and names them directly.
  * `rigor_judge`: one gate's judge as an action (stage J1). Its inputs are the judge's `rigor_py_closure`, its layout
    document (`layout`, judge_io.layout_bytes) and every file the document names (`blobs`, source files of the package
    named by their sha256), plus, with `third_party`, the lists the closure declares as resources. The action makes its
    input directory from the document (`judge_io.lay_out`: each file at its path, its digest checked; the empty
    directories; the lists), judges a manifest relative to it and empties it again (it is a declared output, and
    Buck2 cannot hold every name a product file may have), so the key holds exactly what the judge reads: its
    code, the names and bytes of its input files, the worker image (platform property), and nothing of the grade's
    paths. No name of the product is in the BUCK file or in a path Buck2 handles. The action writes `judgement.json`:
    `{"outcome": "result" | "not-run" | "error", ...}` (`judge_io.action`); only a layout that cannot be made, an
    import failure or a crash of the interpreter fails it.
"""

load("@gate//rules:rigor_py.bzl", "RigorPyClosureInfo")

def _pick(platform: PlatformInfo, refs: struct) -> PlatformInfo:
    # Whatever the incoming `platform`, the evidence is built in the mode's own.
    return refs.target[PlatformInfo]

to_linux_san = transition(impl = _pick, refs = {"target": "toolchains//:linux_san"})
to_linux_msan = transition(impl = _pick, refs = {"target": "toolchains//:linux_msan"})
to_linux_tsan = transition(impl = _pick, refs = {"target": "toolchains//:linux_tsan"})
to_android_release = transition(impl = _pick, refs = {"target": "toolchains//:android_release"})
to_linux_fuzz = transition(impl = _pick, refs = {"target": "toolchains//:linux_fuzz"})

def _forward(ctx: AnalysisContext) -> list[Provider]:
    return [ctx.attrs.actual[DefaultInfo]]

_evidence_san = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_san)})
_evidence_msan = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_msan)})
_evidence_tsan = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_tsan)})
_evidence_android = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_android_release)})
_evidence_fuzz = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_fuzz)})

_EVIDENCE = {
    "android_release": _evidence_android,
    "linux_fuzz": _evidence_fuzz,
    "linux_msan": _evidence_msan,
    "linux_san": _evidence_san,
    "linux_tsan": _evidence_tsan,
}

def rigor_evidence(name: str, platform: str, actual: str):
    """`actual` built in `toolchains//:<platform>` (one of `linux_san`, `linux_msan`, `linux_tsan`, `android_release`,
    `linux_fuzz`)."""
    if platform not in _EVIDENCE:
        fail("rigor_evidence: no transition to {}".format(platform))
    _EVIDENCE[platform](name = name, actual = actual)

_ENTRY = "\n".join([
    "import sys",
    "sys.path[:0] = [sys.argv[1]]",
    "__import__(sys.argv[2])",
    "sys.exit(sys.modules['rigor_lib.judge_io'].action(sys.modules[sys.argv[2]], sys.argv[3:]))",
])

def _import_root(tree: Artifact, root: str) -> cmd_args:
    if root:
        return cmd_args(tree, format = "{}/" + root)
    return cmd_args(tree)

def _rigor_judge_impl(ctx: AnalysisContext) -> list[Provider]:
    closure = ctx.attrs.closure[RigorPyClosureInfo]
    if len(closure.modules) != 1:
        fail("{}: a judge closure has one entry module, not {}".format(ctx.label, closure.modules))
    blobs = ctx.actions.copied_dir("blobs", {blob.basename: blob for blob in ctx.attrs.blobs})
    third_party = cmd_args("--third-party", closure.tree.project("third_party")) if ctx.attrs.third_party else []
    inputs = ctx.actions.declare_output("inputs", dir = True)
    judgement = ctx.actions.declare_output("judgement.json")
    outputs = {name: ctx.actions.declare_output("outputs/" + name) for name in ctx.attrs.outputs}
    ctx.actions.run(
        cmd_args(
            "/usr/bin/env",
            "python3",
            "-I",
            "-S",
            "-B",
            "-c",
            _ENTRY,
            _import_root(closure.tree, closure.root),
            closure.modules[0],
            "--layout",
            ctx.attrs.layout,
            "--blobs",
            blobs,
            third_party,
            "--root",
            inputs.as_output(),
            "--out",
            judgement.as_output(),
            [cmd_args("--output", cmd_args(outputs[name].as_output(), format = name + "={}")) for name in sorted(outputs)],
            [cmd_args("--after", cmd_args(ctx.attrs.after[role][DefaultInfo].default_outputs[0], format = role + "={}"))
             for role in sorted(ctx.attrs.after)],
        ),
        category = "rigor_judge",
        identifier = ctx.attrs.gate,
    )
    return [DefaultInfo(
        default_output = judgement,
        sub_targets = {name: [DefaultInfo(default_output = artifact)] for name, artifact in outputs.items()},
    )]

rigor_judge = rule(
    impl = _rigor_judge_impl,
    attrs = {
        "after": attrs.dict(attrs.string(), attrs.dep(), default = {}),
        "blobs": attrs.list(attrs.source(), default = []),
        "closure": attrs.dep(providers = [RigorPyClosureInfo]),
        "gate": attrs.string(),
        "layout": attrs.source(),
        "outputs": attrs.list(attrs.string(), default = []),
        "third_party": attrs.bool(default = False),
    },
)
