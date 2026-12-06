#!/usr/bin/env bash
# Self-test of c_event_module (rules/c.bzl, rules/event_module.bzl): the glue of a module is generated from its wiring and the
# scan of its catalog, and compiles with the author's sources in one library in release and san; neither the structure gate nor
# the mutants see the glue, and both build with the module's tests; an emit the wiring does not declare does not build; a struct
# changed behind the scanner's back does not build; the facts hold no use of the contract, and a raw call of it is one; a source
# named as the glue is refused. Needs bash, jq and tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
PLAT=toolchains//:linux_
scratch="selftest/scratch_events"
pkg="//selftest/scratch_events"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' > "$log"; return "${PIPESTATUS[0]}"; }
fresh() { rm -rf "$scratch" && mkdir -p "$scratch" && cp selftest/event_module_product/*.[ch] "$scratch/" && cp selftest/event_module_product/BUCK.in "$scratch/BUCK"; }
refused() { # refused NAME TEXT: the module does not build in release, and Buck2 says TEXT
  local log="$out/$1.log"
  if run "$log" build --target-platforms "${PLAT}release" "$pkg:counter"; then fail "$CUR: it built" "$log"; fi
  grep -qF -- "$2" "$log" || fail "$CUR: refused for another reason" "$log"
}

fresh
begin "the module and its glue build in release and san"
for mode in release san; do
  log="$out/$mode.log"
  run "$log" build --target-platforms "$PLAT$mode" "$pkg:counter" ||
    fail "$CUR: it did not build in $mode" "$log"
done
run "$out/header.log" build --target-platforms "${PLAT}release" "$pkg:counter__glue[h]" --out "$out/counter_glue.h" || fail "$CUR: no header" "$out/header.log"
grep -qF 'bool counter_emit_orders_taken(ev_out *out, const shop_taken *event);' "$out/counter_glue.h" ||
  fail "$CUR: the header declares no emit of orders.taken: $(cat "$out/counter_glue.h")"

begin "the structure gate and the mutants see the author's sources only"
for target in counter_csrc counter_mutsrc; do
  run "$out/$target.log" uquery "$pkg:$target" --output-attribute srcs || fail "$CUR: $target" "$out/$target.log"
  grep -qF 'counter.c' "$out/$target.log" && ! grep -q 'glue' "$out/$target.log" || fail "$CUR: $target" "$out/$target.log"
done
for target in counter_structure counter_mutants counter_test_results; do
  run "$out/$target.log" build --target-platforms "${PLAT}release" "$pkg:$target" || fail "$CUR: $target does not build" "$out/$target.log"
done
run "$out/facts.log" build --target-platforms "${PLAT}release" "$pkg:counter_structure" --out "$out/structure.json" || fail "$CUR: no facts" "$out/facts.log"
jq -e '[.units[] | select(.generated != true) | .contract_uses] == [[]]' "$out/structure.json" > /dev/null || fail "$CUR: the module uses the contract otherwise than it allows: $(cat "$out/structure.json")"
jq -e '[.units[] | select(.generated == true) | (.src | endswith("counter_glue.c")) and (.functions | length) == 0 and any(.linked[]; .defined)] == [true]' \
  "$out/structure.json" > /dev/null || fail "$CUR: the glue is not a generated unit of the module with its definitions: $(cat "$out/structure.json")"

begin "an emit that the wiring does not declare does not build"
printf '\nvoid counter_more(ev_out *out, const shop_placed *event);\nvoid counter_more(ev_out *out, const shop_placed *event)\n{\n    (void)counter_emit_orders_placed(out, event);\n}\n' >> "$scratch/counter.c"
refused undeclared "counter_emit_orders_placed"

fresh
begin "a struct changed behind the scanner's back does not build"
sed -i 's/^    int64_t total;$/    int64_t total;\n#ifdef SELFTEST_SCRATCH_EVENTS_COUNTER_GLUE_H\n    uint64_t more;\n#endif/' "$scratch/shop.h"
grep -q 'uint64_t more;' "$scratch/shop.h" || fail "$CUR: the struct did not change"
refused behind "orders.placed: the fixed part is 16 bytes"

fresh
begin "a raw call of the contract is a fact of the structure"
printf '\nvoid counter_raw(ev_out *out);\nvoid counter_raw(ev_out *out)\n{\n    (void)ev_reserve(out, 1, 4);\n}\n' >> "$scratch/counter.c"
run "$out/raw.log" build --target-platforms "${PLAT}release" "$pkg:counter_structure" --out "$out/raw.json" || fail "$CUR: no facts" "$out/raw.log"
jq -e '[.units[] | select(.generated != true) | .contract_uses[] | select(.kind == "call" and .name == "ev_reserve")] | length == 1' "$out/raw.json" > /dev/null ||
  fail "$CUR: no use of ev_reserve: $(cat "$out/raw.json")"

fresh
begin "a source named as the glue is refused"
sed -i "s/srcs = \[\"counter.c\"\]/srcs = [\"counter.c\", \"counter_glue.c\"]/" "$scratch/BUCK"
grep -q "counter_glue.c" "$scratch/BUCK" || fail "$CUR: the BUCK file did not change"
refused named "counter_glue.c is the name of the generated source"

echo "ALL CHECKS PASSED ($step)"
