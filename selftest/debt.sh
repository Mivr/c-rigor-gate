#!/usr/bin/env bash
# Self-test of tools/debt.sh (docs/debt.md) on selftest/debt_product, with the gate's programs and its pinned clang and sysroot from
# tools/buck2 (the cases are in docs/debt.md, "Tests"). Needs bash, jq and tools/buck2.
set -uo pipefail
export LC_ALL=C
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 1
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }

begin "the programs, clang and the sysroot build"
tools/buck2 build //native:programs toolchains//:llvm toolchains//:sysroot --show-full-output > "$scratch/built" 2> "$scratch/build.log" ||
  fail "$CUR" "$scratch/build.log"
output() { awk -v target="$1" 'substr($1, length($1) - length(target) + 1) == target { print $2 }' "$scratch/built"; }
export RIGOR_GATE_DIR="$root" RIGOR_PROGRAMS RIGOR_CLANG RIGOR_SYSROOT
RIGOR_PROGRAMS=$(output //native:programs) RIGOR_CLANG=$(output toolchains//:llvm)/bin/clang-19 RIGOR_SYSROOT=$(output toolchains//:sysroot)
[ -x "$RIGOR_PROGRAMS/rigor" ] && [ -x "$RIGOR_CLANG" ] && [ -d "$RIGOR_SYSROOT/usr/include" ] || fail "$CUR: no outputs" "$scratch/built"

product="$scratch/product"
cp -r selftest/debt_product "$product"
debt() { (cd "$product" && "$root/tools/debt.sh" "$@") > "$scratch/out" 2>&1; echo $? > "$scratch/code"; }
lines() { grep -v '^count' "$scratch/out" | cut -f1,2,4 | sort | paste -sd'|' -; } # rule, module and name of each finding
code() { cat "$scratch/code"; }

begin "without a baseline every error finding is listed, counted, and the exit is 1; the baseline is written. The c_embed header of a
package outside the run is made (no unit-not-scanned), and a test function of 26 lines is within the test table (no finding)"
debt --write-baseline "$scratch/base" shapes
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
[ "$(lines)" = "$(printf '%s\t//shapes:shapes\t%s|' function-length shapes_total identifier-collision shapes_banner_of_the_shapes_lib \
  identifier-collision shapes_banner_of_the_shapes_lib_len statement-count shapes_total unchecked-narrowing-cast '' |
  sed 's/|$//')" ] || fail "$CUR: $(lines)" "$scratch/out"
grep -qxF "count	function-length	1 findings, 1 beyond the baseline" "$scratch/out" || fail "$CUR: no count" "$scratch/out"
[ "$(wc -l < "$scratch/base")" = 5 ] || fail "$CUR: the baseline has $(wc -l < "$scratch/base") keys" "$scratch/base"

begin "under sh it stops and says to run it with bash"
(cd "$product" && sh "$root/tools/debt.sh" shapes) > "$scratch/out" 2>&1
echo $? > "$scratch/code"
[ "$(code)" = 2 ] || fail "$CUR: exit $(code)" "$scratch/out"
grep -q 'run it with bash' "$scratch/out" || fail "$CUR: no word of bash" "$scratch/out"

begin "with the baseline nothing is beyond it, in a new work directory (a generated header keeps its key)"
debt --baseline "$scratch/base" shapes
[ "$(code)" = 0 ] && [ -z "$(lines)" ] || fail "$CUR: exit $(code), $(lines)" "$scratch/out"

begin "a function that moves down keeps its key"
{ printf '\n\n\n'; cat selftest/debt_product/shapes/shapes.c; } > "$product/shapes/shapes.c"
debt --baseline "$scratch/base" shapes
[ "$(code)" = 0 ] && [ -z "$(lines)" ] || fail "$CUR: exit $(code), $(lines)" "$scratch/out"

begin "a function that grows is beyond the baseline"
sed -i '0,/    total += first;/s//    total += first;\n    total += second;/' "$product/shapes/shapes.c"
debt --baseline "$scratch/base" shapes
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
grep -q '^function-length.*shapes_total.*value=25$' "$scratch/out" || fail "$CUR: no grown value" "$scratch/out"

begin "a new long function is beyond the baseline, alone"
cp selftest/debt_product/shapes/shapes.c "$product/shapes/shapes.c"
{ printf '\nint32_t shapes_more(int32_t first);\n\nint32_t shapes_more(int32_t first) {\n    int32_t total = 0;\n'
  for _ in $(seq 1 20); do printf '    total += first;\n'; done
  printf '    return total;\n}\n'; } >> "$product/shapes/shapes.c"
debt --baseline "$scratch/base" shapes
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
[ "$(lines)" = 'function-length	//shapes:shapes	shapes_more|statement-count	//shapes:shapes	shapes_more' ] || fail "$CUR: $(lines)" "$scratch/out"

begin "--info lists and counts the info findings of a rule; --without leaves a rule out"
cp selftest/debt_product/shapes/shapes.c "$product/shapes/shapes.c"
debt --baseline "$scratch/base" --info indirect-untyped-fallback --without statement-count shapes
[ "$(code)" = 0 ] || fail "$CUR: exit $(code): an info finding is no failure" "$scratch/out"
grep -q '^indirect-untyped-fallback		shapes/shapes.c:[0-9]*	shapes_any	{"reason":"an unprototyped or variadic function pointer type","site":"pointer"}$' "$scratch/out" ||
  fail "$CUR: no untyped call" "$scratch/out"
grep -qxF "count	indirect-untyped-fallback	1 findings, 1 beyond the baseline" "$scratch/out" || fail "$CUR: no count" "$scratch/out"
! grep -q 'statement-count' "$scratch/out" || fail "$CUR: statement-count is there" "$scratch/out"

begin "a key that comes more times than the baseline holds is beyond it: a second cast of the same kind in the same file"
cp selftest/debt_product/shapes/shapes.c "$product/shapes/shapes.c"
printf '\nuint8_t shapes_low_too(int32_t value);\n\nuint8_t shapes_low_too(int32_t value) {\n    return (uint8_t)value;\n}\n' >> "$product/shapes/shapes.c"
debt --baseline "$scratch/base" shapes
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
[ "$(lines)" = "$(printf 'unchecked-narrowing-cast\t//shapes:shapes\t')" ] || fail "$CUR: $(lines)" "$scratch/out"
grep -qxF "count	unchecked-narrowing-cast	2 findings, 1 beyond the baseline" "$scratch/out" || fail "$CUR: no count" "$scratch/out"

begin "a source that does not scan is the error unit-not-scanned"
cp selftest/debt_product/shapes/shapes.c "$product/shapes/shapes.c"
printf 'int shapes_broken(void) {\n    return\n}\n' > "$product/shapes/broken.c"
sed -i 's/srcs = \["shapes.c"\]/srcs = ["shapes.c", "broken.c"]/' "$product/shapes/BUCK"
debt --baseline "$scratch/base" shapes
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
grep -q '^unit-not-scanned	//shapes:shapes	shapes/broken.c:	' "$scratch/out" || fail "$CUR: no unit-not-scanned" "$scratch/out"

begin "a rule across targets sees every target, though each target is judged in a run of its own (--batch 1): one function defined in
two packages is a duplicate-definition"
cp selftest/debt_product/shapes/shapes.c "$product/shapes/shapes.c"
sed -i 's/srcs = \["shapes.c", "broken.c"\]/srcs = ["shapes.c"]/' "$product/shapes/BUCK"
rm -f "$product/shapes/broken.c"
twin='\nint32_t shapes_twin(int32_t value);\n\nint32_t shapes_twin(int32_t value) {\n    return value;\n}\n'
printf %b "$twin" >> "$product/shapes/shapes.c"
mkdir -p "$product/twin"
{ printf '#include <stdint.h>\n'; printf %b "$twin"; } > "$product/twin/twin.c"
printf 'load("@gate//rules:c.bzl", "c_library")\n\nc_library(name = "twin", srcs = ["twin.c"], headers = [])\n' > "$product/twin/BUCK"
debt --batch 1 shapes twin
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
grep -q '^duplicate-definition	.*shapes_twin' "$scratch/out" || fail "$CUR: no duplicate-definition" "$scratch/out"
[ -z "$(grep -v '^count' "$scratch/out" | sort | uniq -d)" ] || fail "$CUR: a finding is listed twice" "$scratch/out"

begin "with --policy and --batch 1, a policy module is without facts only when no run has it: the module of another run is not"
printf '[module."//shapes:shapes"]\n\n[module."//twin:twin"]\n\n[module."//gone:gone"]\n' > "$scratch/policy.toml"
debt --batch 1 --policy "$scratch/policy.toml" shapes twin
[ "$(code)" = 1 ] || fail "$CUR: exit $(code)" "$scratch/out"
[ "$(grep -c '^policy-module-without-facts	' "$scratch/out")" = 1 ] || fail "$CUR: not one policy-module-without-facts" "$scratch/out"
grep -q '^policy-module-without-facts	//gone:gone	' "$scratch/out" || fail "$CUR: //gone:gone is not without facts" "$scratch/out"

echo "ALL CHECKS PASSED ($step)"
