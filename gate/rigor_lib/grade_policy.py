"""`products/<p>/policy.toml` as `rigor grade` reads it: one gate-owned file, read whole by every consumer.

The symbol and semantic-suppression gates read it with `facts_policy` (`allow`, `deny_exempt`, `allow_builtins`,
`exports` per module). The mutants gate reads which modules the policy lists, and the witness gates (T039) read
`impl`, the implementation paths a witness replaces:

    [module."//core:core"]
    impl = ["core/core.c"]       # globs; required for every mutated module (finding `impl-missing`), docs/witness.md
    allow = ["memcpy"]

There are no rigor levels (#31): no table says how strictly its module is graded (`obsolete_level`).

Any defect in the file is exit 2, as for the other gate-owned files.
"""

import os
import tomllib

from rigor_lib import jsonio
from rigor_lib.errors import InternalError


def policy_path(g):
    return os.path.join(os.path.dirname(g.args.product), "policy.toml")


def _load(path):
    if not os.path.isfile(path):
        raise InternalError("missing %s" % path)
    try:
        return tomllib.loads(jsonio.read_bytes(path).decode("utf-8"))
    except (ValueError, UnicodeDecodeError) as exc:
        raise InternalError("%s is not valid TOML: %s" % (path, exc)) from exc


def load_document(path):
    """The parsed policy document (`witness_scope.impl_map` reads the `impl` keys from it)."""
    return _load(path)


def module_tables(document):
    modules = document.get("module", {})
    if not isinstance(modules, dict) or not all(isinstance(t, dict) for t in modules.values()):
        raise InternalError("policy: [module] must be a table of tables")
    return modules


def load_modules(path):
    """The sorted labels of every module table of the policy."""
    return sorted(module_tables(_load(path)))


def load_allow_unions(path):
    """The labels `[global] allow_unions` lists (T041): the modules that may declare tagged unions."""
    listed = _load(path).get("global", {}).get("allow_unions", [])
    if not isinstance(listed, list) or not all(isinstance(label, str) for label in listed):
        raise InternalError("policy: [global] allow_unions must be a list of module labels")
    return listed
