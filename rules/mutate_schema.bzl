"""`c_mutants_schema`: the one-binary (schema) mutation engine, beside `c_mutants` (T124, T142; P003 section 5).

Steps 1 to 3b of `rules/mutate.bzl` are shared with v1 (the mutant lists, the standalone compile of every mutant at
`-O2`, the `-O0` compile of the candidates for equivalent/duplicate): they decide which mutants v1 would run. Then,
instead of relinking every test with every mutated object and running each in a fresh process:

  4a  per source with such mutants: ONE schema compile (`schema.py generate`): the module's exact command, every
      schema-eligible mutant switchable at run time, the offenders of a failing schema found by bisection;
  4b  per test: ONE link of the test against the schema objects and the runtime (`mutate/schema/schema_rt.c`,
      `-Wl,--wrap=main`);
  4c  per test: ONE `reach` action: the unmutated run, which must reproduce the v1 baseline, and the sites it executed;
  4d  `schema_kill`: one action per batch of mutants and group of tests, v1's batches (`_batches`, `batch` = 16) and
      v1's groups (`_test_groups`: the module's own tests together, the others in groups of 16), chained from group
      to group by the kills so far, as v1 chains its `--prior` records. In the action each test binary is started
      once, and only if its reach run executed the site of a mutant that is still open: it runs unmutated (reach
      and the CPU limit of this action), then forks one child per mutant that is still open and that the test
      reaches. Stop at the first failed check, with v1's meaning;
  4e  `confirm` (the v1 path, unchanged: `tool.py linkrun-batch` with the standalone objects, v1's batches, groups and
      stop rule) for the mutants the schema did not settle: by default (`confirm = "limit-final"`, T143) every v1-run
      mutant that no schema run killed by a failed check or stopped at a limit (not in a schema, unreached, survived,
      or only crashed);
  5   one `report.json` ({"engine": "schema"}: `mutate/schema/schema_compare.py collect`) and, as the sub-target
      `[timing]`, the times of the schema runs (measurements only; no record holds a time).

Nothing here decides a verdict, and nothing in `rigor grade` uses it. Compare with the v1 report of the same module
by `schema_compare.py compare`. docs/mutate-schema.md has the design.
"""

load("@prelude//cxx:cxx_toolchain_types.bzl", "CxxToolchainInfo")
load("@gate//rules:mutate.bzl", "MutSources", "mutate_helpers")

_H = mutate_helpers

def _declared(cfg, outputs):
    return [outputs[cfg.report].as_output(), outputs[cfg.timing].as_output()]

def _s1(dctx, artifacts, outputs, cfg):
    """Compile every mutant standalone, as v1's `_stage1`."""
    actions = dctx.actions
    compiled = {}
    ordered = []
    specs = {}
    function_of = {}
    for rel in sorted(cfg.gens.keys()):
        compiled[rel] = {}
        for mutant in artifacts[cfg.gens[rel]].read_json()["mutants"]:
            mid = mutant["id"]
            if mid in compiled[rel]:
                fail("duplicate mutant id {} in {}".format(mid, rel))
            compiled[rel][mid] = None
            specs[(rel, mid)] = {
                "begin": mutant["begin_offset"],
                "end": mutant["end_offset"],
                "original": mutant["original"],
                "replacement": mutant["replacement"],
            }
            function_of[(rel, mid)] = mutant["function"]
            ordered.append((rel, mid))
    for batch in _H.batches(_H.batch_order(ordered, function_of), function_of, cfg.batch):
        for item, pair in _H.compile_batch(cfg, actions, batch, specs, "mutant/{}/{}".format(batch[0][0], batch[0][1])).items():
            compiled[item[0]][item[1]] = pair
    infos = [compiled[rel][mid][1] for rel, mid in ordered] + [cfg.base_info[r] for r in sorted(cfg.base_info.keys())]
    actions.dynamic_output(
        dynamic = infos,
        inputs = [],
        outputs = _declared(cfg, outputs),
        f = lambda d, a, o: _s2(d, a, o, cfg, compiled, ordered, specs, function_of),
    )

def _s2(dctx, artifacts, outputs, cfg, compiled, ordered, specs, function_of):
    """The -O0 compile of the candidates for equivalent/duplicate, as v1's `_stage2`."""
    actions = dctx.actions
    baseline_hash = {r: artifacts[cfg.base_info[r]].read_json()["hash"] for r in cfg.base_info}
    results = {}
    count = {}
    for rel, mid in ordered:
        result = artifacts[compiled[rel][mid][1]].read_json()
        results[(rel, mid)] = result
        if result["status"] == "ok":
            count[(rel, result["hash"])] = count.get((rel, result["hash"]), 0) + 1
    o0 = {}
    candidates = [
        (rel, mid)
        for rel, mid in ordered
        if results[(rel, mid)]["status"] == "ok" and (results[(rel, mid)]["hash"] == baseline_hash[rel] or count[(rel, results[(rel, mid)]["hash"])] > 1)
    ]
    for batch in _H.batches(_H.batch_order(candidates, function_of), function_of, cfg.batch):
        o0.update(_H.compile_batch(cfg, actions, batch, specs, "o0/mutant/{}/{}".format(batch[0][0], batch[0][1]), ["-O0"]))
    watched = [info for _, info in o0.values()] + [cfg.base_info_o0[r] for r in sorted(cfg.base_info_o0.keys())]
    actions.dynamic_output(
        dynamic = watched,
        inputs = [],
        outputs = _declared(cfg, outputs),
        f = lambda d, a, o: _s3(d, a, o, cfg, compiled, ordered, results, baseline_hash, o0, function_of),
    )

# Which v1-run mutants go through the v1 path (4e), by the state the schema runs left them in (`schema_run.py`):
# the listed states are settled by the schema. A mutant that is in no schema is always confirmed (except "none").
# "limit-final" (T143, the default; owner decision 2026-11-28): as "crashes", except that a mutant with a run stopped
# at a limit is settled by the schema (`killed-limit`).
_SETTLED = {
    "limit-final": ["assert", "limit"],
    "crashes": ["assert"],
    "survivors": ["assert", "limit", "crash"],
    "none": ["assert", "limit", "crash", "pass"],
}

def _live(artifacts, cfg, compiled, ordered, results, baseline_hash, o0):
    """The mutants v1 runs, in list order, and the object v1 runs each with ({(rel, id): object}): v1's `_stage3`
    decision, nothing else of it (the -O0 object for a mutant the optimiser folded at -O2)."""
    base_o0 = {r: artifacts[cfg.base_info_o0[r]].read_json()["hash"] for r in cfg.base_info_o0}
    seen = {}
    pairs = {(rel, baseline_hash[rel], base_o0[rel]): "baseline" for rel in cfg.base_info}
    run_objs = {}
    for rel, mid in ordered:
        result = results[(rel, mid)]
        runs = False
        run_obj = compiled[rel][mid][0]
        if result["status"] == "ok":
            folded = result["hash"] == baseline_hash[rel] or (rel, result["hash"]) in seen
            if (rel, mid) in o0:
                low = artifacts[o0[(rel, mid)][1]].read_json()
                if low["status"] == "ok":
                    key = (rel, result["hash"], low["hash"])
                    if folded and key not in pairs:
                        runs = True
                        run_obj = o0[(rel, mid)][0]
                    if key not in pairs:
                        pairs[key] = mid
            seen[(rel, result["hash"])] = mid
            runs = runs or not folded
        if runs:
            run_objs[(rel, mid)] = run_obj
    return run_objs

def _schema_gen(cfg, actions, rel, ids, first):
    """4a: the schema object of one source and its table."""
    listing = actions.write_json("schema/live/{}.json".format(rel), ids)
    src = actions.declare_output("schema/src/{}".format(rel))
    obj = actions.declare_output("schema/obj/{}.o".format(rel))
    table = actions.declare_output("schema/table/{}.json".format(rel))
    actions.run(
        cmd_args(
            _H.python(cfg.schema_py),
            "generate",
            "--src",
            cfg.src_by_rel[rel],
            "--gen-json",
            cfg.gens[rel],
            "--live",
            listing,
            "--first-index",
            str(first),
            "--gen-py",
            cfg.gen_py,
            "--rt-include",
            cmd_args(cfg.rt_header, parent = 1),
            "--out-src",
            src.as_output(),
            "--out-obj",
            obj.as_output(),
            "--out-table",
            table.as_output(),
            cfg.roots,
            "--",
            cfg.prefix,
        ),
        category = "schema_gen",
        identifier = rel,
    )
    return obj, table

def _link_and_reach(cfg, actions, objs, test):
    """4b and 4c: the binary of one test and its reach run."""
    binary = actions.declare_output("schema/bin/{}".format(test))
    actions.run(
        cmd_args(
            cfg.linker,
            cfg.link_flags,
            [o for _, o in cfg.test_objects[test]],
            [objs[r] for r in cfg.rels],
            "-Wl,--wrap=main",
            cfg.schema_libs,
            "-o",
            binary.as_output(),
        ),
        category = "schema_link",
        identifier = test,
    )
    out = actions.declare_output("schema/reach/{}.json".format(test))
    actions.run(
        cmd_args(_H.python(cfg.run_py), "reach", "--tool", cfg.tool, "--binary", binary, "--out", out.as_output()),
        category = "schema_reach",
        identifier = test,
    )
    return binary, out

def _kill_group(cfg, actions, batch, tables, binaries, reach, group, prior, ident):
    """4d: one action runs the mutants of BATCH against the tests of GROUP; returns (records, timing).
    Inputs: the binaries and reach runs of this group's tests only, the tables, the ids of the batch and the records
    of the group before, so a changed test re-runs the actions of its own group (and a later group only if a kill
    moved). The reach run lets the action leave a test unstarted when it executes the site of none of its mutants."""
    listing = actions.write_json("schema/kill/{}.in.json".format(ident), [mid for _, mid in batch])
    out = actions.declare_output("schema/kill/{}.json".format(ident))
    timing = actions.declare_output("schema/kill/{}.timing.json".format(ident))
    actions.run(
        cmd_args(
            _H.python(cfg.run_py),
            "kill-group",
            "--tool",
            cfg.tool,
            "--stop-on",
            cfg.stop_on,
            # Only when the v1 path takes every mutant the schema did not kill by a failed check: then a mutant that
            # hangs costs the schema one limit, not one per test.
            ["--limit-hands-over"] if cfg.confirm == "crashes" else [],
            # A limit stop is final (T143): the mutant is not run again and not sent through the v1 path.
            ["--limit-final"] if cfg.confirm == "limit-final" else [],
            "--mutants",
            listing,
            [cmd_args("--table", tables[r]) for r in sorted(tables.keys())],
            cmd_args("--prior", prior) if prior != None else [],
            [cmd_args("--test", t, binaries[t], reach[t]) for t in group],
            "--out",
            out.as_output(),
            "--timing",
            timing.as_output(),
        ),
        category = "schema_kill",
        identifier = ident,
    )
    return out, timing

def _s3(dctx, artifacts, outputs, cfg, compiled, ordered, results, baseline_hash, o0, function_of):
    """4a schema compiles, 4b links, 4c reach runs, 4d kill actions."""
    actions = dctx.actions
    run_objs = _live(artifacts, cfg, compiled, ordered, results, baseline_hash, o0)
    live = {rel: [mid for r, mid in ordered if r == rel and (r, mid) in run_objs] for rel in cfg.rels}
    tables = {}
    objs = {}
    first = 1
    for rel in cfg.rels:
        if len(live[rel]) == 0:
            objs[rel] = cfg.base_obj[rel]
            continue
        objs[rel], tables[rel] = _schema_gen(cfg, actions, rel, live[rel], first)
        first += len(live[rel])
    binaries = {}
    reach = {}
    for test in cfg.test_names:
        binaries[test], reach[test] = _link_and_reach(cfg, actions, objs, test)
    kills = []
    items = [item for item in ordered if item in run_objs]
    for batch in _H.batches(_H.batch_order(items, function_of), function_of, cfg.kill_batch):
        prior = None
        outs = []
        for number, group in enumerate(cfg.test_groups):
            prior, timing = _kill_group(cfg, actions, batch, tables, binaries, reach, group, prior, "{}/{}/g{}".format(batch[0][0], batch[0][1], number))
            outs.append((prior, timing))
        kills.append((batch, outs))
    watched = [outs[-1][0] for _, outs in kills]
    actions.dynamic_output(
        dynamic = watched,
        inputs = [],
        outputs = _declared(cfg, outputs),
        f = lambda d, a, o: _s4(d, a, o, cfg, run_objs, live, tables, reach, kills, function_of),
    )

def _s4(dctx, artifacts, outputs, cfg, run_objs, live, tables, reach, kills, function_of):
    """4e the v1 path for the mutants the schema did not settle, then the report."""
    actions = dctx.actions
    state = {}
    for batch, outs in kills:
        state.update(artifacts[outs[-1][0]].read_json()["state"])
    settled = _SETTLED[cfg.confirm]
    items = [item for item in run_objs if cfg.confirm != "none" and state.get(item[1]) not in settled]
    confirm = {}
    for batch in _H.batches(_H.batch_order(items, function_of), function_of, cfg.batch):
        priors = {item: None for item in batch}
        for number, group in enumerate(cfg.test_groups):
            outs = _H.link_run_batch(cfg, actions, batch, run_objs, group, priors, "confirm/{}/{}/g{}".format(batch[0][0], batch[0][1], number))
            for item in batch:
                confirm.setdefault(item[1], []).append(outs[item])
                priors[item] = outs[item]
    manifest = actions.write_json("schema/manifest.json", {
        "label": cfg.label,
        "tests": cfg.test_names,
        "test_groups": cfg.test_groups,
        "batch": cfg.kill_batch,
        "confirm_mode": cfg.confirm,
        "stop_on": cfg.stop_on,
        "sources": [
            {"rel": r, "gen": cfg.gens[r], "table": tables.get(r), "live": live[r]}
            for r in cfg.rels
        ],
        "baseline_runs": cfg.baseline_runs,
        "reach": {t: reach[t] for t in cfg.test_names},
        "kills": [{"mutants": [mid for _, mid in batch], "groups": [out for out, _ in outs]} for batch, outs in kills],
        "confirm": confirm,
    }, with_inputs = True)
    actions.run(
        cmd_args(_H.python(cfg.compare_py), "collect", "--manifest", manifest, "--out", outputs[cfg.report].as_output()),
        category = "schema_report",
    )
    times = actions.write_json("schema/timing.in.json", [timing for _, outs in kills for _, timing in outs], with_inputs = True)
    actions.run(
        cmd_args(_H.python(cfg.compare_py), "timing", "--manifest", times, "--out", outputs[cfg.timing].as_output()),
        category = "schema_timing",
    )

def _schema_impl(ctx: AnalysisContext) -> list[Provider]:
    sources = ctx.attrs.module_src[MutSources]
    if len(sources.srcs) == 0:
        fail("{}: the module has no sources".format(ctx.label))
    srcs = sorted(sources.srcs, key = lambda s: s.short_path)
    rels = [s.short_path for s in srcs]
    toolchain = ctx.attrs._toolchain[CxxToolchainInfo]
    tests = {_H.test_key(t.label): t for t in ctx.attrs.test_targets}
    if len(tests) != len(ctx.attrs.test_targets) or len(tests) == 0:
        fail("{}: tests must be a non-empty list of distinct targets".format(ctx.label))
    test_names = _H.test_order(ctx.attrs.module.label, tests)
    if ctx.attrs.batch < 1 or ctx.attrs.kill_batch < 0:
        fail("{}: batch must be at least 1 and kill_batch not negative".format(ctx.label))
    if ctx.attrs.confirm not in _SETTLED or ctx.attrs.stop_on not in ("assert", "never"):
        fail("{}: confirm is one of {} and stop_on is assert or never".format(ctx.label, _SETTLED.keys()))
    report = ctx.actions.declare_output("report.json")
    timing = ctx.actions.declare_output("timing.json")
    libs = _H.link_inputs(ctx.label, ctx.attrs.deps + [ctx.attrs._ctest])
    system = _H.system_lib_flags(ctx.label, [ctx.attrs.module] + ctx.attrs.deps)
    base = {
        "base_info": {},
        "base_info_o0": {},
        "base_obj": {},
        "batch": ctx.attrs.batch,
        "compare_py": ctx.attrs._compare,
        "gen_py": ctx.attrs._gen,
        "gens": {},
        "confirm": ctx.attrs.confirm,
        "kill_batch": ctx.attrs.kill_batch if ctx.attrs.kill_batch > 0 else ctx.attrs.batch,
        "label": _H.label_text(ctx.label),
        # `libs` is what v1 links (the baseline runs and the confirm runs go through v1's own helpers); the schema
        # binaries add the runtime.
        "libs": libs + system,
        "link_flags": ctx.attrs.link_flags,
        "linker": toolchain.linker_info.linker,
        "prefix": _H.compile_prefix(ctx, sources, toolchain),
        "rels": rels,
        "report": report,
        "roots": ctx.attrs._roots[RunInfo],
        "rt_header": ctx.attrs._rt_header,
        "run_py": ctx.attrs._run,
        "schema_libs": libs + _H.link_inputs(ctx.label, [ctx.attrs._rt]) + system,
        "schema_py": ctx.attrs._schema,
        "src_by_rel": {s.short_path: s for s in srcs},
        "stop_on": ctx.attrs.stop_on,
        "test_groups": _H.test_groups(ctx.attrs.module.label, tests),
        "test_names": test_names,
        "test_objects": {n: sorted(_H.objects(tests[n]).items()) for n in test_names},
        "timing": timing,
        "tool": ctx.attrs._tool,
    }
    cfg = struct(**base)
    for src in srcs:
        rel = src.short_path
        out = ctx.actions.declare_output("gen/{}.json".format(rel))
        ctx.actions.run(
            cmd_args(
                _H.python(ctx.attrs._gen),
                "--src",
                src,
                "--out",
                out.as_output(),
                cfg.roots,
                "--",
                cfg.prefix,
                "-Xclang",
                "-ast-dump=json",
                "-fsyntax-only",
                src,
            ),
            category = "mutant_list",
            identifier = rel,
        )
        cfg.gens[rel] = out
        for low in (False, True):
            ident = ("o0/baseline/" if low else "baseline/") + rel
            spec, msrc, obj, info = _H.compile_variant(ctx.actions, {"begin": 0, "end": 0, "original": "", "replacement": ""}, src, ident)
            _H.run_compile(cfg, ctx.actions, spec, src, msrc, obj, info, ident, True, ["-O0"] if low else None)
            if low:
                cfg.base_info_o0[rel] = info
            else:
                cfg.base_obj[rel] = obj
                cfg.base_info[rel] = info
    baseline_objects = [cfg.base_obj[r] for r in rels]
    runs = {t: _H.link_run(cfg, ctx.actions, baseline_objects, t, "baseline/" + t) for t in test_names}
    cfg = struct(baseline_runs = runs, **base)
    ctx.actions.dynamic_output(
        dynamic = cfg.gens.values(),
        inputs = [],
        outputs = [report.as_output(), timing.as_output()],
        f = lambda d, a, o: _s1(d, a, o, cfg),
    )
    return [DefaultInfo(default_output = report, sub_targets = {"timing": [DefaultInfo(default_output = timing)]})]

c_mutants_schema_rule = rule(
    impl = _schema_impl,
    attrs = {
        "batch": attrs.int(default = _H.DEFAULT_BATCH),
        "deps": attrs.list(attrs.dep(), default = []),
        "confirm": attrs.string(default = "limit-final"),
        "kill_batch": attrs.int(default = 0),
        "link_flags": attrs.list(attrs.string(), default = []),
        "module": attrs.dep(),
        "module_src": attrs.dep(providers = [MutSources]),
        "stop_on": attrs.string(default = "assert"),
        "test_targets": attrs.list(attrs.dep()),
        "_compare": attrs.source(default = "gate//mutate/schema:schema_compare.py"),
        "_ctest": attrs.dep(default = "gate//ctest:ctest"),
        "_gen": attrs.source(default = "gate//mutate:gen.py"),
        "_roots": attrs.exec_dep(default = "toolchains//:system-roots", providers = [RunInfo]),
        "_rt": attrs.dep(default = "gate//mutate/schema:schema_rt"),
        "_rt_header": attrs.source(default = "gate//mutate/schema:schema_rt.h"),
        "_run": attrs.source(default = "gate//mutate/schema:schema_run.py"),
        "_schema": attrs.source(default = "gate//mutate/schema:schema.py"),
        "_tool": attrs.source(default = "gate//mutate:tool.py"),
        "_toolchain": attrs.toolchain_dep(default = "toolchains//:cxx", providers = [CxxToolchainInfo]),
    },
)

def c_mutants_schema(name, module, tests, deps = [], batch = None, kill_batch = None, confirm = "limit-final", stop_on = "assert"):
    """The schema engine for a `c_library` and its `c_test`s (release mode only), beside `c_mutants`.

    `batch`: at most this many mutants per compile, kill and confirm action (default: v1's 16).
    `kill_batch`: at most this many mutants per kill action, when it should differ from `batch` (the compile and
    confirm actions keep `batch`, so they stay cut as v1 cuts them).
    `confirm`: which v1-run mutants go through the v1 path after the schema runs. "limit-final" (default, T143): every
    one no schema run killed by a failed check or stopped at a limit (a limit stop is final: the mutant is
    `killed-limit`); "crashes": every one no schema run killed by a failed check; "survivors": only those no schema
    run killed at all; "none": no v1 path (the schema runs alone, as the T124 prototype). Except with "none", a
    mutant that is in no schema always goes through the v1 path.
    `stop_on`: "assert" (v1's stop at the first failed check) or "never" (every reached test of every mutant runs)."""
    c_mutants_schema_rule(
        name = name,
        module = module,
        module_src = module + "_mutsrc",
        test_targets = tests,
        deps = deps,
        batch = batch if batch != None else _H.DEFAULT_BATCH,
        kill_batch = kill_batch if kill_batch != None else 0,
        confirm = confirm,
        stop_on = stop_on,
        link_flags = [],
        target_compatible_with = ["toolchains//:release"],
    )
