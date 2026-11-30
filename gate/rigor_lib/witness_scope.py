"""Which modules the witness gates judge (P002, "Terms"): impl paths, test surface and the scope W.

* **judged modules**: the modules mutation applies to (`grade_mutants.mutated`: the product libraries the policy
  lists that have a source), decided from the facts of the layout, never from a declared level (#31).
* **impl paths**: `impl = ["core/core.c"]` per module in the gate-owned `policy.toml`; the paths an
  implementer may write and a witness replaces. A judged module without them is the error `impl-missing`.
* **test surface** of module m: every product path that is in no module's impl paths and lies in m's
  own package, or in the package of an unjudged library (a test kit or helper with no source of its own, or one
  the policy does not list) that m's own-package tests link. Those tests are the only ones that run against m's mutants
  (`grade_mutants.own_tests`), so a test of another package is not m's test surface; a kit they link
  is, wherever it lives, because no gate judges a kit on its own.
* **W**: by role, over the head's layout and the changed paths `merge_base..head`:
  `implementer` - the judged modules whose test surface changed; `test-author` - those plus the judged
  modules whose impl paths changed; `audit` - every judged module that has tests.

Packages are the directories of the targets in the layout; a path belongs to the deepest of them that
contains it. A directory with a BUCK file but no library, binary or test therefore counts toward the
enclosing package (more modules in W, never fewer). Pure functions; every malformed input is an
InternalError.
"""

from rigor_lib import contract, globs, grade_mutants, paths, witness_bundle
from rigor_lib.errors import InternalError
from rigor_lib.findings import finding

IMPL_KEY = "impl"


def _check_judged(judged):
    if not isinstance(judged, (list, tuple, set, frozenset)):
        raise InternalError("judged modules must be a collection of labels")
    for label in judged:
        if not isinstance(label, str) or not witness_bundle.LABEL.fullmatch(label):
            raise InternalError("bad judged module label: %r" % (label,))
    return frozenset(judged)


def _impl_globs(label, value):
    if not isinstance(value, list) or not value:
        raise InternalError("policy: module %s: impl must be a non-empty list of globs" % label)
    if not all(isinstance(item, str) for item in value):
        raise InternalError("policy: module %s: impl must hold only strings" % label)
    if len(set(value)) != len(value):
        raise InternalError("policy: module %s: duplicate impl globs" % label)
    for pattern in value:
        globs.compile_glob(pattern)  # a bad glob is an InternalError
    return list(value)


def impl_map(policy_table):
    """{label: [globs]} from the parsed policy document."""
    if not isinstance(policy_table, dict):
        raise InternalError("policy must be a table")
    modules = policy_table.get("module", {})
    if not isinstance(modules, dict) or not all(isinstance(t, dict) for t in modules.values()):
        raise InternalError("policy: [module] must be a table of tables")
    mapping = {}
    for label, table in modules.items():
        if IMPL_KEY not in table:
            continue
        if not witness_bundle.LABEL.fullmatch(label):
            raise InternalError("policy: bad module label %r" % (label,))
        mapping[label] = _impl_globs(label, table[IMPL_KEY])
    return mapping


def impl_missing(mapping, judged):
    """`impl-missing` (error) for every judged module without impl paths."""
    return [finding("impl-missing", module=label) for label in sorted(_check_judged(judged)) if label not in mapping]


def _check_paths(items, what):
    if not isinstance(items, (list, tuple, set, frozenset)):
        raise InternalError("%s must be a list of paths" % what)
    for path in items:
        reason = paths.unsafe_path_reason(path) if isinstance(path, str) else "not a string"
        if reason is not None:
            raise InternalError("bad path in %s %r: %s" % (what, path, reason))
    return sorted(set(items))


def _check_layout(layout):
    if not isinstance(layout, grade_mutants.Layout):
        raise InternalError("layout must be a grade_mutants.Layout")
    for label in layout.libs | layout.binaries | layout.tests:
        if label not in layout.deps:
            raise InternalError("layout has no deps for %s" % label)


def package_of(label):
    """"//a/b:c" -> "a/b"; "//:c" -> "" (the root package)."""
    if not isinstance(label, str) or not witness_bundle.LABEL.fullmatch(label):
        raise InternalError("bad target label %r" % (label,))
    return label[2:label.index(":")]


def _packages(layout):
    labels = set(layout.libs | layout.binaries | layout.tests)
    for deps in layout.deps.values():
        labels.update(deps)
    return {package_of(label) for label in labels}


def _owning_package(packages, path):
    best = None
    for package in packages:
        if package == "" or path.startswith(package + "/"):
            if best is None or len(package) > len(best):
                best = package
    return best


def _modules(layout):
    return sorted(layout.libs | layout.binaries)


def _direct_tests(layout, module):
    return list(grade_mutants.direct_tests(layout, module))


def _unjudged_linked(layout, module, judged):
    """The product libraries that MODULE's own-package tests link (the closure of their deps) and that no
    gate judges on their own (not in JUDGED). Test kits and helpers; a change to one changes what the
    module's tests check. A judged library is not one of them: its own package puts it in W."""
    links = layout.deps if layout.links is None else layout.links
    seen = set()
    stack = [d for t in grade_mutants.own_tests(layout, module) for d in links[t]]
    while stack:
        label = stack.pop()
        if label in seen or not label.startswith("//"):
            continue
        seen.add(label)
        stack.extend(links.get(label, ()))
    return sorted(d for d in seen if d != module and d in layout.libs and d not in judged)


def test_surface(layout, impl_map_, paths_, judged=()):
    """{module: [paths of `paths_` in its test surface]} for every library and binary of the layout.
    `judged` tells which libraries are judged; without it every linked library counts as a kit
    (more paths, never fewer)."""
    _check_layout(layout)
    judged = _check_judged(judged)
    compiled = witness_bundle.compile_impl_map(impl_map_)
    candidates = [p for p in _check_paths(paths_, "paths")
                  if not any(globs.matches(g, p) for patterns in compiled.values() for g in patterns)]
    packages = _packages(layout)
    owner = {p: _owning_package(packages, p) for p in candidates}
    surface = {}
    for module in _modules(layout):
        wanted = {package_of(module)} | {package_of(d) for d in _unjudged_linked(layout, module, judged)}
        surface[module] = [p for p in candidates if owner[p] in wanted]
    return surface


def _impl_changed(compiled, module, changed):
    return any(globs.matches(g, p) for g in compiled.get(module, []) for p in changed)


def scope(role, changed_paths, layout, impl_map_, judged):
    """The sorted list W of module labels the witness gates judge, from the JUDGED modules."""
    if role not in contract.ROLES:
        raise InternalError("unknown role %r" % (role,))
    listed = _check_judged(judged)
    changed = _check_paths(changed_paths, "changed paths")
    surface = test_surface(layout, impl_map_, changed, listed)
    compiled = witness_bundle.compile_impl_map(impl_map_)
    judged = [m for m in _modules(layout) if m in listed]
    if role == contract.ROLE_AUDIT:
        return [m for m in judged if _direct_tests(layout, m)]
    chosen = [m for m in judged if surface[m]]
    if role == contract.ROLE_TEST_AUTHOR:
        chosen += [m for m in judged if _impl_changed(compiled, m, changed)]
    return sorted(set(chosen))
