"""The gates after `tests-stub`. The driver asks for them once the product built and its tests passed, and has written the
packages `gate-perf`, `gate-oracle` and `gate-mutants` beside the product."""

load("@gate//rules:grade_evidence.bzl", "build_evidence", "build_status", "index_text", "is_built", "is_clean", "results_files", "stderr_tail")
load("@gate//rules:grade_first.bzl", "RELEASE", "build_counts", "judge_build")
load("@gate//rules:grade_open.bzl", "directory", "document", "given", "required", "unpacked")
load("@gate//rules:grade_product.bzl", "labels_of", "load_product", "module_label", "read_layout", "shown_label")

FUZZ = "linux_fuzz"
SAN = "linux_san"
FUZZ_OUTPUTS = {"crash": ".crash", "reached": ".reached", "replayed": ".replayed", "report": ".report", "stats": ".stats.json", "verdict": ".verdict"}
SIM_OUTPUTS = {"hashes": ".hashes", "report": ".report", "stats": ".stats.json", "verdict": ".verdict"}
CHUNK = 12   # modules per entry of the plan's `chunks`, as the judge counts them (mutants_plan)

def _runs(grade, name, labels, outputs):
    """The outputs of every run laid out as the judge reads them: (the labels with one missing, the directory). `outputs(label)`
    gives [(evidence or error text, suffix)]."""
    failed, files, index = [], {}, {}
    for number, label in enumerate(labels):
        made = outputs(label)
        if [artifact for artifact, _ in made if type(artifact) == "string"]:
            failed.append(label)
            continue
        files.update({"t" + index_text(number) + suffix: artifact for artifact, suffix in made})
        index[module_label(grade.product, label)] = "t" + index_text(number)
    files["index.json"] = grade.actions.write_json("plans/{}-index.json".format(name), index)
    return failed, directory(grade, name, files)

def _targets(grade, kind):
    """The runs of a kind; none for a test author, whose head is the stubs: the judge says so without them."""
    return [] if grade.plan["test_author"] else labels_of(grade.product, kind)

def _fuzz(grade):
    labels = _targets(grade, "fuzz_run")
    wanted = [(FUZZ, label, sub) for label in labels for sub in FUZZ_OUTPUTS]

    def judge(found, facts):
        failed, results = _runs(grade, "fuzz", labels, lambda label: [(found[(FUZZ, label, sub)], suffix) for sub, suffix in FUZZ_OUTPUTS.items()])
        plan = {"failed": failed, "product_cell": grade.product.cell, "query": "ok", "targets": labels}
        grade.driver["fuzz"] = {"actions": [FUZZ] if labels else [], "exit_code": 3 if failed else 0} | stderr_tail(found, wanted)
        grade.judge(grade, "fuzz", {
            "applicability": given(grade, "applicability.json"),
            "architecture": given(grade, "architecture.toml"),
            "facts": facts,
            "plan": document(grade, "fuzz", plan),
            "policy": required(grade, "policy.toml"),
            "regressions": given(grade, "fuzz-regressions.json"),
            "results": results,
            "task": required(grade, "TASK.toml"),
        })
    return wanted, judge

def _sim(grade):
    labels = _targets(grade, "sim_merge")
    soak = grade.plan["soak"]   # None: no soak in this tier; "": of every target; else of this one
    soaked = [label for label in labels if soak != None and soak in ["", module_label(grade.product, label)]]
    wanted = [(SAN, label, sub) for label in labels for sub in SIM_OUTPUTS] + [(RELEASE, label, "hashes") for label in labels]
    wanted += [(SAN, label, "soak") for label in soaked]

    def outputs(found, label):
        made = [(found[(SAN, label, sub)], suffix) for sub, suffix in SIM_OUTPUTS.items()]
        made.append((found[(RELEASE, label, "hashes")], ".release.hashes"))
        return made + ([(found[(SAN, label, "soak")], ".soak.json")] if label in soaked else [])

    def judge(found, facts):
        if facts == None and (labels or grade.plan.get("sim_needs_facts", False)):
            return
        failed, results = _runs(grade, "sim", labels, lambda label: outputs(found, label))
        plan = {"failed": failed, "query": "ok", "targets": labels, "tier": grade.plan["tier"]}
        grade.driver["sim"] = {"actions": [SAN, RELEASE] if labels else [], "exit_code": 3 if failed else 0} | stderr_tail(found, wanted)
        grade.judge(grade, "sim", {
            "applicability": given(grade, "applicability.json"),
            "facts": facts,
            "plan": document(grade, "sim", plan),
            "policy": required(grade, "policy.toml"),
            "regressions": given(grade, "sim-regressions.json"),
            "results": results,
            "salt": given(grade, "sim-salt"),
            "spec": given(grade, "sim.toml"),
            "task": required(grade, "TASK.toml"),
        })
    return wanted, judge

def _oracle(grade):
    package = grade.product.generated.get("gate-oracle", {})
    labels = [label for nodes in package.values() for label in nodes if label.endswith(":replay")]

    def judge(found, _facts):
        replay, results = "none", directory(grade, "oracle", {})
        if labels:
            built = is_built(found, SAN, labels[0])
            replay, results = ("ok", found[(SAN, labels[0], "")]) if built else ("failed", None)
            grade.driver["oracle"] = {"actions": [SAN], "exit_code": 0 if built else 3}
        grade.judge(grade, "oracle", {
            "bundle": unpacked(grade, "oracle"),
            "excluded": given(grade, "oracle-excluded.toml"),
            "normalise": given(grade, "oracle-normalise.toml"),
            "plan": document(grade, "oracle", {"replay": replay}),
            "policy": given(grade, "oracle-policy.toml"),
            "results": results,
            "task": required(grade, "TASK.toml"),
        })
    return [(SAN, label, "") for label in labels], judge

def _perf(grade):
    labels = [] if grade.plan["test_author"] else sorted(grade.product.generated.get("gate-perf", {}).get("perf_results", {}).keys())

    def judge(found, _facts):
        built = {number: label for number, label in enumerate(labels) if is_built(found, RELEASE, label)}
        outputs = {module_label(grade.product, label): index_text(number) + ".jsonl" if number in built else None for number, label in enumerate(labels)}
        if labels:
            failure = stderr_tail(found, [(RELEASE, label, "") for label in labels])
            grade.driver["perf"] = {"actions": [RELEASE], "exit_code": 0 if len(built) == len(labels) else 3} | failure
        grade.judge(grade, "perf", {
            "perf": unpacked(grade, "perf"),
            "plan": document(grade, "perf", {"outputs": outputs}),
            "policy": required(grade, "policy.toml"),
            "results": directory(grade, "perf", {index_text(number) + ".jsonl": found[(RELEASE, label, "")] for number, label in built.items()}),
            "task": required(grade, "TASK.toml"),
        })
    return [(RELEASE, label, "") for label in labels], judge

def mutated(product):
    """[(module, its `c_mutants` target, whether it has perf targets)] of the package the driver wrote, by module."""
    nodes = product.generated.get("gate-mutants", {}).get("c_mutants_rule", {})
    return sorted([(module_label(product, str(node.get_attr("module"))), label, bool(node.get_attr("perf"))) for label, node in nodes.items()])

def mutants_part(ctx, plan, part):
    """One part of the mutants of the head, `modules_per_part` modules from the start of part `part` (from 1) on, built so that `later`, which judges
    every module, finds them built. Nothing is judged here. A part that fails to build is data for `later`, as in one command."""
    modules = mutated(load_product(ctx, plan["cell"], plan["packages"]))
    size = plan["modules_per_part"]
    chosen = modules[(part - 1) * size:part * size] if part > 0 else []
    if not chosen:
        fail("no part {} of {} modules, {} in each".format(part, len(modules), size))
    found = build_evidence(ctx, [(RELEASE, label, sub) for _, label, perf in chosen for sub in [""] + (["perf"] if perf else [])])
    built = [module for module, label, perf in chosen if all([is_built(found, RELEASE, label, sub) for sub in [""] + (["perf"] if perf else [])])]
    ctx.output.print_json({"built": len(built), "modules": len(chosen), "part": part, "plan": plan["id"]})

def mutants_evidence(grade, name):
    """(what to build, a function from the evidence to the plan's part about the builds and the two result directories)."""
    modules = mutated(grade.product)
    outputs = {label: [""] + (["perf"] if perf else []) for _, label, perf in modules}
    wanted = [(RELEASE, label, sub) for label, subs in outputs.items() for sub in subs]

    def collect(found):
        built = [number for number, (_, label, _) in enumerate(modules) if all([is_built(found, RELEASE, label, sub) for sub in outputs[label]])]
        perf = [number for number, (_, _, has_perf) in enumerate(modules) if has_perf]
        plan = {
            "built": built,
            "chunks": [list(range(start, min(start + CHUNK, len(modules)))) for start in range(0, len(modules), CHUNK)],
            "modules": [module for module, _, _ in modules],
            "perf_failed": [number for number in perf if number not in built],
            "product_cell": grade.product.cell if built else None,
            "tier": {} if grade.plan["tier"] == "nightly" else {"tier": grade.plan["tier"]},
        }
        if modules:
            code = 0 if len(built) == len(modules) else 3
            failure = stderr_tail(found, wanted) if name == "mutants" else {}   # never what a compiler says of the witness
            grade.driver[name] = {"actions": [RELEASE], "chunks": len(plan["chunks"]), "exit_code": code, "retried": []} | failure
        reports = directory(grade, name + "-reports", {index_text(number) + ".json": found[(RELEASE, modules[number][1], "")] for number in built})
        perf_results = directory(grade, name + "-perf", {index_text(number) + ".json": found[(RELEASE, modules[number][1], "perf")] for number in built if number in perf})
        return plan, {"perf_results": perf_results, "reports": reports}
    return wanted, collect

def judge_mutants(grade, gate, plan, results, head):
    grade.judge(grade, gate, results | {
        "approvals": required(grade, "approvals.resolved.json"),
        "head": head,
        "perf": unpacked(grade, "perf"),
        "plan": document(grade, gate, plan),
        "policy": required(grade, "policy.toml"),
        "task": required(grade, "TASK.toml"),
    })

def _mutants(grade):
    wanted, collect = mutants_evidence(grade, "mutants")

    def judge(found, _facts):
        plan, results = collect(found)
        layout = read_layout(grade.ctx, grade.product, grade.plan["apart"], True)
        judge_mutants(grade, "mutants", plan | {"layout": layout}, results, None)
    return wanted, judge

WITNESS = ["witness-tests", "mutants-witness"]
EVERY_TARGET = ["fuzz", "sim", "oracle", "mutants"]
GATES = {"fuzz": _fuzz, "sim": _sim, "oracle": _oracle, "perf": _perf, "mutants": _mutants}

def _facts_directory(grade, found, labels):
    if not labels or [label for mode, label in labels if not is_built(found, mode, label)]:
        return None
    return directory(grade, "facts", {index_text(number) + ".json": found[(mode, label, "")] for number, (mode, label) in enumerate(labels)})

def judge_witness_tests(grade, status, results):
    """`witness-tests`: the driver wrote its plan, for it assembled the witness tree; `status` is the build of that tree."""
    tested = bool(results)
    grade.judge(grade, "witness-tests", {
        "approvals": required(grade, "approvals.resolved.json") if tested else None,
        "expected": required(grade, "expected-tests.json") if tested else None,
        "gitfacts": unpacked(grade, "gitfacts"),
        "plan": required(grade, "witness-tests.plan.json"),
        "policy": required(grade, "policy.toml"),
        "release": results.get("release"),
        "san": results.get("san"),
        "status": status,
        "task": required(grade, "TASK.toml"),
        "witness": unpacked(grade, "witness"),
    })

def test_results(grade, found, labels):
    """({mode: the build of every test target}, {mode: the directory of its results} when both modes built clean)."""
    status = {mode: build_status(found, "linux_" + mode, labels) for mode in ["release", "san"]}
    clean = labels and not grade.product.broken and all([is_clean(entry) for entry in status.values()])
    made = {mode: directory(grade, "results-" + mode, results_files(found, "linux_" + mode, labels, lambda label: shown_label(grade.product, label))) for mode in status if clean}
    return status, made

def judge_witness_mutants(grade, plan, results, head):
    about = grade.plan["witness"]
    known = {name: about[name] for name in ["equals_head", "judged", "same"]}
    layout = read_layout(grade.ctx, grade.product, grade.plan["apart"], False) if about["layout"] == None else about["layout"]
    judge_mutants(grade, "mutants-witness", plan | known | {"layout": layout}, results, head)

def judge_later(grade):
    """The judges of `plan["gates"]` in the head's tree. The witness gates are here only when no witness tree is built for them."""
    product, gates = grade.product, grade.plan["gates"]
    unknown = [gate for gate in gates if gate not in GATES and gate not in WITNESS]
    if unknown:
        fail("no judge for {}".format(unknown))
    if product.broken and [gate for gate in gates if gate in EVERY_TARGET]:
        fail("{} needs every target of a product that does not load".format(gates))
    asked = {gate: GATES[gate](grade) for gate in gates if gate in GATES}
    symbols = labels_of(product, "c_facts") + sorted([label + "_symbols" for label in grade.plan["trusted"]]) + ["gate//ctest:ctest_facts"]
    facts = [(RELEASE, label) for label in symbols] + [("android_release", label) for label in labels_of(product, "c_android_facts")]
    facts = facts if "fuzz" in gates or "sim" in gates else []
    equal = "witness-tests" in gates and grade.plan["witness"]["equals_head"]
    tests = labels_of(product, "ctest_results") if equal else []
    wanted = [key for keys, _ in asked.values() for key in keys] + [(mode, label, "") for mode, label in facts]
    wanted += [("linux_" + mode, label, "") for mode in ["release", "san"] for label in tests]
    found = build_evidence(grade.ctx, wanted)
    made = _facts_directory(grade, found, facts)
    for _, judge in asked.values():
        judge(found, made)
    if "witness-tests" in gates:
        judge_witness_tests(grade, None, test_results(grade, found, tests)[1] if tests else {})
    if "mutants-witness" in gates:
        nothing = {"built": [], "chunks": [], "modules": [], "perf_failed": [], "product_cell": None, "tier": {} if grade.plan["tier"] == "nightly" else {"tier": grade.plan["tier"]}}
        empty = {"perf_results": directory(grade, "no-perf", {}), "reports": directory(grade, "no-reports", {})}
        head = grade.judged["mutants"].project("result.json") if "mutants" in grade.judged and grade.plan["witness"]["head"] else None
        judge_witness_mutants(grade, nothing, empty, head)

def _without_compiler_output(counts):
    """It quotes the witness."""
    return {name: _without_compiler_output(value) if type(value) == "dict" else value for name, value in counts.items() if name != "stderr_tail"}

def judge_witness(grade):
    """The witness tree: the head with the witness's files in place of its own. The witness gates that need it are judged here."""
    gates = grade.plan["gates"]
    labels = labels_of(grade.product, "ctest_results") if "witness-tests" in gates else []
    wanted, collect = mutants_evidence(grade, "mutants-witness")
    wanted = wanted + [("linux_" + mode, label, "") for mode in ["release", "san"] for label in labels]
    found = build_evidence(grade.ctx, wanted)
    if "witness-tests" in gates:
        status, results = test_results(grade, found, labels)
        judge_witness_tests(grade, judge_build(grade, status, labels), results)
        build = _without_compiler_output(build_counts(grade, found, labels))
        grade.driver["witness-tests"] = {"actions": build.get("actions", []), "build": build}
    if "mutants-witness" in gates:
        plan, made = collect(found)
        judge_witness_mutants(grade, plan, made, given(grade, "mutants.json"))
