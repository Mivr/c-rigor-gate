"""Gate `mode-divergence` (T023, T138): the release compile of a product and its `san`, `msan` and `tsan` compiles
must contain the same code. (Below, `san` stands for each of the three; `rigor grade` compares the release facts
with each twin in turn, `run` takes the name of the mode as `mode_name`.)

`cscan.py` reads the `clang -E` output of one compile. Code under `__SANITIZE_ADDRESS__`,
`__has_feature(address_sanitizer)` (or `memory_sanitizer`, `thread_sanitizer`), `__SANITIZE_*__`, `NDEBUG` or `__OPTIMIZE__` is in that output in one mode only, so a
scan of the release compile alone cannot see what the `san` tests run. Every library, binary, test and
fuzz target therefore has a `<name>_facts_san` twin (rules/c.bzl), built from the `san` compile with the
very same scanner. This module compares the two, per unit, item by item.

This file is the scan; it runs inside a Buck2 action on RE with `python3 -I -B` and imports nothing but the
standard library and `cscan` (loaded by path there, so a judge closure never holds it, #372):

* `scan` (action): the set of functions the preprocessed text calls, per unit, as `<name>.calls.json`.
  A call is an identifier followed by `(` in product text (a declaration or definition counts: a
  function that exists in one mode only is a divergence too). Same text and system-header rules as the
  fact scanner (it is a subclass of its collector).

The comparison of the two modes (`rigor facts --modes`) is `modes_compare.py`.

What is not a divergence: text that comes from the gate's own toolchain headers, `<built-in>` and
`<command line>` (the sealed `-fsanitize` / `-O` flags and the macros they define) is never product
text. There is no policy knob: product code that differs between modes is always a finding.
Comments are gone after preprocessing in both modes, so a comment cannot differ.
"""

import argparse
import json
import sys

SCHEMA = 1
# Identifiers followed by `(` that are not calls.
NOT_CALLS = frozenset("""
    _Alignas _Alignof _Atomic _Generic _Noreturn _Static_assert __attribute __attribute__ typeof
    __typeof__ __typeof
""".split())


def _cscan(path=None):
    """The fact scanner module: imported by the gate, loaded from `path` by the facts action (where each
    source file lies in a directory of its own)."""
    if path is None:
        from rigor_lib import cscan
        return cscan
    import importlib.util
    spec = importlib.util.spec_from_file_location("cscan", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _call_collector(cscan):
    class CallCollector(cscan.Collector):
        def __init__(self, system_roots, vendor_markers=(), output_root=None, *, product_cell, product_root):
            super().__init__(system_roots, vendor_markers, (), output_root, product_cell=product_cell,
                             product_root=product_root)
            self.calls = set()
            self.pending = None
            self.skip = cscan.KEYWORDS | NOT_CALLS

        def scan_line(self, raw, where, attributes, gate=False):
            super().scan_line(raw, where, attributes, gate)
            for kind, tok in cscan.tokens(raw):
                if tok == "(" and self.pending is not None:
                    self.calls.add((self.pending,) + where)
                self.pending = tok if kind == "ident" and tok not in self.skip else None

    return CallCollector


def scan_main(argv):
    parser = argparse.ArgumentParser(prog="facts_modes scan", allow_abbrev=False)
    parser.add_argument("--label", required=True)
    parser.add_argument("--cscan", required=True, help="path of cscan.py")
    parser.add_argument("--system-root", action="append", default=[])
    parser.add_argument("--vendor-marker", action="append", default=[])
    parser.add_argument("--unit", nargs=2, action="append", default=[], metavar=("NAME", "PREPROCESSED"))
    parser.add_argument("--gate-cell", required=True, help="the cell of the gate's own targets (rules/facts.bzl)")
    parser.add_argument("--product-cell", required=True,
                        help="the cell of the scanned target, whose labels are written without a cell (#361)")
    parser.add_argument("--product-root", required=True,
                        help="the directory of that cell, as Buck2 renders its cell root for the action (#402)")
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    cscan = _cscan(args.cscan)
    try:
        output_root = cscan.OutputRoot.of_output(args.out)   # the action's real output root (#317)
    except ValueError as exc:
        raise SystemExit("facts_modes: %s" % exc)
    units = []
    for name, path in sorted(args.unit):
        with open(path, "rb") as handle:
            text = handle.read().decode("utf-8", "replace")
        try:
            collector = _call_collector(cscan)(args.system_root, args.vendor_marker, output_root,
                                               product_cell=args.product_cell, product_root=args.product_root)
            collector.scan(text)
        except ValueError as exc:   # a cell root or a path that is no source of the cell (#402)
            raise SystemExit("facts_modes: %s" % exc)
        units.append({"name": name, "calls": [{"name": n, "file": f, "line": line}
                                              for n, f, line in sorted(collector.calls)]})
    # Written as its facts file writes it (`cscan.bind_label`), so the two stay partners.
    document = {"schema": SCHEMA, "label": cscan.bind_label(args.label, args.gate_cell, args.product_cell),
                "units": units}
    text = json.dumps(document, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    with open(args.out, "wb") as handle:
        handle.write(text.encode("ascii") + b"\n")
    return 0


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] != "scan":
        sys.exit("usage: facts_modes.py scan --label L --cscan cscan.py --gate-cell CELL --product-cell CELL --product-root DIR [--system-root R]... [--vendor-marker M]... --unit NAME PREPROCESSED --out F")
    sys.exit(scan_main(sys.argv[2:]))
