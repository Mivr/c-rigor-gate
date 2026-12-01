"""The product checks of `rigor grade` (T004 gates): `buckfiles`, `semantic-suppressions`, `symbols`.

They run after `assemble` and before `build`. `buckfiles` reads the product files of the tree (not
the gate's own). The two fact gates share one Buck2 build of every `*_facts` target (release) plus
the gate's `ctest_facts` and the libc export list; the policy is `products/<p>/policy.toml` (both gates
read it whole), next to `product.toml` (gate-owned, never read from the product). If the facts cannot be built (for example
the product does not compile) the fact gates are NOT_RUN, which fails the verdict; the `build` gate
reports why.
"""

import os
import shutil
import sys
from dataclasses import dataclass

from rigor_lib import buckfiles, buckfiles_judge, facts_data, facts_symbols, facts_threads, layering, layering_check
from rigor_lib import layering_judge
from rigor_lib import grade_build, grade_context, grade_judge, grade_policy, facts_third_party, grade_toolchain
from rigor_lib import grade_sanmodes, semantic_judge, symbols_judge
from rigor_lib.errors import InternalError

FACTS_KIND = "c_facts"
ANDROID_FACTS_KIND = "c_android_facts"   # the facts of every c_android_so (T-G2), built in the android mode
ANDROID_SO_KIND = "android_so"           # the rule the c_android_so macro makes its output with
ANDROID_APK_CHECK_KIND = "apk_check"     # the rule of every c_apk's `<name>_check` (T-G3)
CTEST_FACTS = "gate//ctest:ctest_facts"
LIBC_TARGET = "toolchains//:libc_symbols"
LIBC_ANDROID_TARGET = "toolchains//:libc_symbols_android"
PLATFORM = "toolchains//:linux_release"
ANDROID_PLATFORM = "toolchains//:android_release"


@dataclass(frozen=True)
class FactsBuild:
    directory: str   # one *.json per facts target
    libc: str        # the libc export list
    metadata: dict
    libc_android: str = None   # the NDK's export list, read for the facts of a c_android_so; None: the product has none


def buckfiles_gate(g):
    """The planner of `buckfiles` (buckfiles_judge): the product files of the tree, copied into a view of their own."""
    if g.status.get("assemble") != "PASS":
        return None
    return grade_judge.run(g, buckfiles_judge, buckfiles_inputs(g))


def buckfiles_inputs(g, files=None):
    """The roles of `buckfiles`: the product files of the tree copied into `<work>/tmp/product-view` (or, from the graph
    engine, written there from `files`, {path: bytes} of the same files, graph_judges.product_files), and the plan."""
    view = os.path.join(g.work, "tmp", "product-view")
    for path in g.product_paths:
        target = os.path.join(view, path)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        if files is None:
            shutil.copyfile(os.path.join(grade_context.product_dir(g.tree), path), target)
        else:
            with open(target, "xb") as handle:
                handle.write(files[path])
    os.makedirs(view, exist_ok=True)
    plan = grade_judge.write_plan(g, buckfiles.GATE_ID, "plan", {"product_paths": g.product_paths})
    return {"view": view, "plan": plan, "product": g.args.product, "gitfacts": g.gitfacts,
            "third_party": facts_third_party.DEFAULT_DIR}


def _artifacts(g, labels, results):
    """({label: artifact path}, [labels that did not build])."""
    bad, found = [], {}
    for label in labels:
        entry = results.get(label)
        path = None
        if entry is not None and entry.get("success") == "SUCCESS":
            path = grade_build.output_path(g.tree, label, entry)
        if path is None:
            bad.append(label)
        found[label] = path
    return found, bad


def _copy_facts(found, labels, directory, start):
    """Copy the artifact of every label to `directory` as <start + index>.json."""
    os.makedirs(directory, exist_ok=True)
    for index, label in enumerate(labels):
        shutil.copyfile(found[label], os.path.join(directory, "%03d.json" % (start + index)))


def build_facts(g):
    """Build the facts once. Returns a FactsBuild, or a string (why not) for the fact gates."""
    if g.facts is not None:
        return g.facts
    g.facts = _build_facts(g)
    if isinstance(g.facts, str):
        print("facts          not built: %s" % g.facts, file=sys.stderr)
    return g.facts


def _build_facts(g):
    code, out, err = grade_build.run_buck(g.tree, ["uquery", "kind(%s, //...)" % FACTS_KIND])
    if code != 0:
        return "query failed: %s" % err.strip()[-500:]
    labels = sorted(line.strip() for line in out.splitlines() if line.strip())
    # B12: the facts of every gate-owned library a product may use (`<label>_symbols`), trusted by name.
    labels += sorted(label + "_symbols" for label in facts_third_party.load().trusted)
    labels += [CTEST_FACTS]
    report = os.path.join(g.work, "build-report-facts.json")
    flags = ["--no-remote-cache"] if g.args.uncached else []
    code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", PLATFORM,
                                                 "--keep-going", "--build-report", report] + flags
                                        + labels + [LIBC_TARGET])
    executed, cached = grade_build.action_counts(g.tree)
    results = grade_build.read_report(report, g.tree)
    if code != 0 or results is None:
        return "build failed: %s" % err.strip()[-500:]
    found, bad = _artifacts(g, labels + [LIBC_TARGET], results)
    if bad:
        return "no output for %s" % ", ".join(bad)
    directory = os.path.join(g.work, "facts")
    _copy_facts(found, labels, directory, 0)
    libc = os.path.join(g.work, "libc.symbols")
    shutil.copyfile(found[LIBC_TARGET], libc)
    android = _android_facts(g, directory, len(labels), flags)
    if isinstance(android, str):
        return android
    metadata = {"facts_targets": len(labels), "executed_actions": executed, "cached_actions": cached}
    if android is None:
        return FactsBuild(directory, libc, metadata)
    metadata["android_facts_targets"] = android["targets"]
    metadata["executed_actions"] += android["executed"]
    metadata["cached_actions"] += android["cached"]
    return FactsBuild(directory, libc, metadata, android["libc"])


def _android_facts(g, directory, start, flags):
    """The facts of every c_android_so, built in the android mode. None: the product has none; a string: why not.

    A c_android_so has no Linux build, so nothing of it reaches the release facts; without these it would escape the
    fact gates. Each `android_so` must have its `<name>_facts` (the macro makes both; this refuses anything else), and
    the shared objects are built too (their link and their ELF check), and so is the `_check` of every `c_apk` (its APK is packaged, aligned, signed and checked: T-G3), and a build failure is a reason like the release one: the fact gates are NOT_RUN, which fails the verdict."""
    code, out, err = grade_build.run_buck(g.tree, ["uquery", "kind(%s, //...)" % ANDROID_FACTS_KIND])
    if code != 0:
        return "android query failed: %s" % err.strip()[-500:]
    labels = sorted(line.strip() for line in out.splitlines() if line.strip())
    code, out, err = grade_build.run_buck(g.tree, ["uquery", "kind(%s, //...)" % ANDROID_SO_KIND])
    if code != 0:
        return "android query failed: %s" % err.strip()[-500:]
    shared = sorted(line.strip() for line in out.splitlines() if line.strip())
    code, out, err = grade_build.run_buck(g.tree, ["uquery", "kind('^%s$', //...)" % ANDROID_APK_CHECK_KIND])
    if code != 0:
        return "android query failed: %s" % err.strip()[-500:]
    apk_checks = sorted(line.strip() for line in out.splitlines() if line.strip())
    missing = [label for label in shared if label + "_facts" not in labels]
    if missing:
        return "c_android_so without facts: %s" % ", ".join(missing)
    if not labels:
        return None
    report = os.path.join(g.work, "build-report-facts-android.json")
    code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", ANDROID_PLATFORM,
                                                 "--keep-going", "--build-report", report] + flags
                                        + labels + shared + apk_checks + [LIBC_ANDROID_TARGET])
    executed, cached = grade_build.action_counts(g.tree)
    results = grade_build.read_report(report, g.tree)
    if code != 0 or results is None:
        return "android build failed: %s" % err.strip()[-500:]
    found, bad = _artifacts(g, labels + [LIBC_ANDROID_TARGET], results)
    if bad:
        return "no output for %s" % ", ".join(bad)
    _copy_facts(found, labels, directory, start)
    libc = os.path.join(g.work, "libc-android.symbols")
    shutil.copyfile(found[LIBC_ANDROID_TARGET], libc)
    return {"libc": libc, "targets": len(labels), "executed": executed, "cached": cached}


def _fact_gate(g, module, roles=lambda built: {}):
    """The planner of a fact gate: the facts built once, then `module` judges them with the policy, the third-party
    lists and `roles(built)`; the build's metadata (target and action counts) is the driver's."""
    if g.status.get("assemble") != "PASS":
        return None
    built = build_facts(g)
    if isinstance(built, str):
        return None
    return grade_judge.run(g, module, fact_inputs(g, built, roles), built.metadata)


def fact_inputs(g, built, roles=lambda built: {}):
    """The roles of a fact gate over the facts `built`: the facts, the policy, the third-party lists and `roles(built)`."""
    inputs = {"facts": built.directory, "policy": grade_policy.policy_path(g), "third_party": facts_third_party.DEFAULT_DIR}
    inputs.update(roles(built))
    return inputs


def semantic_gate(g):
    return _fact_gate(g, semantic_judge)


def threads_plan(g, built, declared=None):
    """{"declared": {test module: its `threads` declaration}} from Buck2 when the facts hold a test (none: {}), or
    {"error": why}, which symbols_judge raises where the gate always failed with it. `declared()` gives the
    declarations (default: a query of the tree; the graph engine answers it from stage Q)."""
    if not any(item.kind == facts_threads.TEST_KIND for item in facts_data.load_facts_dir(built.directory).values()):
        return {"declared": {}}
    try:
        return {"declared": declared() if declared is not None else grade_sanmodes.declared_threads(g.tree)}
    except InternalError as exc:
        return {"error": str(exc)}


def symbols_roles(g, declared=None):
    """`roles(built)` of `symbols` (`fact_inputs`): the libc lists and the threads plan (`threads_plan`)."""
    def roles(built):
        return {"libc": built.libc, "libc_android": built.libc_android,
                "threads": grade_judge.write_plan(g, facts_symbols.GATE_ID, "threads", threads_plan(g, built, declared))}
    return roles


def symbols_gate(g):
    """`symbols`, plus the `threads` declaration of every test against its own objects (`facts_threads`, T138)."""
    return _fact_gate(g, symbols_judge, symbols_roles(g))


ARCHITECTURE_FILE = layering.FILE_NAME
NO_ARCHITECTURE = layering_judge.NO_ARCHITECTURE


def layering_gate(g):
    """Gate `layering` (T087): the facts against `products/<p>/architecture.toml`, next to `product.toml`.

    A product without the file has no contract: the judge says PASS with info `no-architecture` (a NOT_RUN would fail
    every product that has none), before any facts are looked at."""
    path = os.path.join(os.path.dirname(g.args.product), ARCHITECTURE_FILE)
    if not os.path.isfile(path):
        return grade_judge.run(g, layering_judge, {role: None for role in layering_judge.ROLES})
    layering.load(path)   # a defect of the file is exit 2 before anything else, as before the toolchain check

    def judged(grading):
        return _fact_gate(grading, layering_judge, lambda built: {"architecture": path})
    return grade_toolchain.needs_toolchain(layering_check.GATE_ID, judged)(g)
