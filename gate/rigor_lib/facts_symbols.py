"""Gate `symbols`: what the objects define and reference, against the gate-owned policy.

A product module may reference only symbols that its declared deps define, or that its policy
entry allows; a global deny list names what no product module may touch at all (process control,
clock, environment, files, network, ...). It may not define a symbol the C library or a trusted
gate module (ctest) exports, which would interpose it. Trusted modules are the gate's own code.

Gate-owned third-party libraries (`facts_third_party`) are trusted the same way, with two additions:
a module may depend on one only if its policy entry lists the label (`third_party = [...]`), and the
exports of the library, computed by the build from its objects, are reserved together with the
reserved prefixes (`mbedtls_`, `psa_`, `srv_`, `tls_peer_`), so no product can define a name the library owns.
A library that only tests may use (`ALLOWED_TEST_LABELS`) must not be reached by anything but a `c_test`.
"""

from rigor_lib import facts_rt, facts_third_party, ram_budget
from rigor_lib.facts_data import WRITABLE
from rigor_lib.facts_policy import Module
from rigor_lib.findings import SEVERITY_ERROR, SEVERITY_INFO, GateResult, finding

GATE_ID = "symbols"


def policy_coverage_findings(facts_by_label, policy):
    found = []
    for label in sorted(facts_by_label):
        if label not in policy.trusted and label not in policy.modules:
            found.append(finding("module-not-in-policy", target=label))
    for label in sorted(set(policy.modules) - set(facts_by_label)):
        found.append(finding("policy-module-without-facts", target=label))
    for label in sorted(policy.trusted - set(facts_by_label)):
        found.append(finding("trusted-module-without-facts", target=label))
    return found


def exports_of(facts):
    return frozenset().union(*(unit.defined for unit in facts.units)) if facts.units else frozenset()


def dep_exports(facts, facts_by_label, libs, module, found):
    exports = {}   # symbol -> the first dep (in label order) that defines it
    for dep in sorted(facts.deps):
        if facts_rt.is_require(dep):
            continue    # gate//rt:require (T128): exports nothing and needs no facts or policy entry
        if dep in libs:
            if facts_third_party.canonical(dep) in module.third_party:
                owner = libs[dep]
            else:
                found.append(finding("third-party-not-permitted", target=facts.label, dep=dep))
                continue
        elif dep in facts_by_label:
            owner = facts_by_label[dep]
        else:
            found.append(finding("missing-dep-facts", target=facts.label, dep=dep))
            continue
        for symbol in exports_of(owner):
            exports.setdefault(symbol, dep)
    return exports


def unit_findings(facts, unit, module, policy, allowed, own, reserved, prefixes):
    where = {"target": facts.label, "unit": unit.name}
    found = []
    for symbol in sorted(s for s in unit.defined if s in reserved or s.startswith(prefixes)):
        found.append(finding("symbol-collision", symbol=symbol, **where))
    for symbol in sorted(unit.weak):
        found.append(finding("weak-symbol", symbol=symbol, **where))
    called = {name for name, _file, _line in unit.libc_calls}
    for symbol in sorted((unit.undefined | called) - own):
        if symbol in policy.deny and symbol not in module.deny_exempt:
            found.append(finding("denied-symbol", symbol=symbol, **where))
        elif symbol not in allowed and symbol not in module.allow and symbol not in module.deny_exempt:
            found.append(finding("undeclared-symbol", symbol=symbol, **where))
    return found


def unused_allow_findings(facts, module, allowed, own):
    """T085: policy entries that grant nothing, as info (never changes a PASS/FAIL).

    An `allow` or `deny_exempt` entry no object of the module references is unused (a module with no objects
    reports every entry); an `allow` entry a dependency's exports already cover grants nothing either.
    """
    used = frozenset().union(*(unit.undefined | {c[0] for c in unit.libc_calls} for unit in facts.units)) - own \
        if facts.units else frozenset()
    found = []
    for kind, entries in (("allow", module.allow), ("deny_exempt", module.deny_exempt)):
        for symbol in sorted(entries):
            if symbol not in used:
                reason = "not referenced"
            elif kind == "allow" and symbol in allowed:
                reason = "covered by " + allowed[symbol]
            else:
                continue
            found.append(finding("unused-allow", severity=SEVERITY_INFO, target=facts.label, list=kind,
                                 symbol=symbol, reason=reason))
    return found


def export_findings(facts, module):
    """The exports policy (T033, R003 G7): what a module defines against its gate-owned `exports` list.

    L1 is exempt. A module whose table has neither `level` nor `exports` is not checked (a legacy table).
    Any `exports` key, or a declared level above L1, arms it; with no level declared the level is L3.
    """
    level = module.level or "L3"
    if level == "L1" or (module.level is None and module.exports is None):
        return []
    strict = level != "L2"
    severity = SEVERITY_ERROR if strict else SEVERITY_INFO
    if module.exports is None:
        # Fail closed at L3: no list means nothing can be compared, which is never a pass.
        return [finding("exports-missing", severity=severity, target=facts.label)]
    found = []
    for unit in facts.units:
        where = {"target": facts.label, "unit": unit.name}
        for symbol in sorted(unit.defined - module.exports):
            found.append(finding("unexpected-export", symbol=symbol, **where))
        for symbol in sorted(unit.mutable):
            found.append(finding("mutable-global-export", severity=severity, symbol=symbol, **where))
    return found


def system_lib_findings(facts, module):
    """`system-lib-*` (T095): the `system_libs` a `c_library` declares against the `system_libs` its policy entry
    allows. Both directions are errors: a declaration the policy does not allow, and an allow nothing declares."""
    found = []
    for lib in sorted(facts.system_libs - module.system_libs):
        found.append(finding("system-lib-not-allowed", target=facts.label, lib=lib))
    for lib in sorted(module.system_libs - facts.system_libs):
        found.append(finding("system-lib-not-declared", target=facts.label, lib=lib))
    return found


TEST_KINDS = ("c_test", "c_fuzz")


def mutable_data_findings(facts, module):
    """`mutable-data` (T089): a module that may not hold writable static data defines some.

    Every defined data object counts, `static` ones at file or function scope as well as external ones, in a
    `data`, `bss` or `tls` section (read-only data, including `.data.rel.ro`, never does). Tests and fuzzers
    are exempt; a testkit library is not, so a product that wants a mutable testkit says so in its policy.
    """
    if module.allow_mutable_data or facts.kind in TEST_KINDS:
        return []
    found = []
    for unit in facts.units:
        for name, size, section, local in sorted(unit.data):
            if section in WRITABLE:
                found.append(finding("mutable-data", target=facts.label, unit=unit.name, symbol=name,
                                     size=size, section=section, local=local))
    return found


def lifetime_findings(facts, module, third):
    """`third-party-lifetime-call` and `third-party-pointer-stored` (check 59): the exports of a vendored library that
    free or rebuild objects in its heap, and its heap object types kept in a member, a file-scope object or a
    typedef, belong to the modules the policy marks `owns_ui_objects`. Tests and fuzzers are exempt."""
    if module.owns_ui_objects or facts.kind in TEST_KINDS:
        return []
    found = []
    for unit in facts.units:
        where = {"target": facts.label, "unit": unit.name}
        called = {name for name, _file, _line in unit.libc_calls}
        for symbol in sorted((unit.undefined | called) & third.lifetime_exports):
            found.append(finding("third-party-lifetime-call", symbol=symbol, **where))
        for fact, file, line in sorted(unit.stored):
            kind, name = fact.split(" ")
            if name in third.lifetime_types:
                found.append(finding("third-party-pointer-stored", symbol=name, storage=kind, file=file, line=line,
                                     **where))
    return found


def escape_findings(facts, third):
    """`stack-address-escape` (check 64): the address of an automatic object returned, stored outside the function's own
    frame, or passed to a registration function of a vendored library. Every module is judged, tests included."""
    found = []
    registered = third.registration_calls if third is not None else frozenset()
    for unit in facts.units:
        for site, file, line in sorted(unit.escapes):
            if site.startswith("call ") and site[5:] not in registered:
                continue
            found.append(finding("stack-address-escape", target=facts.label, unit=unit.name, site=site.split(" ")[0],
                                 callee=site[5:] if site.startswith("call ") else "", file=file, line=line))
    return found


def uninit_findings(facts):
    """`uninitialised-declaration` (check 65): an automatic object declared without an initialiser. Every module is judged."""
    return [finding("uninitialised-declaration", target=facts.label, unit=unit.name, variable=name, file=file, line=line)
            for unit in facts.units for name, file, line in sorted(unit.uninit)]


ANDROID_KINDS = ("c_android_so",)


def run(facts_by_label, policy, libc, third=None, libc_android=None):
    """`libc_android`: the NDK export list, reserved for the facts of the Android kinds instead of `libc` (T-G2).
    Without one, an Android kind is judged against `libc` (which still reserves glibc names)."""
    third = facts_third_party.load() if third is None else third
    facts_third_party.check_policy(policy, third)
    products, libs, found = facts_third_party.split(facts_by_label, third)
    found.extend(policy_coverage_findings(products, policy))
    found.extend(facts_third_party.test_only_findings(products, third))
    reserved = set()
    for label in policy.trusted & set(products):
        reserved |= exports_of(products[label])
    for lib in libs.values():
        reserved |= exports_of(lib)
    reserved_android = reserved | set(libc if libc_android is None else libc_android)
    reserved |= set(libc)
    prefixes = tuple(third.prefixes)
    units = 0
    for label in sorted(products):
        if label in policy.trusted:
            continue
        facts = products[label]
        module = policy.modules.get(label, Module())
        allowed = dep_exports(facts, products, libs, module, found)
        own = exports_of(facts)
        for unit in facts.units:
            units += 1
            found.extend(unit_findings(facts, unit, module, policy, allowed, own,
                                       reserved_android if facts.kind in ANDROID_KINDS else reserved, prefixes))
        found.extend(unused_allow_findings(facts, module, allowed, own))
        found.extend(export_findings(facts, module))
        found.extend(system_lib_findings(facts, module))
        found.extend(mutable_data_findings(facts, module))
        found.extend(lifetime_findings(facts, module, third))
        found.extend(escape_findings(facts, third))
        found.extend(uninit_findings(facts))
    budget_found, ram = ram_budget.findings(products, libs, policy.ram_budget)
    found.extend(budget_found)
    return GateResult(GATE_ID, found, {"targets": len(products), "libraries": len(libs), "units": units,
                                       "ram": ram})
