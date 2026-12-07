"""The gates up to `tests-stub`, in two commands: `first` builds the tests in release and san and the facts, and judges them; `modes`, once the
tests built clean in both, builds the sanitizer modes and the structure, and judges those."""

load("@gate//rules:grade_evidence.bzl", "TAIL", "build_evidence", "build_status", "index_text", "is_built", "is_clean", "results_files", "stderr_tail")
load("@gate//rules:grade_open.bzl", "directory", "document", "given", "required", "unpacked")
load("@gate//rules:grade_product.bzl", "attribute", "labels_of", "module_label", "shown_label")
load("@gate//rules:structure.bzl", "CSources")

RELEASE = "linux_release"
ANDROID = "android_release"
SANITIZERS = ["san", "msan", "tsan"]
CTEST = "gate//ctest:ctest_facts"
LIBC = "toolchains//:libc_symbols"
LIBC_ANDROID = "toolchains//:libc_symbols_android"
STARTUP = "personality\\(.*\\) *!= *\\(?\\(?-1|memory layout is incompatible"

# `--only` (docs/grade.md): the plan names the gates the driver grades, and a stage builds only what those read. The gates that read the
# tests of release and san, and those that read the facts. A gate of `modes` runs only once the tests built clean, so it reads them too.
TESTED = ["build", "tests-release", "tests-san", "tests-stub", "structure", "applicability", "mode-divergence", "tests-msan", "tests-tsan", "catalog"]
# The gates that read the structure facts: `catalog` reads them to find the catalogs each unit defines.
STRUCTURE_READERS = ["structure", "applicability", "catalog"]
FACTS =["semantic-suppressions", "symbols", "layering", "decoupling", "applicability", "mode-divergence"]

def wants(grade, gates):
    """Whether the driver grades one of `gates`: every gate without `--only`."""
    only = grade.plan.get("only")
    return only == None or any([gate in only for gate in gates])

def _blockers(product):
    """{module: the first system library beyond pthread in its link closure, or None}: no msan target exists for such a module."""
    own, edges = {}, {}
    for label, node in product.kinds.get("c_facts", {}).items():
        module = module_label(product, label).rpartition(":")[0] + ":" + node.get_attr("facts_name")
        own[module] = [lib for lib in attribute(node, "system_libs", []) if lib != "pthread"]
        edges[module] = [module_label(product, str(dep)) for dep in attribute(node, "facts_deps", [])]
    blockers = {}
    for module in own:
        seen, todo = {module: True}, [module]
        for _ in range(len(own) + 1):
            todo = [dep for current in todo for dep in edges[current] if dep in own and dep not in seen]
            seen.update({dep: True for dep in todo})
            if not todo:
                break
        libs = sorted([lib for current in seen for lib in own[current]])
        blockers[module] = libs[0] if libs else None
    return blockers

def _targets(grade):
    """Every target this stage builds, by what it is for."""
    product, trusted = grade.product, grade.plan["trusted"]
    results, facts, android = labels_of(product, "ctest_results"), labels_of(product, "c_facts"), labels_of(product, "c_android_facts")
    blockers = _blockers(product)
    tests = {
        label: [module_label(product, str(node.get_attr("test"))), bool(attribute(node, "threads", False))]
        for label, node in product.kinds.get("ctest_results", {}).items()
    }
    blocked = [label for label in facts if blockers.get(module_label(product, label)[:-len("_facts")]) != None]
    existing = {mode: labels_of(product, "c_{}_facts".format(mode)) for mode in SANITIZERS}
    return struct(
        results = results,
        facts = facts,
        android = android,
        shared = labels_of(product, "android_so"),
        checks = labels_of(product, "apk_check"),
        tests = tests,
        blockers = blockers,
        blocked = blocked,
        existing = existing,
        chosen = {
            "msan": [label for label in results if blockers.get(tests[label][0]) == None],
            "tsan": [label for label in results if tests[label][1]],
        },
        twins = {mode: [label + "_" + mode for label in facts if label + "_" + mode in existing[mode] and not (mode == "msan" and label in blocked)] for mode in SANITIZERS},
        structure = labels_of(product, "c_structure_rule"),
        structure_android = labels_of(product, "c_android_structure_rule"),
        symbols = facts + sorted([label + "_symbols" for label in trusted]) + [CTEST],
    )

def _wanted_first(grade, targets):
    """What `first` builds: the tests in release and san, the facts in release, and the android facts and libraries."""
    wanted = [] if not wants(grade, TESTED) else [("linux_" + mode, label, "") for mode in ["release", "san"] for label in targets.results]
    if not wants(grade, FACTS):
        return wanted
    wanted += [(RELEASE, label, "") for label in targets.symbols + [LIBC]]
    if targets.android:
        wanted += [(ANDROID, label, "") for label in targets.android + targets.shared + targets.checks + [LIBC_ANDROID]]
    return wanted

def _wanted_modes(grade, targets):
    """What `modes` builds beside that: the tests in msan and tsan, the structure, and the facts of the twins in every sanitizer mode."""
    wanted = [("linux_" + mode, label, "") for mode in ["msan", "tsan"] if wants(grade, ["tests-" + mode]) for label in targets.chosen[mode]]
    if wants(grade, STRUCTURE_READERS):
        wanted += [(RELEASE, label, "") for label in targets.structure] + [(ANDROID, label, "") for label in targets.structure_android]
    if wants(grade, ["mode-divergence"]):
        wanted += [(RELEASE, label, "calls") for label in targets.facts]
        wanted += [("linux_" + mode, label, sub) for mode in SANITIZERS for label in targets.twins[mode] for sub in ["", "calls"]]
    return wanted

def _facts(grade, targets, found):
    """The facts directory of the fact gates, or None: one missing fact and none of them can judge."""
    built = not grade.product.broken and all([is_built(found, RELEASE, label) for label in targets.symbols + [LIBC]])
    built = built and all([label + "_facts" in targets.android for label in targets.shared])
    if targets.android:
        built = built and all([is_built(found, ANDROID, label) for label in targets.android + [LIBC_ANDROID]])
        built = built and all([found[(ANDROID, label, "")] == "no output" or is_built(found, ANDROID, label) for label in targets.shared + targets.checks])
    if not built:
        return None
    every = [found[(RELEASE, label, "")] for label in targets.symbols] + [found[(ANDROID, label, "")] for label in targets.android]
    counts = {"actions": [RELEASE], "facts_targets": len(targets.symbols)}
    counts |= {"actions": [RELEASE, ANDROID], "android_facts_targets": len(targets.android)} if targets.android else {}
    read_by = ["semantic-suppressions", "symbols"] + [gate for gate, name in [("layering", "architecture.toml"), ("decoupling", "decoupling.toml")] if given(grade, name)]
    grade.driver.update({gate: counts for gate in read_by})
    return directory(grade, "facts", {index_text(number) + ".json": artifact for number, artifact in enumerate(every)})

def _judge_sources(grade):
    """The gates that read the change and the product's files, and build nothing."""
    gitfacts, policy = unpacked(grade, "gitfacts"), {"approvals": required(grade, "approvals.resolved.json")}
    grade.judge(grade, "contract", {"gitfacts": gitfacts, "task": required(grade, "TASK.toml")})
    grade.judge(grade, "suppressions", policy | {"gitfacts": gitfacts, "product": required(grade, "product.toml")})
    grade.judge(grade, "buckfiles", {
        "gitfacts": gitfacts,
        "plan": required(grade, "product-paths.json"),
        "product": required(grade, "product.toml"),
        "third_party": grade.third_party,
        "view": unpacked(grade, "product"),
    })

def _judge_facts(grade, targets, found, facts):
    roles = {"facts": facts, "policy": required(grade, "policy.toml"), "third_party": grade.third_party}
    architecture, decoupling = given(grade, "architecture.toml"), given(grade, "decoupling.toml")
    if facts:
        grade.judge(grade, "semantic-suppressions", roles)
        threads = {"declared": {module: threads for module, threads in targets.tests.values()}}
        grade.judge(grade, "symbols", roles | {
            "libc": found[(RELEASE, LIBC, "")],
            "libc_android": found[(ANDROID, LIBC_ANDROID, "")] if targets.android else None,
            "ram_budget": grade.budget,
            "threads": document(grade, "threads", threads),
        })
    if architecture == None or facts:
        grade.judge(grade, "layering", {role: value if architecture else None for role, value in (roles | {"architecture": architecture}).items()})
    if decoupling == None or facts:
        everything = {
            "architecture": architecture,
            "baseline": given(grade, "decoupling-baseline.toml"),
            "config": decoupling,
            "facts": facts,
            "gitfacts": unpacked(grade, "gitfacts"),
            "plan": required(grade, "product-paths.json"),
            "tree": unpacked(grade, "product"),
        }
        grade.judge(grade, "decoupling", {role: value if decoupling else None for role, value in everything.items()})

def build_counts(grade, found, results):
    """The driver's metadata of a build of every test target in both modes."""
    if grade.product.broken:
        return {"stderr_tail": grade.product.broken.values()[0][-TAIL:]}
    modes = {mode: {"actions": ["linux_" + mode]} | stderr_tail(found, [("linux_" + mode, label, "") for label in results]) for mode in ["release", "san"]}
    return modes | {"actions": ["linux_release", "linux_san"]} if results else {}

def judge_build(grade, status, results, name = "status"):
    """The plan of `build`: what Buck2 said of every test target in both modes."""
    broken = bool(grade.product.broken)
    return document(grade, name, {"modes": status if results and not broken else {}, "query": "failed" if broken else "ok", "targets": [] if broken else results})

def _common(grade):
    return {"approvals": required(grade, "approvals.resolved.json"), "expected": required(grade, "expected-tests.json"), "task": required(grade, "TASK.toml")}

def _results(grade, targets, found, mode):
    return directory(grade, "results-" + mode, results_files(found, "linux_" + mode, targets.results, lambda label: shown_label(grade.product, label)))

def _judge_tests(grade, targets, found, clean):
    """`tests-release`, `tests-san` and `tests-stub` over the results of the modes that built clean."""
    common = _common(grade)
    made = {mode: _results(grade, targets, found, mode) for mode in clean}
    for mode in clean:
        grade.judge(grade, "tests-" + mode, common | {"previous": given(grade, "expected-tests.previous.json"), "results": made[mode]})
    grade.judge(grade, "tests-stub", {
        "expected": common["expected"],
        "previous": required(grade, "expected-tests.previous.json"),
        "release": made.get("release"),
        "san": made.get("san"),
        "task": common["task"],
    })

def _judge_sanitizer(grade, targets, found, mode, roles):
    entry, chosen = None, targets.chosen[mode]
    if chosen:
        grade.driver["tests-" + mode] = {"actions": ["linux_" + mode]}
        texts = [found[("linux_" + mode, label, "")] for label in chosen]
        entry = build_status(found, "linux_" + mode, chosen) | {"startup": False}
        if any([type(text) == "string" and regex_match(STARTUP, text) for text in texts]):
            entry = {"exit_code": 3, "outcomes": [], "startup": True}
    plan = {"attributes": targets.tests, "blockers": targets.blockers if mode == "msan" else {}, "build": entry}
    results = directory(grade, "results-" + mode, results_files(found, "linux_" + mode, chosen, lambda label: shown_label(grade.product, label)))
    grade.judge(grade, "tests-" + mode, roles | {"plan": document(grade, "tests-" + mode, plan), "results": results})

def _header_only(grade, label):
    """The plan's entry of a module without sources, and its headers: {path in the product: file}."""
    product = grade.product
    if label + "_mutsrc" not in product.kinds.get("mutsrc", {}):
        return {"headers": [], "label": module_label(product, label)}, {}
    package = module_label(product, label)[2:].partition(":")[0]
    node = grade.ctx.configured_targets(label + "_csrc", target_platform = "toolchains//:" + RELEASE)
    headers = grade.ctx.analysis(node).providers()[CSources].headers
    paths = [package + "/" + header.short_path if package else header.short_path for header in headers]
    entry = {"headers": [[header.short_path, path] for header, path in zip(headers, paths)], "label": module_label(product, label)}
    return entry, dict(zip(paths, headers))

def _wasm_records(grade, names):
    """{label: structure file} of each `c_wasm` (#578): its deps that have structure facts and no units, so that the structure judge
    links the libraries it links (`declaration-type-mismatch`). It is built by no action of the grade: its deps are its own text."""
    product, known, records = grade.product, {name: True for name in names}, {}
    for number, (label, node) in enumerate(sorted(product.kinds.get("wasm_module", {}).items())):
        deps = sorted({module_label(product, str(dep)): True for dep in attribute(node, "deps", [])}.keys())
        module = module_label(product, label)
        record = {"deps": [dep for dep in deps if dep in known], "kind": "c_wasm", "label": module, "schema": 1, "srcs": [], "units": []}
        records[module] = document(grade, "structure-wasm-" + index_text(number), record)
    return records

def _judge_structure(grade, targets, found, facts, judged):
    product = grade.product
    every, modules, header_only = [], [], []
    for label, node in sorted(product.kinds.get("c_facts", {}).items() + product.kinds.get("c_android_facts", {}).items()):
        module = label.rpartition(":")[0] + ":" + node.get_attr("facts_name")
        every.append(module)
        (modules if attribute(node, "srcs", []) or attribute(node, "generated", []) else header_only).append(module)
    entries, tree = [], {}
    for module in sorted(header_only):
        entry, headers = _header_only(grade, module)
        entries.append(entry)
        tree.update(headers)
    built, files = [], {}
    for number, module in enumerate(sorted(modules)):
        label = module + "_structure"
        key = (ANDROID if label in targets.structure_android else RELEASE, label, "")
        if key in found and type(found[key]) != "string":
            built.append(module_label(product, module))
            files[index_text(number) + ".json"] = found[key]
    names = sorted([module_label(product, module) for module in modules])
    wasm = _wasm_records(grade, names) if modules else {}
    for number, module in enumerate(sorted(wasm.keys())):
        files["wasm-" + index_text(number) + ".json"] = wasm[module]
    built += sorted(wasm.keys())
    plan = {"built": built, "every": sorted([module_label(product, module) for module in every]), "header_only": entries, "modules": sorted(names + wasm.keys())}
    made = directory(grade, "structure", files) if modules else None
    if not judged:
        return made
    if modules:
        keys = [(RELEASE, label, "") for label in targets.structure] + [(ANDROID, label, "") for label in targets.structure_android]
        code = 0 if len(built) == len(modules) + len(wasm) else 3
        grade.driver["structure"] = {"actions": {platform: True for platform, _, _ in keys}.keys(), "exit_code": code} | stderr_tail(found, keys)
    policy = required(grade, "policy.toml")
    grade.judge(grade, "structure", {"plan": document(grade, "structure", plan), "policy": policy, "structure": made, "tree": directory(grade, "headers", tree)})
    if facts:
        sourced = document(grade, "applicability", {"sourced": names})
        grade.judge(grade, "applicability", {"facts": facts, "plan": sourced, "policy": policy, "structure": made, "third_party": grade.third_party}, "table")
    return made

def _side_counts(found, mode, labels, built):
    keys = [("linux_" + mode, label, sub) for label in labels for sub in ["", "calls"]]
    return {"actions": ["linux_" + mode] if labels else [], "exit_code": 0 if built == labels else 3} | stderr_tail(found, keys)

def _judge_modes(grade, targets, found):
    """`mode-divergence`: the facts of every module in release against its twins in the sanitizer modes."""
    def both(mode, label):
        return is_built(found, mode, label) and is_built(found, mode, label, "calls")

    def side(name, mode, labels, keep):
        files = {}
        for number, label in enumerate(labels):
            if both(mode, label) and label in keep:
                files[index_text(number) + ".json"] = found[(mode, label, "")]
                files[index_text(number) + ".calls.json"] = found[(mode, label, "calls")]
        return directory(grade, name, files)

    facts, twins = targets.facts, targets.twins
    roles = {role: None for role in ["release"] + SANITIZERS + ["release_" + mode for mode in SANITIZERS]}
    built = {}
    if facts:
        sides = {"release": facts} | twins
        built = {mode: [label for label in labels if both("linux_" + mode, label)] for mode, labels in sides.items() if labels}
        roles.update({mode: side("modes-" + mode, "linux_" + mode, labels, labels) for mode, labels in sides.items() if labels})
        if all([built.get(mode, []) == labels for mode, labels in sides.items()]):
            for mode in [mode for mode in SANITIZERS if twins[mode] and len(twins[mode]) != len(facts)]:
                roles["release_" + mode] = side("modes-release-" + mode, RELEASE, facts, [label for label in facts if label + "_" + mode in twins[mode]])
        grade.driver["mode-divergence"] = {mode: _side_counts(found, mode, labels, built.get(mode, [])) for mode, labels in sides.items()}
        grade.driver["mode-divergence"]["actions"] = ["linux_" + mode for mode, labels in sides.items() if labels]
    plan = {"built": built, "existing": targets.existing, "msan_blocked": targets.blocked if facts else [], "release": facts}
    grade.judge(grade, "mode-divergence", roles | {"plan": document(grade, "mode-divergence", plan)})

CATALOG_MODES = [("release", RELEASE), ("san", "linux_san"), ("msan", "linux_msan"), ("tsan", "linux_tsan")]
CATALOG_PARTS = ["scan", "confirm"]

def _catalogs(grade):
    """{catalog name: label} of the targets the driver wrote into `gate-catalogs`, one per catalog of `catalogs.toml`."""
    nodes = grade.product.generated.get("gate-catalogs", {}).get("_c_catalog_unit", {})
    return {node.get_attr("catalog"): label for label, node in nodes.items()}

def _catalog_modes(targets):
    """The graded modes of a catalog: release and the sanitizer modes, and android when the product has an android library."""
    return CATALOG_MODES + ([("android", ANDROID)] if targets.android else [])

def _wanted_catalogs(targets, catalogs):
    return [(platform, label, part) for _, platform in _catalog_modes(targets) for label in catalogs.values() for part in CATALOG_PARTS]

def _judge_catalogs(grade, targets, found, catalogs, structure):
    """`catalog`: each catalog's scan and compile result in every graded mode; a mode that did not build is in the plan's `failed`.
    `structure` is the directory of the modules' structure files (`_judge_structure`): each unit's `catalogs` lists the objects
    it defines that hold an `ev_catalog`, which `catalog-unlisted` compares with the listed sources."""
    listed = given(grade, "catalogs.toml")
    files, failed, modes = {}, [], _catalog_modes(targets)
    for name, label in sorted(catalogs.items()):
        for mode, platform in modes:
            keys = [(platform, label, part) for part in CATALOG_PARTS]
            errors = [found[key] for key in keys if type(found[key]) == "string"]
            if errors:
                failed.append({"catalog": name, "message": errors[0][-TAIL:], "mode": mode})
            else:
                files.update({"{}/{}/{}.json".format(name, mode, part): found[(platform, label, part)] for part in CATALOG_PARTS})
    if catalogs:
        grade.driver["catalog"] = {"actions": [platform for _, platform in modes], "exit_code": 3 if failed else 0}
    roles = {
        "approvals": required(grade, "approvals.resolved.json"),
        "base_locks": required(grade, "base_locks.json"),
        "catalogs": listed,
        "gitfacts": unpacked(grade, "gitfacts"),
        "plan": document(grade, "catalog", {"failed": failed, "modes": [mode for mode, _ in modes]}),
        "scans": directory(grade, "catalog-scans", files),
        "structure": structure,
        "tree": unpacked(grade, "product"),
    }
    grade.judge(grade, "catalog", {role: value if listed else None for role, value in roles.items()})

def _clean(grade, targets, status):
    return [mode for mode in status if targets.results and not grade.product.broken and is_clean(status[mode])]

def _status(found, targets):
    return {mode: build_status(found, "linux_" + mode, targets.results) for mode in ["release", "san"]}

def judge_first(grade):
    """Build the evidence and declare every judge of this stage that has what it reads. Returns the modes that built clean."""
    if not grade.plan.get("build", True):
        _judge_sources(grade)
        _judge_facts(grade, None, {}, None)
        _judge_tests(grade, None, {}, [])
        return []
    targets = _targets(grade)
    found = build_evidence(grade.ctx, _wanted_first(grade, targets))
    _judge_sources(grade)
    facts = _facts(grade, targets, found) if wants(grade, FACTS) else None
    _judge_facts(grade, targets, found, facts)
    if not wants(grade, TESTED):
        _judge_tests(grade, None, {}, [])
        return []
    status = _status(found, targets)
    grade.judge(grade, "build", {"status": judge_build(grade, status, targets.results)})
    grade.driver["build"] = build_counts(grade, found, targets.results)
    clean = _clean(grade, targets, status)
    _judge_tests(grade, targets, found, clean)
    return clean

def judge_modes(grade):
    """`structure`, `mode-divergence`, `applicability`, `catalog`, `tests-msan` and `tests-tsan`: only when the tests built clean in release
    and san, as `first` found. The evidence of `first` is built already in this daemon, so it is read again here, not built."""
    targets = _targets(grade)
    found = build_evidence(grade.ctx, _wanted_first(grade, targets))
    if len(_clean(grade, targets, _status(found, targets))) != 2:
        return
    catalogs = _catalogs(grade) if wants(grade, ["catalog"]) else {}
    found.update(build_evidence(grade.ctx, _wanted_modes(grade, targets) + _wanted_catalogs(targets, catalogs)))
    facts = _facts(grade, targets, found) if wants(grade, FACTS) else None
    release = _results(grade, targets, found, "release")
    for mode in ["msan", "tsan"]:
        if wants(grade, ["tests-" + mode]):
            _judge_sanitizer(grade, targets, found, mode, _common(grade) | {"release": release})
    structure = None
    if wants(grade, STRUCTURE_READERS):
        structure = _judge_structure(grade, targets, found, facts, wants(grade, ["structure", "applicability"]))
    if wants(grade, ["mode-divergence"]):
        _judge_modes(grade, targets, found)
    if wants(grade, ["catalog"]):
        _judge_catalogs(grade, targets, found, catalogs, structure)
