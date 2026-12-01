"""The staged graph engine of `rigor grade` (#364, docs/design/grade-graph.md 2.3 and 2.4; docs/grade.md "Engines").

Two rules, used only in the generated packages of a grade (`grade/<cell>/gate-evidence`, `grade/<cell>/gate-judges`,
written by gate/rigor_lib/graph_*.py):

  * `rigor_evidence`: one target of the product in one mode, so that stage E1 builds the evidence of every mode in one
    `buck2 build`. The target is configured to the mode's platform by a transition, which gives it the configuration
    `--target-platforms` would (the same configuration hash, so the same actions, keys and output paths), and its
    `DefaultInfo` (sub-targets included, `[calls]`) is passed on unchanged. Release targets need none: E1 runs with
    `--target-platforms toolchains//:linux_release` and names them directly.
  * `rigor_judge`: one gate's judge as an action (stage J1). Its inputs are the judge's `rigor_py_closure` and the
    files of its manifest, every one a source file of the package (`files`: a path in the action's input directory to a
    file the driver wrote, named by its sha256) or a directory of the closure (`third_party`, the lists the closure
    declares as resources). The manifest names each role by that path, relative to the input directory, so the action
    key holds exactly what the judge reads: its code, the bytes of every input file, the worker image (platform
    property), and nothing of the grade's paths. The action always writes `judgement.json`:
    `{"outcome": "result" | "not-run" | "error", ...}` (`judge_io.action`); only an import failure or a crash of the
    interpreter fails it.
"""

load("@gate//rules:rigor_py.bzl", "RigorPyClosureInfo")

def _pick(platform: PlatformInfo, refs: struct) -> PlatformInfo:
    # Whatever the incoming `platform`, the evidence is built in the mode's own.
    return refs.target[PlatformInfo]

to_linux_san = transition(impl = _pick, refs = {"target": "toolchains//:linux_san"})
to_linux_msan = transition(impl = _pick, refs = {"target": "toolchains//:linux_msan"})
to_linux_tsan = transition(impl = _pick, refs = {"target": "toolchains//:linux_tsan"})
to_android_release = transition(impl = _pick, refs = {"target": "toolchains//:android_release"})

def _forward(ctx: AnalysisContext) -> list[Provider]:
    return [ctx.attrs.actual[DefaultInfo]]

_evidence_san = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_san)})
_evidence_msan = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_msan)})
_evidence_tsan = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_linux_tsan)})
_evidence_android = rule(impl = _forward, attrs = {"actual": attrs.transition_dep(cfg = to_android_release)})

_EVIDENCE = {
    "android_release": _evidence_android,
    "linux_msan": _evidence_msan,
    "linux_san": _evidence_san,
    "linux_tsan": _evidence_tsan,
}

def rigor_evidence(name: str, platform: str, actual: str):
    """`actual` built in `toolchains//:<platform>` (one of `linux_san`, `linux_msan`, `linux_tsan`, `android_release`)."""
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
    layout = dict(ctx.attrs.files)
    if ctx.attrs.empty_dirs:
        empty = ctx.actions.copied_dir("empty", {})
        for path in ctx.attrs.empty_dirs:
            layout[path] = empty
    if ctx.attrs.third_party:
        layout[ctx.attrs.third_party] = closure.tree.project("third_party")
    inputs = ctx.actions.copied_dir("inputs", layout)
    manifest = ctx.actions.write_json("manifest.json", {"gate": ctx.attrs.gate, "inputs": ctx.attrs.roles, "schema": 1})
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
            "--inputs",
            manifest,
            "--root",
            inputs,
            "--out",
            judgement.as_output(),
            [cmd_args("--output", cmd_args(outputs[name].as_output(), format = name + "={}")) for name in sorted(outputs)],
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
        "closure": attrs.dep(providers = [RigorPyClosureInfo]),
        "empty_dirs": attrs.list(attrs.string(), default = []),
        "files": attrs.dict(attrs.string(), attrs.source(), default = {}),
        "gate": attrs.string(),
        "outputs": attrs.list(attrs.string(), default = []),
        "roles": attrs.dict(attrs.string(), attrs.option(attrs.string())),
        "third_party": attrs.option(attrs.string(), default = None),
    },
)
