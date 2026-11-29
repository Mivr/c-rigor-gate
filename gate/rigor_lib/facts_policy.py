"""The symbol policy (`policy/<product>.toml`). Gate-owned, so any defect is exit 2.

    [global]
    deny = ["kill", ...]            # symbols no product module may reference
    trusted = ["//ctest:ctest"]     # gate-owned modules: they export symbols, nothing is checked on them
    cast_module = "//core:core"     # the one module that may cast pointers (T040); a listed module, `structure` reads it
    allow_unions = ["//core:core"]  # modules that may define tagged unions (T041); listed modules, `structure` reads it
    [module."//core:core"]
    allow = ["memcpy"]              # external symbols this module may reference besides its deps' exports
    deny_exempt = ["open"]          # entries of global.deny it may use (implies allow)
    allow_builtins = ["__builtin_trap"]   # guarded builtins (semantic_table.GUARDED_BUILTINS) it may use
    allow_extensions = ["aligned"]  # guarded extensions (semantic_table.GUARDED_EXTENSIONS) it may use (T045)
    third_party = ["gate//third_party/mbedtls:mbedtls"]   # gate-owned libraries it may depend on
    level = "L3"                    # L1 is exempt from the exports check; see `exports`
    exports = ["core_add"]          # every external symbol the module may define (T033, gate `symbols`)
    system_libs = ["pthread"]       # sysroot libraries the module's c_library declares (`system_libs`, T095); exact match
    allow_mutable_data = false      # true: the module may define writable static data (data/bss/tls), T089
    owns_ui_objects = false         # true: the module may call a library's lifetime-ending exports and store its object pointers (check 59)
    impl = ["core/core.c"]          # the witness gates' implementation paths (T039); validated there, ignored here
    profile = ["pure", "parser"]    # the module's profiles (T127); accepted and ignored here, `rigor policy-check` reads it
    fuzz = true                     # the module must be fuzzed (T126); accepted and ignored here, the `fuzz` gate reads it
    fuzz_runs = 200000              # its budget in runs; same
    [module."//core:core".perf.lookup]   # a perf target and its class (T090); validated by perf_policy, used by the perf gate

`ram-budget.toml` next to the policy file is read with it (`ram_budget.py`).
"""

import tomllib
from dataclasses import dataclass

from rigor_lib import jsonio, perf_policy, ram_budget, semantic_table
from rigor_lib.errors import InternalError
from rigor_lib.facts_data import LABEL, SYMBOL, SYSTEM_LIBS


LEVELS = ("L1", "L2", "L3", "L4", "L5")


@dataclass(frozen=True)
class Module:
    allow: frozenset = frozenset()
    deny_exempt: frozenset = frozenset()
    allow_builtins: frozenset = frozenset()
    third_party: frozenset = frozenset()
    level: str = None       # None: not declared
    exports: frozenset = None   # None: no `exports` key
    allow_mutable_data: bool = False    # may define writable static data, local or external (T089)
    system_libs: frozenset = frozenset()    # the system libraries the module must declare, exactly (T095)
    guards: int = 0         # how many of the module's `rigor_require` guards no public call can make false (T131)
    allow_extensions: frozenset = frozenset()   # guarded keywords and attributes the module may use (T045)
    owns_ui_objects: bool = False   # may end the lifetime of a vendored library's heap objects and keep their pointers (check 59)


@dataclass(frozen=True)
class Policy:
    deny: frozenset
    trusted: frozenset
    modules: dict
    ram_budget: dict = None     # binary label -> max_bytes from the sibling ram-budget.toml; None: no such file


def _names(where, value, pattern=SYMBOL):
    if not isinstance(value, list) or not all(isinstance(v, str) and pattern.fullmatch(v) for v in value):
        raise InternalError("policy: %s must be a list of valid names" % where)
    if len(set(value)) != len(value):
        raise InternalError("policy: %s has duplicates" % where)
    return frozenset(value)


def _only(where, table, allowed):
    if not isinstance(table, dict) or not set(table) <= set(allowed):
        raise InternalError("policy: %s may only contain %s" % (where, sorted(allowed)))


def declared_guards(label, table):
    """`guards = N` of a module table (T131): a non-negative integer; absent means 0. Anything else is exit 2."""
    value = table.get("guards", 0)
    if type(value) is not int or value < 0:
        raise InternalError("policy: module %s: guards must be a non-negative integer" % label)
    return value


def _module(label, table, deny):
    where = "module %s" % label
    _only(where, table, ("allow", "deny_exempt", "allow_builtins", "allow_extensions", "third_party", "level", "exports", "impl",
                           "allow_mutable_data", "owns_ui_objects", "perf", "system_libs", "profile", "fuzz", "fuzz_runs", "guards"))
    perf_policy.parse_module(label, table)
    mutable_data = table.get("allow_mutable_data", False)
    if type(mutable_data) is not bool:
        raise InternalError("policy: %s allow_mutable_data must be true or false" % label)
    owns = table.get("owns_ui_objects", False)
    if type(owns) is not bool:
        raise InternalError("policy: %s owns_ui_objects must be true or false" % label)
    level = table.get("level")
    if level is not None and level not in LEVELS:
        raise InternalError("policy: %s level must be one of %s" % (label, ", ".join(LEVELS)))
    exports = _names(where + " exports", table["exports"]) if "exports" in table else None
    exempt = _names(where + " deny_exempt", table.get("deny_exempt", []))
    if not exempt <= deny:
        raise InternalError("policy: %s deny_exempt names symbols that are not denied: %s"
                            % (label, sorted(exempt - deny)))
    builtins = _names(where + " allow_builtins", table.get("allow_builtins", []))
    if not builtins <= set(semantic_table.GUARDED_BUILTINS):
        raise InternalError("policy: %s allow_builtins names unguarded builtins" % label)
    extensions = _names(where + " allow_extensions", table.get("allow_extensions", []))
    if not extensions <= set(semantic_table.GUARDED_EXTENSIONS):
        raise InternalError("policy: %s allow_extensions may only name %s"
                            % (label, list(semantic_table.GUARDED_EXTENSIONS)))
    third = _names(where + " third_party", table.get("third_party", []), LABEL)
    system_libs = _names(where + " system_libs", table.get("system_libs", []))
    if not system_libs <= set(SYSTEM_LIBS):
        raise InternalError("policy: %s system_libs may only name %s" % (label, list(SYSTEM_LIBS)))
    return Module(_names(where + " allow", table.get("allow", [])), exempt, builtins, third, level, exports,
                  mutable_data, system_libs, declared_guards(label, table), extensions, owns)


def load_policy(path):
    try:
        document = tomllib.loads(jsonio.read_bytes(path).decode("utf-8"))
    except (ValueError, UnicodeDecodeError) as exc:
        raise InternalError("%s is not valid TOML: %s" % (path, exc)) from exc
    _only("top level", document, ("global", "module", "sim", "soak"))   # `sim` and `soak`: sim_policy reads them
    glob = document.get("global")
    _only("[global]", glob, ("deny", "trusted", "cast_module", "allow_unions", "conv_module"))
    if "deny" not in glob:
        raise InternalError("policy: [global] needs `deny`")
    deny = _names("[global] deny", glob["deny"])
    trusted = _names("[global] trusted", glob.get("trusted", []), LABEL)
    tables = document.get("module", {})
    if not isinstance(tables, dict):
        raise InternalError("policy: [module] must be a table of tables")
    unions = glob.get("allow_unions", [])
    if not isinstance(unions, list) or not all(isinstance(u, str) and u in tables for u in unions):
        raise InternalError("policy: [global] allow_unions must list listed modules")
    if "cast_module" in glob and glob["cast_module"] not in tables:
        raise InternalError("policy: [global] cast_module must name a listed module")
    if "conv_module" in glob and glob["conv_module"] not in tables:
        raise InternalError("policy: [global] conv_module must name a listed module")
    modules = {}
    for label, table in tables.items():
        if not LABEL.fullmatch(label):
            raise InternalError("policy: bad module label %r" % label)
        modules[label] = _module(label, table, deny)
    if trusted & set(modules):
        raise InternalError("policy: a module cannot be both trusted and listed: %s"
                            % sorted(trusted & set(modules)))
    return Policy(deny, trusted, modules, ram_budget.load_sibling(path))
