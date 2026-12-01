"""The `structure` and `mode-divergence` steps of `rigor grade` (T032; backlog B1, B2, B3).

Both read facts that Buck2 makes on RE from the product's own targets; the product declares nothing:

  * `structure`: for every module that has sources, one `c_structure` target. A source file can only be
    named from its own package, so the targets are appended to the BUCK file of the module's package in
    the grading tree (after `buckfiles` has read the product's own files; the original bytes are put
    back when the step ends). The modules, sources, headers and dependencies come from `buck2 uquery`
    over the `c_facts` and `mutsrc` targets of the tree, never from the product's words. Header-only
    modules have no compile, so no target and no dependency edge (their text is read in every unit that
    includes it); the driver checks the real text of their headers itself (`refused-source`, #331). Tests and
    fuzz targets get facts and are not graded (T011). `rigor structure` decides, with a policy the gate writes:
    every built module, each held to the one table of structure_limits.py (#31).
  * `mode-divergence`: the release facts and the `san` twins (`<name>_facts_san`, rule `c_san_facts`)
    with their `[calls]` sub-targets, compared by `rigor facts --modes`. A twin that is missing is a
    finding, a malformed or one-sided directory is exit 2.

Both are NOT_RUN unless the `build` gate passed (a product that does not compile has no facts), and both
are cached Buck2 builds like every other step (`--uncached` applies).
"""

import os
import re

from rigor_lib import cells, grade_build, grade_context, grade_judge, grade_policy, grade_sanmodes, jsonio, modes_compare
from rigor_lib import modes_judge, structure, structure_judge
from rigor_lib.errors import InternalError

BUILD_FILE = "BUCK"
LOAD_LINE = 'load("@gate//rules:structure.bzl", "c_structure")\n'
RELEASE = "toolchains//:linux_release"
ANDROID = "toolchains//:android_release"
SAN = "toolchains//:linux_san"
FACTS_RULE = "c_facts"
STRUCTURE_FACTS_RULE = '"^(c_facts|c_android_facts)$"'   # a c_android_so's facts are read in the android mode (T-G2)
ANDROID_KIND = "c_android_so"
ANDROID_LOAD_LINE = 'load("@gate//rules:structure.bzl", "c_android_structure")\n'
SAN_RULE = "c_san_facts"
# The modes compared with release (T138): the mode, and the rule of its facts twins.
MODE_RULES = (("san", SAN_RULE), ("msan", "c_msan_facts"), ("tsan", "c_tsan_facts"))
PLATFORMS = {"san": SAN, "msan": "toolchains//:linux_msan", "tsan": "toolchains//:linux_tsan"}
KINDS = ("c_library", "c_binary", "c_test", "c_fuzz", "c_sim", ANDROID_KIND)
_ROOT = cells.DISPLAY + "//"
_GATE = "gate//"
_LABEL = re.compile(r"(%s|gate)//[A-Za-z0-9_./+-]*:[A-Za-z0-9_./+-]+" % re.escape(cells.DISPLAY))
_TAIL_CHARS = 4000


class Module:
    """One module with sources: what the generated `c_structure` target is made of."""

    def __init__(self, label, unit, kind, srcs, headers, deps):
        self.label, self.unit, self.kind = label, unit, kind
        self.srcs, self.headers, self.deps = tuple(srcs), tuple(headers), tuple(deps)


def _split(label):
    """`root//pkg:name` -> ("pkg", "name"); anything else is an internal error."""
    if not isinstance(label, str) or not label.startswith(_ROOT) or not _LABEL.fullmatch(label):
        raise InternalError("odd target label from buck2: %r" % (label,))
    package, _, name = label[len(_ROOT):].partition(":")
    return package, name


def _strings(label, entry, key):
    value = entry.get(key, [])
    if not isinstance(value, list) or not all(isinstance(item, str) for item in value):
        raise InternalError("%s: odd %s from buck2" % (label, key))
    return value


def _file_name(label, text):
    """`root//pkg/file.h` (how buck2 prints a source file) -> `file.h`, for a file of the package of `label`."""
    package, _ = _split(label)
    prefix = _ROOT + package + "/" if package else _ROOT
    if not text.startswith(prefix) or len(text) == len(prefix):
        raise InternalError("%s: a file of another package: %r" % (label, text))
    return text[len(prefix):]


def _dep_label(text):
    """The label a dependency is written as in the generated package, or None when it is not ours to
    graph (another cell than the product and the gate: `buckfiles` and `symbols` already refuse it)."""
    if text.startswith(_ROOT):
        return "//" + text[len(_ROOT):]
    return text if text.startswith(_GATE) else None


def parse_modules(facts, mutsrc):
    """-> (modules in label order, every module label including header-only ones).

    `facts`: the attributes of every `c_facts` target (`kind`, `srcs`, `facts_deps`, `unit`, `facts_name`);
    `mutsrc`: those of every `mutsrc` target (`headers`), whose name is the library's plus `_mutsrc`.
    """
    modules, _, every = parse_all(facts, mutsrc)
    return modules, every


def parse_all(facts, mutsrc):
    """-> (modules with sources in label order, header-only modules in label order (no sources, no unit, no deps), every
    module label). The arguments are those of `parse_modules`."""
    if not isinstance(facts, dict) or not isinstance(mutsrc, dict):
        raise InternalError("odd query output from buck2")
    headers = {}
    for label, entry in mutsrc.items():
        package, name = _split(label)
        if not name.endswith("_mutsrc") or not isinstance(entry, dict):
            raise InternalError("odd mutsrc target from buck2: %r" % (label,))
        headers["//%s:%s" % (package, name[:-len("_mutsrc")])] = [
            _file_name(label, h) for h in _strings(label, entry, "headers")]
    every, header_only, drafts = set(), {}, []
    for label, entry in sorted(facts.items()):
        package, _ = _split(label)
        if not isinstance(entry, dict) or entry.get("kind") not in KINDS or not isinstance(entry.get("facts_name"), str):
            raise InternalError("%s: odd c_facts attributes from buck2" % label)
        module = "//%s:%s" % (package, entry["facts_name"])
        every.add(module)
        srcs = _strings(label, entry, "srcs")
        if not srcs:
            header_only[module] = Module(module, None, entry["kind"], (), headers.get(module, []), ())
        else:
            drafts.append((module, label, entry, srcs))
    modules = []
    for module, label, entry, srcs in drafts:
        unit = entry.get("unit")
        if not isinstance(unit, str):
            raise InternalError("%s: no unit from buck2" % label)
        unit_package, unit_name = _split(unit)
        deps = sorted({d for d in (_dep_label(t) for t in _strings(label, entry, "facts_deps")) if d is not None}
                      - set(header_only))
        modules.append(Module(module, "//%s:%s" % (unit_package, unit_name), entry["kind"], srcs,
                              headers.get(module, []), deps))
    return modules, [header_only[label] for label in sorted(header_only)], every


def package_of(module):
    return module.label[len("//"):].partition(":")[0]


def file_path(module, name):
    """The tree-relative path of a file the module declares."""
    package = package_of(module)
    return package + "/" + name if package else name


def header_only_plan(modules):
    """The `header_only` entry of the structure plan (structure_judge): each header-only module's headers, as declared
    and as tree-relative paths."""
    return [{"label": m.label, "headers": [[name, file_path(m, name)] for name in m.headers]} for m in modules]


def target_name(module):
    return module.label.rpartition(":")[2] + "__structure"


def target_label(module):
    return "//%s:%s" % (package_of(module), target_name(module))


def _list(items):
    return "[%s]" % ", ".join(jsonio.canonical_dumps(item).decode("utf-8").strip() for item in items)


def _quoted(text):
    return jsonio.canonical_dumps(text).decode("utf-8").strip()


def call_text(module):
    """The `c_structure` call of one module, written in the BUCK file of its package."""
    if module.kind == ANDROID_KIND:
        return ("c_android_structure(\n    name = %s,\n    module = %s,\n    srcs = %s,\n    headers = %s,\n"
                "    deps = %s,\n    facts_name = %s,\n)\n"
                % (_quoted(target_name(module)), _quoted(":" + module.unit.rpartition(":")[2]), _list(module.srcs),
                   _list(module.headers), _list(module.deps), _quoted(module.label.rpartition(":")[2])))
    return ("c_structure(\n    name = %s,\n    module = %s,\n    srcs = %s,\n    headers = %s,\n"
            "    deps = %s,\n    kind = %s,\n    facts_name = %s,\n)\n"
            % (_quoted(target_name(module)), _quoted(":" + module.unit.rpartition(":")[2]), _list(module.srcs),
               _list(module.headers), _list(module.deps), _quoted(module.kind),
               _quoted(module.label.rpartition(":")[2])))


def extended_text(original, modules):
    """The BUCK file with the load first and the calls after it."""
    loads = LOAD_LINE + (ANDROID_LOAD_LINE if any(m.kind == ANDROID_KIND for m in modules) else "")
    return loads.encode("utf-8") + original + b"\n" + "\n".join(call_text(m) for m in modules).encode("utf-8")


def extend_build_files(tree, modules):
    """Append the targets to the BUCK files of the product's directory `tree` (#402: `grade_context.product_dir`); returns
    {path: (original bytes, mode)} for `restore_build_files`.

    A module whose unit is not in its own package would need a file of another package: refused."""
    originals = {}
    try:
        for package in sorted({package_of(m) for m in modules}):
            path = os.path.join(tree, package, BUILD_FILE)
            if not os.path.isfile(path) or os.path.islink(path):
                raise InternalError("no %s in the package %r" % (BUILD_FILE, package))
            data = jsonio.read_bytes(path)
            mode = os.stat(path).st_mode & 0o777
            originals[path] = (data, mode)
            here = [m for m in modules if package_of(m) == package]
            if any(m.unit.rpartition(":")[0] != "//" + package for m in here):
                raise InternalError("a unit outside its package in %r" % (package,))
            os.chmod(path, 0o644)
            with open(path, "wb") as handle:
                handle.write(extended_text(data, here))
    except BaseException:
        restore_build_files(originals)
        raise
    return originals


def restore_build_files(originals):
    for path, (data, mode) in originals.items():
        os.chmod(path, 0o644)
        with open(path, "wb") as handle:
            handle.write(data)
        os.chmod(path, mode)


def query_json(tree, expression, attributes):
    code, out, err = grade_build.run_buck(tree, ["uquery", expression, "--output-format", "json",
                                                 "--output-attribute", attributes])
    if code != 0:
        raise InternalError("buck2 uquery failed: %s" % err.strip()[-500:])
    return jsonio.strict_loads(out.encode("utf-8"))


def query_labels(tree, expression):
    code, out, err = grade_build.run_buck(tree, ["uquery", expression])
    if code != 0:
        raise InternalError("buck2 uquery failed: %s" % err.strip()[-500:])
    return sorted(line.strip() for line in out.splitlines() if line.strip())


def read_modules(tree):
    """`parse_all` of the tree's `c_facts` and `mutsrc` targets."""
    facts = query_json(tree, "kind(%s, //...)" % STRUCTURE_FACTS_RULE, "^(kind|srcs|facts_deps|unit|facts_name)$")
    mutsrc = query_json(tree, "kind(mutsrc, //...)", "^headers$")
    return parse_all(facts, mutsrc)


def run_build(g, platform, labels, tag):
    """Build `labels`. Returns (report results, metadata)."""
    report = os.path.join(g.work, "build-report-%s.json" % tag)
    if os.path.lexists(report):
        os.unlink(report)
    flags = ["--no-remote-cache"] if g.args.uncached else []
    code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", platform, "--keep-going",
                                                 "--build-report", report] + flags + labels)
    executed, cached = grade_build.action_counts(g.tree)
    metadata = {"executed_actions": executed, "cached_actions": cached, "exit_code": code}
    if code != 0:
        metadata["stderr_tail"] = err[-_TAIL_CHARS:]
    return grade_build.read_report(report, g.tree) or {}, metadata


def output_of(g, results, label, key="DEFAULT"):
    """The one artifact of a built target (or of its named sub-target output `key`); `label` is spelled
    `root//...` as the build report does."""
    entry = results.get(label)
    if entry is None or entry.get("success") != "SUCCESS":
        return None
    outputs = entry.get("outputs", {})
    if key not in outputs:
        return None
    return grade_build.output_path(g.tree, label, {"outputs": {"DEFAULT": outputs[key]}})


def fresh_dir(g, name):
    path = os.path.join(g.work, name)
    if os.path.lexists(path):
        grade_context.remove_tree(path)
    os.makedirs(path)
    return path


def copy_file(source, target):
    with open(target, "xb") as handle:
        handle.write(jsonio.read_bytes(source))


def structure_enabled(g):
    return g.status.get("assemble") == "PASS" and g.status.get("build") == "PASS"


def structure_gate(g):
    if not structure_enabled(g):
        return None   # no tree that compiles: nothing to read
    originals = {}
    try:
        plan, directory, driver = _plan_structure(g, originals)
    finally:
        restore_build_files(originals)
    return grade_judge.run(g, structure_judge, {
        "policy": grade_policy.policy_path(g), "plan": grade_judge.write_plan(g, structure.GATE_ID, "plan", plan),
        "tree": grade_context.product_dir(g.tree), "structure": directory}, driver)


def _plan_structure(g, originals):
    """The planner of `structure` (structure_judge): the modules from Buck2, and their `c_structure` targets built
    and copied. Returns (plan, the structure facts directory or None, the driver's metadata or None)."""
    modules, header_only, every = read_modules(g.tree)
    g.structure_modules = frozenset(m.label for m in modules)   # #34: the modules whose structure facts are expected
    plan = {"every": sorted(every), "modules": [m.label for m in modules], "built": [],
            "header_only": header_only_plan(header_only)}
    if not modules:
        return plan, None, None
    originals.update(extend_build_files(grade_context.product_dir(g.tree), modules))
    labels = [target_label(m) for m in modules]
    linux = [target_label(m) for m in modules if m.kind != ANDROID_KIND]
    results, metadata = run_build(g, RELEASE, linux, "structure") if linux else ({}, {"executed_actions": 0, "cached_actions": 0, "exit_code": 0})
    android = [target_label(m) for m in modules if m.kind == ANDROID_KIND]
    if android:
        # A c_android_so has no Linux build: its structure facts come from the android mode (NDK clang, NDK headers).
        more, extra = run_build(g, ANDROID, android, "structure-android")
        results = {**results, **more}
        for key in ("executed_actions", "cached_actions"):
            metadata[key] += extra[key]
        metadata["exit_code"] = metadata["exit_code"] or extra["exit_code"]
        if "stderr_tail" in extra:
            metadata["stderr_tail"] = metadata.get("stderr_tail", "") + extra["stderr_tail"]
    directory = fresh_dir(g, "structure-facts")
    for index, label in enumerate(labels):
        source = output_of(g, results, cells.DISPLAY + label)
        if source is None:
            continue
        copy_file(source, os.path.join(directory, "%03d.json" % index))
        plan["built"].append(modules[index].label)
    return plan, directory, metadata


# ---------------------------------------------------------------------------------------------
# mode-divergence
# ---------------------------------------------------------------------------------------------

def modes_gate(g):
    if not structure_enabled(g):
        return None
    return _modes(g)


def _build_mode(g, platform, labels, tag, directory):
    """Build each label and its `[calls]`; copy both. Returns the labels that built, and the metadata."""
    wanted = [text for label in labels for text in (label, label + "[calls]")]
    results, metadata = run_build(g, platform, wanted, tag)
    built = []
    for index, label in enumerate(labels):
        facts, calls = output_of(g, results, label), output_of(g, results, label, "calls")
        if facts is None or calls is None:
            continue
        copy_file(facts, os.path.join(directory, "%03d.json" % index))
        copy_file(calls, os.path.join(directory, "%03d.calls.json" % index))
        built.append(label)
    return built, metadata


def msan_blocked(release, blockers):
    """The release labels (`root//pkg:name_facts`, as buck2 prints them) whose module `msan_blockers` names: a target
    with a sysroot library beyond libc and pthread in its closure has no msan twin."""
    return [label for label in release if blockers.get(grade_sanmodes.facts_module(label)) is not None]


def _modes(g):
    """The planner of `mode-divergence` (modes_judge): the release facts and their twins from Buck2, built and copied."""
    release = query_labels(g.tree, "kind(%s, //...)" % FACTS_RULE)
    existing = {mode: query_labels(g.tree, "kind(%s, //...)" % rule) for mode, rule in MODE_RULES}
    plan = {"release": release, "existing": existing, "msan_blocked": [], "built": {}}
    roles = {role: None for role in modes_judge.ROLES}
    if not release:
        roles["plan"] = grade_judge.write_plan(g, modes_compare.GATE_ID, "plan", plan)
        return grade_judge.run(g, modes_judge, roles)
    plan["msan_blocked"] = msan_blocked(release, grade_sanmodes.msan_blockers(g.tree))
    twins = {mode: modes_judge.twins_of(release, mode, existing[mode], set(plan["msan_blocked"]))[0]
             for mode, _ in MODE_RULES}
    roles["release"] = fresh_dir(g, "modes-release")
    plan["built"]["release"], release_meta = _build_mode(g, RELEASE, release, "modes-release", roles["release"])
    driver = {"release": release_meta}
    for mode, _ in MODE_RULES:
        if not twins[mode]:
            driver[mode] = {"executed_actions": 0, "cached_actions": 0, "exit_code": 0}   # nothing to compare (msan: all blocked)
            continue
        roles[mode] = fresh_dir(g, "modes-" + mode)
        plan["built"][mode], driver[mode] = _build_mode(g, PLATFORMS[mode], twins[mode], "modes-" + mode, roles[mode])
    for counter in ("executed_actions", "cached_actions"):
        driver[counter] = release_meta[counter] + sum(driver[mode][counter] for mode, _ in MODE_RULES)
    complete = plan["built"]["release"] == release and all(plan["built"].get(mode, []) == twins[mode] for mode in twins)
    for mode, _ in MODE_RULES:
        if complete and twins[mode] and len(twins[mode]) != len(release):
            roles["release_" + mode] = _release_subset(g, roles["release"], release, twins[mode], mode)
    roles["plan"] = grade_judge.write_plan(g, modes_compare.GATE_ID, "plan", plan)
    return grade_judge.run(g, modes_judge, roles, driver)


def _release_subset(g, release_dir, release, twins, mode):
    """A directory with the release facts of the targets that have a twin in `mode` (the files are named by the
    index of the target among `release`, as `_build_mode` wrote them)."""
    directory = fresh_dir(g, "modes-release-" + mode)
    for index, label in enumerate(release):
        if modes_judge.twin(label, mode) in twins:
            for suffix in (".json", ".calls.json"):
                copy_file(os.path.join(release_dir, "%03d%s" % (index, suffix)),
                          os.path.join(directory, "%03d%s" % (index, suffix)))
    return directory
