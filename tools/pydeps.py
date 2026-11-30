#!/usr/bin/env python3
"""The module graph of the gate's Python library (#360). Stdlib only; run as `python3 -I tools/pydeps.py ...`.

    tools/pydeps.py --check [--package DIR]          exit 1 and list every way BUCK and the imports differ
    tools/pydeps.py --closures [--package DIR]       the `rigor_py_closure` targets, one name per line
    tools/pydeps.py --closure NAME [--package DIR]   the files of that closure as the rule lays them out

DIR is the package directory relative to the repository root (default gate/rigor_lib). See docs/rigor-py.md.
"""

import argparse
import ast
import os
import sys
from dataclasses import dataclass

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACKAGE = "gate/rigor_lib"
INIT = "__init__.py"
IGNORED_CALLS = ("load", "export_file")
TARGET_KEYS = {"name", "srcs", "deps", "resources"}
CLOSURE_KEYS = {"name", "main"}


class BuckError(Exception):
    pass


@dataclass(frozen=True)
class Target:
    name: str
    srcs: tuple
    deps: tuple
    resources: tuple


@dataclass(frozen=True)
class Library:
    root: str
    package: str
    targets: dict
    closures: dict

    @property
    def python_package(self):
        return self.package.rsplit("/", 1)[-1]

    def source_path(self, src):
        return os.path.join(self.root, self.package, src)

    def placed(self, src):
        return "%s/%s" % (self.package, src)


def read_text(path):
    with open(path, encoding="utf-8") as handle:
        return handle.read()


def top_level_calls(path):
    for node in ast.parse(read_text(path), path).body:
        if isinstance(node, ast.Expr) and isinstance(node.value, ast.Call) and isinstance(node.value.func, ast.Name):
            yield node.value.func.id, node.value
        else:
            yield None, node


def literal_keywords(path, call, allowed):
    try:
        found = {item.arg: ast.literal_eval(item.value) for item in call.keywords}
    except ValueError as error:
        raise BuckError("%s:%d: %s() takes literal arguments only" % (path, call.lineno, call.func.id)) from error
    if "name" not in found or not set(found) <= allowed:
        raise BuckError("%s:%d: %s() takes a name and only %s" % (path, call.lineno, call.func.id, sorted(allowed)))
    return found


def local_name(path, label):
    if not isinstance(label, str) or not label.startswith(":") or len(label) == 1:
        raise BuckError("%s: %r is not a target of this package" % (path, label))
    return label[1:]


def make_target(path, call):
    found = literal_keywords(path, call, TARGET_KEYS)
    name = found["name"]
    srcs = tuple(found.get("srcs") or [name + ".py"])
    deps = tuple(local_name(path, dep) for dep in found.get("deps", []))
    return Target(name, srcs, deps, tuple(found.get("resources", [])))


def add_unique(path, names, name, value):
    if name in names:
        raise BuckError("%s: target %s is declared twice" % (path, name))
    names[name] = value


def load_library(root=ROOT, package=PACKAGE):
    path = os.path.join(root, package, "BUCK")
    targets, closures, names = {}, {}, {}
    for kind, node in top_level_calls(path):
        if kind == "rigor_py":
            target = make_target(path, node)
            add_unique(path, names, target.name, kind)
            targets[target.name] = target
        elif kind == "rigor_py_closure":
            found = literal_keywords(path, node, CLOSURE_KEYS)
            add_unique(path, names, found["name"], kind)
            closures[found["name"]] = local_name(path, found.get("main"))
        elif kind not in IGNORED_CALLS:
            raise BuckError("%s:%d: only load, export_file, rigor_py and rigor_py_closure belong here" % (path, node.lineno))
    return Library(root, package, targets, closures)


def disk_modules(library):
    directory = os.path.join(library.root, library.package)
    return sorted(name[:-3] for name in os.listdir(directory) if name.endswith(".py") and name != INIT)


def owners(library):
    found = {}
    for target in library.targets.values():
        for src in target.srcs:
            found.setdefault(src[:-3], []).append(target.name)
    return found


def source_errors(library, target):
    errors = []
    for src in target.srcs:
        if not src.endswith(".py") or "/" in src or src == INIT:
            errors.append("%s: src %s is not a module file of the package" % (target.name, src))
        elif not os.path.isfile(library.source_path(src)):
            errors.append("%s: src %s does not exist" % (target.name, src))
    return errors


def ownership_errors(library):
    errors = [error for target in library.targets.values() for error in source_errors(library, target)]
    owned = owners(library)
    for module in disk_modules(library):
        if len(owned.get(module, [])) != 1:
            errors.append("%s.py: must be a src of exactly one rigor_py, is one of %s" % (module, owned.get(module, [])))
    known = set(library.targets)
    for target in library.targets.values():
        errors += ["%s: dep :%s is no rigor_py of the package" % (target.name, dep) for dep in target.deps if dep not in known]
    errors += ["%s: main :%s is no rigor_py of the package" % (name, main)
               for name, main in library.closures.items() if main not in known]
    return errors


def parse_module(library, src):
    return ast.parse(read_text(library.source_path(src)), src)


def submodule(package, dotted):
    parts = dotted.split(".")
    return parts[1] if parts[0] == package and len(parts) > 1 else None


def relative_depth(node):
    spelled = ast.unparse(node).removeprefix("from ")
    return len(spelled) - len(spelled.lstrip("."))


def from_import_modules(package, src, node, modules):
    depth = relative_depth(node)
    if depth > 1:
        raise BuckError("%s:%d: a relative import above the package" % (src, node.lineno))
    base = node.module or ""
    if depth == 1:
        base = package + ("." + base if base else "")
    found = submodule(package, base)
    if found is not None:
        return {found}
    if base == package:
        return {alias.name for alias in node.names if alias.name in modules}
    return set()


def imported_modules(library, src, modules):
    package = library.python_package
    found = set()
    for node in ast.walk(parse_module(library, src)):
        if isinstance(node, ast.Import):
            found.update(submodule(package, alias.name) for alias in node.names)
        elif isinstance(node, ast.ImportFrom):
            found.update(from_import_modules(package, src, node, modules))
    return found - {None}


def needed_targets(library, target, owned, errors):
    needed = {}
    modules = set(owned)
    for src in target.srcs:
        for module in sorted(imported_modules(library, src, modules)):
            if module not in owned:
                errors.append("%s: %s imports %s.%s, which is no module of the package"
                              % (target.name, src, library.python_package, module))
                continue
            needed.setdefault(owned[module][0], "%s imports %s.%s" % (src, library.python_package, module))
    needed.pop(target.name, None)
    return needed


def dependency_errors(library):
    errors = []
    owned = owners(library)
    for name in sorted(library.targets):
        target = library.targets[name]
        needed = needed_targets(library, target, owned, errors)
        errors += ['%s: %s, but BUCK does not declare ":%s"' % (name, needed[dep], dep)
                   for dep in sorted(set(needed) - set(target.deps))]
        errors += ['%s: BUCK declares ":%s", which %s does not import' % (name, dep, ", ".join(target.srcs))
                   for dep in sorted(set(target.deps) - set(needed))]
    return errors


def split_label(label):
    if not isinstance(label, str) or not label.startswith("//") or label.count(":") != 1:
        raise BuckError("resource %r is not a //package:name label" % (label,))
    return label[2:].split(":")


def resource_files(root, label):
    package, name = split_label(label)
    path = os.path.join(root, package, "BUCK")
    for kind, node in top_level_calls(path):
        if kind == "rigor_resource":
            found = literal_keywords(path, node, {"name", "srcs"})
            if found["name"] == name:
                return ["%s/%s" % (package, src) for src in found.get("srcs", [])]
    raise BuckError("%s: no rigor_resource named %s" % (path, name))


def mentions(tree, predicate):
    return any(predicate(node) for node in ast.walk(tree))


def names_file(node):
    return isinstance(node, ast.Name) and node.id == "__file__"


def imports_dynamically(node):
    if isinstance(node, ast.Import):
        return any(alias.name.split(".")[0] == "importlib" for alias in node.names)
    if isinstance(node, ast.ImportFrom):
        return (node.module or "").split(".")[0] == "importlib"
    return isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and node.func.id == "__import__"


def resource_errors(library):
    errors = []
    for name in sorted(library.targets):
        target = library.targets[name]
        for label in target.resources:
            try:
                missing = [path for path in resource_files(library.root, label)
                           if not os.path.isfile(os.path.join(library.root, path))]
            except (BuckError, OSError) as error:
                errors.append("%s: %s" % (name, error))
                continue
            errors += ["%s: resource %s names %s, which does not exist" % (name, label, path) for path in missing]
        if not target.resources and any(mentions(parse_module(library, src), names_file) for src in target.srcs):
            errors.append("%s: finds files from __file__ but declares no resources" % name)
    return errors


def find_cycle(library, start, path, done):
    if start in path:
        return path[path.index(start):] + [start]
    if start in done:
        return None
    for dep in library.targets[start].deps:
        cycle = find_cycle(library, dep, path + [start], done)
        if cycle:
            return cycle
    done.add(start)
    return None


def cycle_errors(library):
    done = set()
    for name in sorted(library.targets):
        cycle = find_cycle(library, name, [], done)
        if cycle:
            return ["BUCK deps form a cycle: %s; put a module cycle in one rigor_py" % " -> ".join(cycle)]
    return []


def transitive_targets(library, main):
    seen, pending = set(), [main]
    while pending:
        name = pending.pop()
        if name not in seen:
            seen.add(name)
            pending.extend(library.targets[name].deps)
    return [library.targets[name] for name in sorted(seen)]


def closure_errors(library):
    errors = []
    for name in sorted(library.closures):
        for target in transitive_targets(library, library.closures[name]):
            errors += ["%s: %s imports through importlib or __import__, which a closure refuses" % (name, src)
                       for src in target.srcs if mentions(parse_module(library, src), imports_dynamically)]
    return errors


def check(library):
    errors = ownership_errors(library)
    if errors:
        return errors
    errors = dependency_errors(library) + resource_errors(library) + cycle_errors(library)
    return errors or closure_errors(library)


def closure_files(library, name):
    if name not in library.closures:
        raise BuckError("no rigor_py_closure named %s" % name)
    files = {library.placed(INIT)}
    for target in transitive_targets(library, library.closures[name]):
        files.update(library.placed(src) for src in target.srcs)
        for label in target.resources:
            files.update(resource_files(library.root, label))
    return sorted(files)


def parse_args(argv):
    parser = argparse.ArgumentParser(prog="tools/pydeps.py", description=__doc__.split("\n")[0])
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--check", action="store_true")
    action.add_argument("--closures", action="store_true")
    action.add_argument("--closure", metavar="NAME")
    parser.add_argument("--package", default=PACKAGE)
    return parser.parse_args(argv)


def run(args):
    library = load_library(ROOT, args.package)
    if args.check:
        errors = check(library)
        for error in errors:
            print("pydeps: %s" % error)
        print("pydeps: %d targets, %d closures, %d errors" % (len(library.targets), len(library.closures), len(errors)))
        return 1 if errors else 0
    lines = sorted(library.closures) if args.closures else closure_files(library, args.closure)
    print("\n".join(lines))
    return 0


def main(argv):
    args = parse_args(argv)
    try:
        return run(args)
    except (BuckError, OSError, SyntaxError) as error:
        print("pydeps: %s" % error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
