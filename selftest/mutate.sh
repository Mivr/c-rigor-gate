#!/usr/bin/env bash
# Self-test of mutation testing (T006): `c_mutants` on RE, the mutant generator, and `rigor mutants`.
# Red cases come first: a known survivor must be reported as a survivor, and a generator that goes
# blind must fail the gate. Needs bash, jq, git, ssh-keygen, tools/buck2.
# MUTATE_COLD=1 stamps the sources with a fresh nonce so that nothing can come from the RE cache.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_mut"
pkg="//selftest/scratch_mut/m"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
RIGOR=(gate/rigor)
RES="$out/res"

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
# executed <log>: remote + local commands buck2 reports (cache hits are not counted)
executed() { awk '/Commands:/ { for (i = 1; i <= NF; i++) { if ($i == "remote:") r = $(i+1); if ($i == "local:") l = $(i+1) } gsub(/[^0-9]/, "", r); gsub(/[^0-9]/, "", l); print r + l; found = 1 } END { if (!found) print 0 }' "$1" | tail -1; }

mkdir -p "$scratch/m"
cd "$scratch/m"
cat > BUCK <<'EOF'
load("@gate//rules:c.bzl", "c_library", "c_mutants", "c_test")

c_library(name = "pinned", srcs = ["pinned.c"], headers = ["pinned.h"])
c_test(name = "pinned_test", srcs = ["pinned_test.c"], deps = [":pinned"])
c_mutants(name = "pinned_mutants", module = ":pinned", tests = [":pinned_test"])

c_library(name = "weak", srcs = ["weak.c"], headers = ["weak.h"])
c_test(name = "weak_test", srcs = ["weak_test.c"], deps = [":weak"])
c_mutants(name = "weak_mutants", module = ":weak", tests = [":weak_test"])

c_library(name = "equiv", srcs = ["equiv.c"], headers = ["equiv.h"])
c_test(name = "equiv_test", srcs = ["equiv_test.c"], deps = [":equiv"])
c_mutants(name = "equiv_mutants", module = ":equiv", tests = [":equiv_test"])

c_library(name = "multi", srcs = ["multi_a.c", "sub/multi_b.c"], headers = ["multi.h", "sub/multi_b.h"])
c_test(name = "multi_test", srcs = ["multi_test.c"], deps = [":multi"])
c_mutants(name = "multi_mutants", module = ":multi", tests = [":multi_test"])

c_library(name = "macro", srcs = ["macro.c"], headers = ["macro.h"])
c_test(name = "macro_test", srcs = ["macro_test.c"], deps = [":macro"])
c_mutants(name = "macro_mutants", module = ":macro", tests = [":macro_test"])

c_library(name = "hidden", srcs = ["hidden.c"], headers = ["hidden.h"])
c_test(name = "hidden_test", srcs = ["hidden_test.c"], deps = [":hidden"])
c_mutants(name = "hidden_mutants", module = ":hidden", tests = [":hidden_test"])

c_library(name = "attr", srcs = ["attr.c"], headers = ["attr.h"])
c_test(name = "attr_test", srcs = ["attr_test.c"], deps = [":attr"])
c_mutants(name = "attr_mutants", module = ":attr", tests = [":attr_test"])

# T034: a test kit that is only headers (a library without sources has no archive), and a mutant that reads
# uninitialised memory (its failure reason carries garbage that must not reach the report)
c_library(name = "uninit", srcs = ["uninit.c"], headers = ["uninit.h"])
c_library(name = "uninit_kit", headers = ["uninit_kit.h"], deps = [":uninit"])
c_test(name = "uninit_test", srcs = ["uninit_test.c"], deps = [":uninit", ":uninit_kit"])
c_mutants(name = "uninit_mutants", module = ":uninit", tests = [":uninit_test"], deps = [":uninit_kit"])

# #427: mutants that read heap memory they never wrote; their kill class must not change from run to run
c_library(name = "layout", srcs = ["layout.c"], headers = ["layout.h"])
c_test(name = "layout_test", srcs = ["layout_test.c"], deps = [":layout"])
c_mutants(name = "layout_mutants", module = ":layout", tests = [":layout_test"])

# T064: the same modules with batches of 1 (the old shape: one mutant per action) and of 3; the reports must be
# byte-identical to the default build's (checked below)
load("@gate//rules:mutate.bzl", "c_mutants_rule")
[
    c_mutants_rule(
        name = "{}_b{}".format(m, n),
        module = ":" + m,
        module_src = ":{}_mutsrc".format(m),
        test_targets = [":{}_test".format(m)],
        deps = [":uninit_kit"] if m == "uninit" else [],
        test_sources = [":{}_test_csrc".format(m)],
        dep_sources = [":uninit_kit_csrc"] if m == "uninit" else [],
        link_flags = [],
        batch = n,
        target_compatible_with = ["toolchains//:release"],
    )
    for m in ["pinned", "weak", "multi", "uninit"]
    for n in [1, 3]
]

# a dependency that provides neither a library nor a header is an error
c_library(name = "bare_kit")
c_mutants(name = "bare_mutants", module = ":uninit", tests = [":uninit_test"], deps = [":bare_kit", ":uninit_kit"])
EOF
cat > macro.h <<'EOF'
#ifndef MACRO_H
#define MACRO_H
int macro_sign(int x);
int macro_over(int x);
#endif
EOF
cat > macro.c <<'EOF'
#include "macro.h"

#define IS_NEG(x) ((x) < 0)
#define LIMIT 10

int macro_sign(int x)
{
    if (IS_NEG(x))
        return -1;
    return 1;
}

int macro_over(int x)
{
    if (x > LIMIT)
        return 1;
    return 0;
}
EOF
cat > macro_test.c <<'EOF'
#include "ctest/ctest.h"
#include "macro.h"

static void t_sign(ctest_t *t)
{
    CHECK_EQ_I64(t, macro_sign(-5), -1);
    CHECK_EQ_I64(t, macro_sign(0), 1);
    CHECK_EQ_I64(t, macro_sign(7), 1);
}

static void t_over(ctest_t *t)
{
    CHECK_EQ_I64(t, macro_over(11), 1);
    CHECK_EQ_I64(t, macro_over(10), 0);
    CHECK_EQ_I64(t, macro_over(0), 0);
}

CTEST_SUITE("macro", { "sign", t_sign }, { "over", t_over })
EOF
cat > pinned.h <<'EOF'
#ifndef PINNED_H
#define PINNED_H
int in_range(int x, int lo, int hi);
int count_below(const int *a, int n, int limit);
int sign(int x);
int times_one(int x);
int unit(void);
#endif
EOF
cat > pinned.c <<'EOF'
#include "pinned.h"

int in_range(int x, int lo, int hi)
{
    return x >= lo && x <= hi;
}

int count_below(const int *a, int n, int limit)
{
    int c = 0;
    for (int i = 0; i < n; i++) {
        if (a[i] < limit) {
            c++;
        }
    }
    return c;
}

int sign(int x)
{
    if (x < 0)
        return -1;
    return 1;
}

int times_one(int x)
{
    return x;
}

/* T051: `1 * 1` -> `1 / 1` is the same constant at -O2 and at -O0 (the front end folds it): an equivalent mutant
   that stays equivalent when it is compiled again without the optimiser. (`x * 1` -> `x / 1` is equal at -O2
   only: an `imul` against an `idiv` at -O0, so it is live.) */
int unit(void)
{
    return 1 * 1;
}
EOF
cat > pinned_test.c <<'EOF'
#include "ctest/ctest.h"
#include "pinned.h"

static void t_in_range(ctest_t *t)
{
    CHECK_EQ_I64(t, in_range(5, 0, 10), 1);
    CHECK_EQ_I64(t, in_range(0, 0, 10), 1);
    CHECK_EQ_I64(t, in_range(10, 0, 10), 1);
    CHECK_EQ_I64(t, in_range(-1, 0, 10), 0);
    CHECK_EQ_I64(t, in_range(11, 0, 10), 0);
    CHECK_EQ_I64(t, in_range(-5, -9, -2), 1);
}

static void t_count(ctest_t *t)
{
    /* a[4] is a sentinel below every limit used: reading it would change the count. */
    const int a[5] = { 1, 5, 3, 9, -100 };
    CHECK_EQ_I64(t, count_below(a, 4, 5), 2);
    CHECK_EQ_I64(t, count_below(a, 4, 6), 3);
    CHECK_EQ_I64(t, count_below(a, 4, 1), 0);
    CHECK_EQ_I64(t, count_below(a, 0, 100), 0);
    CHECK_EQ_I64(t, count_below(a, 1, 2), 1);
    CHECK_EQ_I64(t, count_below(a + 1, 3, 4), 1);
}

static void t_sign(ctest_t *t)
{
    CHECK_EQ_I64(t, sign(-5), -1);
    CHECK_EQ_I64(t, sign(0), 1);
    CHECK_EQ_I64(t, sign(7), 1);
}

static void t_times_one(ctest_t *t)
{
    CHECK_EQ_I64(t, times_one(5), 5);
    CHECK_EQ_I64(t, times_one(-3), -3);
    CHECK_EQ_I64(t, unit(), 1);
}

CTEST_SUITE("pinned", { "in_range", t_in_range }, { "count", t_count }, { "sign", t_sign },
            { "times_one", t_times_one })
EOF
cat > weak.h <<'EOF'
#ifndef WEAK_H
#define WEAK_H
int *find(int *a, int n, int v);
void store(int *slot, int v);
int double_it(int x);
#endif
EOF
cat > weak.c <<'EOF'
#include "weak.h"

int *find(int *a, int n, int v)
{
    for (int i = 0; i < n; i++) {
        if (a[i] == v) {
            return &a[i];
        }
    }
    return 0;
}

void store(int *slot, int v)
{
    *slot = v;
}

int double_it(int x)
{
    return x + x;
}
EOF
cat > weak_test.c <<'EOF'
#include "ctest/ctest.h"
#include "weak.h"

static void t_find(ctest_t *t)
{
    int a[3] = { 4, 5, 6 };
    CHECK(t, find(a, 3, 5) != 0);
}

static void t_store(ctest_t *t)
{
    int x = 0;
    int *volatile p = &x;
    store(p, 5);
    CHECK(t, p != 0);
}

static void t_double(ctest_t *t)
{
    CHECK_EQ_I64(t, double_it(0), 0);
}

CTEST_SUITE("weak", { "find", t_find }, { "store", t_store }, { "double", t_double })
EOF
cat > equiv.h <<'EOF'
#ifndef EQUIV_H
#define EQUIV_H
int twice_pos(int n);
#endif
EOF
cat > equiv.c <<'EOF'
#include "equiv.h"

int twice_pos(int n)
{
    if (n <= 0) {
        return 0;
    }
    return n * 2;
}
EOF
cat > equiv_test.c <<'EOF'
#include "ctest/ctest.h"
#include "equiv.h"

static void t_twice(ctest_t *t)
{
    CHECK_EQ_I64(t, twice_pos(-3), 0);
    CHECK_EQ_I64(t, twice_pos(0), 0);
    CHECK_EQ_I64(t, twice_pos(1), 2);
    CHECK_EQ_I64(t, twice_pos(4), 8);
}

CTEST_SUITE("equiv", { "twice", t_twice })
EOF
mkdir -p sub
cat > multi.h <<'EOF'
#ifndef MULTI_H
#define MULTI_H
int add_wrap(int a, int b);
int add_three(int x);
int not_zero(int x);
int record(int v);
#endif
EOF
cat > multi_a.c <<'EOF'
#include "multi.h"

int add_wrap(int a, int b)
{
    return (a + b) % 7;
}

int add_three(int x)
{
    x += 3;
    return x;
}

int not_zero(int x)
{
    return !x;
}

static void note(int *log, int v)
{
    *log = v;
}

int record(int v)
{
    int log; /* T051: not `= 0`: a dead store is an equivalent mutant that -O2 hides and -O0 shows */
    note(&log, v);
    return log;
}
EOF
cat > sub/multi_b.h <<'EOF'
#ifndef MULTI_B_H
#define MULTI_B_H
int is_zero(int x);
int hi_bit(unsigned x);
#endif
EOF
cat > sub/multi_b.c <<'EOF'
#include "multi_b.h"

int is_zero(int x)
{
    return x == 0;
}

int hi_bit(unsigned x)
{
    return (int)((x >> 31) & 1u);
}
EOF
cat > multi_test.c <<'EOF'
#include "ctest/ctest.h"
#include "multi.h"
#include "sub/multi_b.h"

static void t_add_wrap(ctest_t *t)
{
    CHECK_EQ_I64(t, add_wrap(3, 5), 1);
    CHECK_EQ_I64(t, add_wrap(1, 2), 3);
    CHECK_EQ_I64(t, add_wrap(0, 0), 0);
    CHECK_EQ_I64(t, add_wrap(6, 1), 0);
    CHECK_EQ_I64(t, add_wrap(10, 20), 2);
}

static void t_more(ctest_t *t)
{
    CHECK_EQ_I64(t, add_three(4), 7);
    CHECK_EQ_I64(t, add_three(-3), 0);
    CHECK_EQ_I64(t, not_zero(0), 1);
    CHECK_EQ_I64(t, not_zero(9), 0);
    CHECK_EQ_I64(t, not_zero(-1), 0);
    CHECK_EQ_I64(t, record(5), 5);
    CHECK_EQ_I64(t, record(-2), -2);
}

static void t_is_zero(ctest_t *t)
{
    CHECK_EQ_I64(t, is_zero(0), 1);
    CHECK_EQ_I64(t, is_zero(1), 0);
    CHECK_EQ_I64(t, is_zero(-4), 0);
}

static void t_hi_bit(ctest_t *t)
{
    CHECK_EQ_I64(t, hi_bit(0x80000000u), 1);
    CHECK_EQ_I64(t, hi_bit(1u), 0);
    CHECK_EQ_I64(t, hi_bit(0u), 0);
    CHECK_EQ_I64(t, hi_bit(0xFFFFFFFFu), 1);
}

CTEST_SUITE("multi", { "add_wrap", t_add_wrap }, { "is_zero", t_is_zero }, { "hi_bit", t_hi_bit }, { "more", t_more })
EOF
cat > hidden.h <<'EOF'
#ifndef HIDDEN_H
#define HIDDEN_H
static inline int inl(int x)
{
    return x + 1;
}
int plain(int x);
int twice(int x);
#endif
EOF
cat > hidden.c <<'EOF'
#include "hidden.h"

#define MAKE(n) int n(int x) { return x * 2; }

MAKE(twice)

int plain(int x)
{
    return inl(x) + 2;
}
EOF
cat > hidden_test.c <<'EOF'
#include "ctest/ctest.h"
#include "hidden.h"

static void t_hidden(ctest_t *t)
{
    CHECK_EQ_I64(t, plain(1), 4);
    CHECK_EQ_I64(t, plain(-5), -2);
    CHECK_EQ_I64(t, twice(3), 6);
}

CTEST_SUITE("hidden", { "hidden", t_hidden })
EOF
cat > attr.h <<'EOF'
#ifndef ATTR_H
#define ATTR_H
int attr_strong(int x);
int attr_weak(int x);
int attr_macro(int x);
#endif
EOF
# B19: clang lists the only attribute of these functions after their body
cat > uninit.h <<'EOF'
#ifndef UNINIT_H
#define UNINIT_H
int uninit_slot(int i);
#endif
EOF
cat > uninit.c <<'EOF'
#include "uninit.h"

int uninit_slot(int i)
{
    int buf[4];
    for (int k = 0; k < 4; k++) {
        buf[k] = k * 10;
    }
    return buf[i];
}
EOF
cat > uninit_kit.h <<'EOF'
#ifndef UNINIT_KIT_H
#define UNINIT_KIT_H
#include "ctest/ctest.h"
#include "uninit.h"
#define CHECK_SLOT(t, i, want) CHECK_EQ_I64((t), uninit_slot(i), (want))
#endif
EOF
cat > uninit_test.c <<'EOF'
#include "uninit_kit.h"

static void t_slots(ctest_t *t)
{
    CHECK_SLOT(t, 0, 0);
    CHECK_SLOT(t, 1, 10);
    CHECK_SLOT(t, 2, 20);
    CHECK_SLOT(t, 3, 30);
}

CTEST_SUITE("uninit", { "slots", t_slots })
EOF
# #427: a mutant that reads heap memory it never wrote. glibc keeps a pointer derived from the chunk's address in a freed
# chunk, so the deleted call leaves a value that follows the address layout, and each function divides by a bit of it
cat > layout.h <<'EOF'
#ifndef LAYOUT_H
#define LAYOUT_H
int layout_first(int total);
int layout_second(int total);
int layout_third(int total);
int layout_fourth(int total);
#endif
EOF
cat > layout.c <<'EOF'
#include "layout.h"

#include <stdlib.h>

static void *volatile layout_spare;

static int *layout_cells(void)
{
    layout_spare = malloc(4 * sizeof(int));
    free(layout_spare);
    int *volatile fresh = malloc(4 * sizeof(int));
    return fresh;
}

static void layout_fill(int *cells)
{
    cells[0] = 15;
}

static int layout_part(int total, int *cells, int bit)
{
    int parts = (cells[0] >> bit) & 1;
    free(cells);
    return total / parts;
}

int layout_first(int total)
{
    int *cells = layout_cells();
    if (cells == NULL) {
        return -1;
    }
    layout_fill(cells);
    return layout_part(total, cells, 0);
}

int layout_second(int total)
{
    int *cells = layout_cells();
    if (cells == NULL) {
        return -1;
    }
    layout_fill(cells);
    return layout_part(total, cells, 1);
}

int layout_third(int total)
{
    int *cells = layout_cells();
    if (cells == NULL) {
        return -1;
    }
    layout_fill(cells);
    return layout_part(total, cells, 2);
}

int layout_fourth(int total)
{
    int *cells = layout_cells();
    if (cells == NULL) {
        return -1;
    }
    layout_fill(cells);
    return layout_part(total, cells, 3);
}
EOF
cat > layout_test.c <<'EOF'
#include "ctest/ctest.h"
#include "layout.h"

static void t_first(ctest_t *t)
{
    CHECK_EQ_I64(t, layout_first(6), 6);
}

static void t_second(ctest_t *t)
{
    CHECK_EQ_I64(t, layout_second(6), 6);
}

static void t_third(ctest_t *t)
{
    CHECK_EQ_I64(t, layout_third(6), 6);
}

static void t_fourth(ctest_t *t)
{
    CHECK_EQ_I64(t, layout_fourth(6), 6);
}

CTEST_SUITE("layout", { "first", t_first }, { "second", t_second }, { "third", t_third }, { "fourth", t_fourth })
EOF
cat > attr.c <<'EOF'
#include "attr.h"

__attribute__((noinline)) int attr_strong(int x)
{
    return x + 2;
}

__attribute__((cold, noinline)) int attr_weak(int x)
{
    return x + x;
}

/* ... and a macro that starts the function's range without being its body (B19, found on annas-c) */
#define NOINLINE __attribute__((noinline))
NOINLINE int attr_macro(int x)
{
    return x - 4;
}
EOF
cat > attr_test.c <<'EOF'
#include "ctest/ctest.h"
#include "attr.h"

static void t_strong(ctest_t *t)
{
    CHECK_EQ_I64(t, attr_strong(0), 2);
    CHECK_EQ_I64(t, attr_strong(5), 7);
}

static void t_weak(ctest_t *t)
{
    CHECK_EQ_I64(t, attr_weak(0), 0);
}

static void t_macro(ctest_t *t)
{
    CHECK_EQ_I64(t, attr_macro(10), 6);
    CHECK_EQ_I64(t, attr_macro(0), -4);
}

CTEST_SUITE("attr", { "strong", t_strong }, { "weak", t_weak }, { "macro", t_macro })
EOF
cd "$root"
if [ -n "${MUTATE_COLD:-}" ]; then
  nonce="$(date +%s%N)-$$"
  for f in "$scratch"/m/*.c "$scratch"/m/sub/*.c; do sed -i "1i /* nonce $nonce */" "$f"; done
fi

# build_all <log>: build the three modules and refresh $RES/<name>.json
build_all() {
  local log="$1" name
  run "$log" build "$pkg:pinned_mutants" "$pkg:weak_mutants" "$pkg:equiv_mutants" "$pkg:multi_mutants" "$pkg:macro_mutants" "$pkg:hidden_mutants" "$pkg:attr_mutants" "$pkg:uninit_mutants" --show-full-output || return 1
  mkdir -p "$RES"
  for name in pinned weak equiv multi macro hidden attr uninit; do
    p="$(awk -v t="$pkg:${name}_mutants" '$1 == "root" t || index($1, t) {print $2}' "$log" | tail -1)"
    [ -f "$p" ] || { echo "no report for $name: '$p'" >&2; return 1; }
    cp "$p" "$RES/$name.json"
  done
}
# gate <results-dir> [extra args]: runs `rigor mutants`; sets GATE_CODE and $out/result.json
gate() {
  local dir="$1"; shift
  "${RIGOR[@]}" mutants --results "$dir" --policy "$out/policy.toml" --out "$out/result.json" "$@" > "$out/gate.log" 2>&1
  GATE_CODE=$?
}
tool() { bash selftest/tool.sh "$@"; }
# json FILTER: say what FILTER gives for the last gate result
json() { tool say "$1" "$out/result.json"; }
verdicts() { json '[.metadata.modules[].verdicts] | if length == 1 then .[0] else error("not one module") end'; }
rules() { json '[.findings | list[].rule] | unique'; }

# --------------------------------------------------------------------------------------
begin "build the throwaway module's mutants on RE (cold if MUTATE_COLD=1)"
t0=$SECONDS
build_all "$out/build1.log" || fail "$CUR: buck2 build failed" "$out/build1.log"
echo "    built in $((SECONDS - t0)) s, executed $(executed "$out/build1.log") actions"
# MUTATE_SAVE_RES=<dir>: keep the raw reports, to compare two versions of the rules byte for byte (T064)
if [ -n "${MUTATE_SAVE_RES:-}" ]; then mkdir -p "$MUTATE_SAVE_RES"; cp "$RES"/*.json "$MUTATE_SAVE_RES/"; fi
for p in "$RES"/*.json; do
  tool say --arg name "$(basename "$p" .json)" '(.sources | map({(.file): .baseline.hash}) | add) as $baseline
    | [.mutants[] | if .compile.status == "unviable" then "unviable" elif .compile.hash == $baseline[.file] then "equivalent" elif .runs != {} then "run" else "duplicate" end]
    | "    " + $name + " " + (length | tostring) + " mutants  " + (group_by(.) | map(.[0] + " " + (length | tostring)) | join(", "))' "$p" || fail "$CUR: the report $p"
done
echo "    per operator: $(jq -r '.mutants[].operator' "$RES"/*.json | sort | uniq -c | awk '{ printf "%s %s  ", $2, $1 }')"

begin "batches change nothing: batch sizes 1 and 3 give byte-identical reports to the default 16 (T064)"
run "$out/build_b.log" build "$pkg:pinned_b1" "$pkg:pinned_b3" "$pkg:weak_b1" "$pkg:weak_b3" "$pkg:multi_b1" "$pkg:multi_b3" "$pkg:uninit_b1" "$pkg:uninit_b3" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_b.log"
echo "    executed $(executed "$out/build_b.log") actions"
for name in pinned weak multi uninit; do
  for n in 1 3; do
    p="$(awk -v t="$pkg:${name}_b${n}" 'index($1, t) {print $2}' "$out/build_b.log" | tail -1)"
    [ -f "$p" ] || fail "$CUR: no report for ${name}_b${n}"
    # the report names its target; everything else must be the same (uninit too: T067)
    cmp -s <(sed 's/_mutants//g; s/_b'"$n"'//g' "$p") <(sed 's/_mutants//g' "$RES/$name.json") || fail "$CUR: ${name} with batch $n differs from the default build" <(diff <(jq -S . "$p") <(jq -S . "$RES/$name.json") | head -40)
    echo "    ${name}_b${n}: $(wc -c < "$p") bytes, identical to the default"
  done
done

begin "RED: the known survivors of the weak tests are reported as survivors, precisely"
mkdir -p "$out/only_weak"; cp "$RES/weak.json" "$out/only_weak/"
printf '[module."%s:weak_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_weak"
[ "$GATE_CODE" = 1 ] || fail "$CUR: expected exit 1, got $GATE_CODE" "$out/gate.log"
got="$(json '[.findings[] | select(need("rule") == "survived-mutant") | .function + "|" + .operator + "|" + .replacement] | sort | join("\n")')"
# T051: `x + x` -> `x - x` has the object of the function-body mutant at -O2 (a duplicate), but not at -O0, so it runs (and survives)
want='double_it|arithmetic|-
double_it|function-body|{ (void)x; return 0; }
find|condition|!(a[i] == v)
find|integer-literal|1
find|relational|<=
find|return-value|((void)(0), (int *)1)
store|function-body|{ (void)slot; (void)v; }'
[ "$got" = "$want" ] || fail "$CUR: survivors differ from the expected list" <(printf 'got:\n%s\nwant:\n%s\n' "$got" "$want")
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant")] | length')" = 7 ] || fail "$CUR: not exactly 7 findings"
# T097: `find` with `i++` -> `i--` reads below the array; it used to survive by stack luck (the dead stack held a 5), and the
# ctest runner now zeroes the dead stack before every test (determinism), so it walks off the stack and is killed.
echo "    7 survivors, exit 1, as expected"
echo "    $(verdicts)"

begin "RED: a generator gone blind (no mutants although there are functions) fails the gate"
mkdir -p "$out/blind"
tool holds '.sources[0].functions | list | length > 0' "$RES/pinned.json" && jq -c '.mutants = []' "$RES/pinned.json" > "$out/blind/pinned.json" || fail "$CUR: the module has functions"
printf '[module."%s:pinned_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/blind"
[ "$GATE_CODE" = 1 ] || fail "$CUR: a blind generator passed (exit $GATE_CODE)" "$out/gate.log"
[ "$(rules)" = '["no-mutants","unaccounted-function"]' ] || fail "$CUR: unexpected rules $(rules)" "$out/gate.log"
echo "    exit 1, rules $(rules): the same blindness found twice, independently"

begin "GREEN: functions whose only attribute follows the body are mutated, killed or surviving as their tests dictate (B19)"
mkdir -p "$out/only_attr"; cp "$RES/attr.json" "$out/only_attr/"
printf '[module."%s:attr_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_attr"
[ "$GATE_CODE" = 1 ] || fail "$CUR: expected the weak attributed function to leave survivors (exit $GATE_CODE)" "$out/gate.log"
[ "$(rules)" = '["survived-mutant"]' ] || fail "$CUR: unexpected rules $(rules)" "$out/gate.log"
[ "$(json '[.findings[].function] | unique')" = '["attr_weak"]' ] || fail "$CUR: survivors outside attr_weak" "$out/gate.log"
tool holds '.sources[0] as $source | $source.definitions == 3 and [$source.functions[].name] == ["attr_strong", "attr_weak", "attr_macro"]
  and all($source.functions[]; has("reason") | not) and $source.skipped == []
  and ([.mutants[].function] | group_by(.) | map({(.[0]): length}) | add | .attr_strong >= 3 and .attr_weak >= 3 and .attr_macro >= 3)' "$RES/attr.json" || fail "$CUR: bad attr report"
echo "    attr_strong: no survivor; attr_weak: $(json '.findings | list | length') survivors"

begin "RED: a generator that loses a function fails closed, in the generator (exit 2) and again in the gate"
# The generator is built once more, from its own sources with one fault: it takes only the last child of a function for its body, as it did before B19.
mkdir "$scratch/broken" "$out/gen"
cp native/mutate/*.[ch] native/mutate/BUCK "$scratch/broken/"
sed -i '/^static const struct ast_node \*body_of(/,/^}/ s/for (size_t i = 0; i < node->child_count; i++)/for (size_t i = node->child_count - 1; i < node->child_count; i++)/' "$scratch/broken/walker.c"
[ "$(diff native/mutate/walker.c "$scratch/broken/walker.c" | grep -c '^>')" = 1 ] || fail "$CUR: the fault is not in the generator"
run "$out/gen.log" build //native/mutate:mutate_gen //selftest/scratch_mut/broken:mutate_gen --show-full-output || fail "$CUR: buck2 build failed" "$out/gen.log"
# run as the c_mutants action runs it (#402): in the project root, the module in the root cell, `--out` in buck-out
gen() { # gen TARGET OUT: the exit code goes to GEN_CODE
  local program
  program="$(awk -v t="root$1" '$1 == t { print $2 }' "$out/gen.log" | tail -1)"
  [ -x "$program" ] || fail "$CUR: no $1" "$out/gen.log"
  mkdir -p "$out/gen/buck-out/v2/gen/root/t"
  cp selftest/mutate/attributes.c selftest/mutate/attributes.ast.json "$out/gen/"
  (cd "$out/gen" && "$program" --src attributes.c --ast attributes.ast.json --cscan unread --product-cell root --product-root . --out "buck-out/v2/gen/root/t/$2") > "$out/gen.said" 2>&1
  GEN_CODE=$?
}
gen //native/mutate:mutate_gen good.json
[ "$GEN_CODE" = 0 ] || fail "$CUR: the generator exited $GEN_CODE" "$out/gen.said"
tool say '"    the generator: exit 0 with \(.definitions | number) definitions"' "$out/gen/buck-out/v2/gen/root/t/good.json" || fail "$CUR: no report"
gen //selftest/scratch_mut/broken:mutate_gen bad.json
[ "$GEN_CODE" = 2 ] && [ ! -e "$out/gen/buck-out/v2/gen/root/t/bad.json" ] && grep -q after_noinline "$out/gen.said" && grep -q "accounting failed" "$out/gen.said" ||
  fail "$CUR: the broken generator was not refused (exit $GEN_CODE)" "$out/gen.said"
echo "    the broken generator: exit 2, writes nothing: $(head -c 200 "$out/gen.said")"
rm -rf "$scratch/broken"
# the gate's own cross-check: a report whose generator dropped a function (and lied about nothing else)
mkdir -p "$out/lost"
jq -c '.sources[0].functions |= map(select(.name != "attr_weak")) | .mutants |= map(select(.function != "attr_weak"))' "$RES/attr.json" > "$out/lost/attr.json" ||
  fail "$CUR: the report of attr"
printf '[module."%s:attr_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/lost"
[ "$GATE_CODE" = 1 ] || fail "$CUR: a report that lost a function passed (exit $GATE_CODE)" "$out/gate.log"
[ "$(rules)" = '["unaccounted-function"]' ] || fail "$CUR: unexpected rules $(rules)" "$out/gate.log"
echo "    gate: exit 1, $(json '.findings[0].definitions') definitions but $(json '.findings[0].listed') listed -> $(rules)"
printf '[module."%s:pinned_mutants"]\n' "$pkg" > "$out/policy.toml"

begin "GREEN: the strongly pinned module has no survivor and has equivalents (TCE)"
mkdir -p "$out/only_pinned"; cp "$RES/pinned.json" "$out/only_pinned/"
gate "$out/only_pinned"
[ "$GATE_CODE" = 0 ] || fail "$CUR: expected exit 0, got $GATE_CODE" "$out/gate.log"
v="$(verdicts)"
echo "    $v"
tool holds '["relational", "arithmetic", "logical", "condition", "integer-literal", "return-value", "increment", "function-body"] - [.mutants[].operator] == []' "$RES/pinned.json" ||
  fail "$CUR: bad pinned report"
echo "    compile statuses: $(tool say '[.mutants[].compile.status] | group_by(.) | map({(.[0]): length}) | add' "$RES/pinned.json")"
tool holds '[.metadata.modules[].verdicts] | length == 1 and (.[0] | .survived == 0 and .equivalent >= 1 and .["killed-assert"] >= 10)' "$out/result.json" || fail "$CUR: counts"

begin "RED: code a macro of the product writes is an error; the constant macro next to an operator is not"
mkdir -p "$out/only_macro"; cp "$RES/macro.json" "$out/only_macro/"
printf '[module."%s:macro_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_macro"
[ "$GATE_CODE" = 1 ] || fail "$CUR: macro-hidden code passed (exit $GATE_CODE)" "$out/gate.log"
[ "$(rules)" = '["macro-hidden-code"]' ] || fail "$CUR: unexpected rules $(rules)" "$out/gate.log"
line_of() { awk -v text="$1" 'index($0, text) { print NR; exit }' "$scratch/m/macro.c"; }
use="$(line_of 'if (IS_NEG(x))')" define="$(line_of '#define IS_NEG')" limit="$(line_of 'if (x > LIMIT)')"
tool holds --argjson use "$use" --argjson define "$define" --argjson limit "$limit" '.[0] as $result | .[1] as $report
  | [$result.findings[] | [.function, .macro, .line, (.file | sub(".*/"; ""))]] == [["macro_sign", "IS_NEG", $use, "macro.c"]]
    and ([$report.mutants[] | select(need("line") == $use or need("line") == $define)] == [])
    and [$report.mutants[] | select(need("line") == $limit and need("operator") == "relational").replacement] == ["<=", ">="]
    and [$report.sources[0].hidden[] | [.function, .macro, .line]] == [["macro_sign", "IS_NEG", $use]]' "$out/result.json" "$RES/macro.json" || fail "$CUR: bad macro findings"
echo "    macro-hidden-code at line $use (IS_NEG); no mutant on lines $define, $use; x > LIMIT (line $limit) mutated"
[ "$(json '[.findings[] | [.rule, .severity]] | unique')" = '[["macro-hidden-code","error"]]' ] \
  || fail "$CUR: findings: $(json '.findings')" "$out/gate.log"
printf '[module."%s:macro_mutants"]\nlevel = "L2"\n' "$pkg" > "$out/policy.toml"
gate "$out/only_macro"
[ "$GATE_CODE" = 2 ] || fail "$CUR: a policy with the obsolete level key was not refused (exit $GATE_CODE)" "$out/gate.log"
echo "    an error; a policy that still names a level: exit 2 (#31)"
printf '[module."%s:pinned_mutants"]\n' "$pkg" > "$out/policy.toml"

# T051: the condition and return-value mutants of lit_get had the function-body mutant's object at -O2 (duplicates); at -O0
# they differ, so they run, and the weak test leaves them alive too.
begin "RED: a toolchain NULL in a condition, enumerators, strings and characters are mutated, and weak tests leave exactly their survivors (T035)"
cat >> "$scratch/m/BUCK" <<'EOF'

c_library(name = "lit", srcs = ["lit.c"], headers = ["lit.h"])
c_test(name = "lit_test", srcs = ["lit_test.c"], deps = [":lit"])
c_mutants(name = "lit_mutants", module = ":lit", tests = [":lit_test"])
EOF
cat > "$scratch/m/lit.h" <<'EOF'
#ifndef LIT_H
#define LIT_H
typedef enum { LIT_OK = 0, LIT_ERR_LOW = 1, LIT_ERR_HIGH = 2 } lit_status;
int lit_get(const int *p);
lit_status lit_check(int v);
const char *lit_name(void);
char lit_letter(void);
#endif
EOF
cat > "$scratch/m/lit.c" <<'EOF'
#include "lit.h"

#include <stddef.h>

int lit_get(const int *p)
{
    int v = 0;
    if (p != NULL) {
        v = *p;
    }
    return v;
}

lit_status lit_check(int v)
{
    if (v < 0) {
        return LIT_ERR_LOW;
    }
    if (v > 9) {
        return LIT_ERR_HIGH;
    }
    return LIT_OK;
}

const char *lit_name(void) { return "lit"; }

char lit_letter(void) { return 'q'; }
EOF
cat > "$scratch/m/lit_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "lit.h"

static void t_lit(ctest_t *t)
{
    int zero = 0;
    CHECK_EQ_I64(t, lit_get(&zero), 0);
    CHECK_EQ_I64(t, lit_check(0), LIT_OK);
    CHECK_EQ_I64(t, lit_check(5), LIT_OK);
    CHECK_EQ_I64(t, lit_check(9), LIT_OK);
    CHECK(t, lit_check(-1) != LIT_OK);
    CHECK(t, lit_check(10) != LIT_OK);
    CHECK(t, lit_name() != NULL);
    CHECK(t, lit_letter() != 0);
}

CTEST_SUITE("lit", { "lit", t_lit })
EOF
run "$out/build_lit.log" build "$pkg:lit_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_lit.log"
p="$(awk -v t="$pkg:lit_mutants" 'index($1, t) {print $2}' "$out/build_lit.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for lit"
mkdir -p "$out/only_lit"; cp "$p" "$out/only_lit/lit.json"
printf '[module."%s:lit_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_lit"
[ "$GATE_CODE" = 1 ] || fail "$CUR: expected exit 1, got $GATE_CODE" "$out/gate.log"
got="$(json '[.findings[] | select(need("rule") == "survived-mutant") | .function + "|" + .operator + "|" + (.line | tostring) + "|" + .replacement] | sort | join("\n")')"
want="$(cat <<'EOF'
lit_check|enum-constant|17|LIT_ERR_HIGH
lit_check|header-constant|14|1
lit_check|header-constant|14|2
lit_check|header-constant|14|3
lit_get|condition|8|!(p != NULL)
lit_get|function-body|6|{ (void)p; return 0; }
lit_get|integer-literal|7|1
lit_get|return-value|11|((void)(v), (int)0)
lit_letter|char-literal|27|('q' + 1)
lit_name|string-literal|25|""
lit_name|string-literal|25|m
EOF
)"
[ "$got" = "$want" ] || fail "$CUR: survivors differ from the expected list" <(printf 'got:\n%s\nwant:\n%s\n' "$got" "$want")
tool holds '(.mutants | group_by(.operator) | map({(.[0].operator): (map(.function) | unique)}) | add) as $by
  | ($by.condition | index("lit_get") != null) and $by["enum-constant"] == ["lit_check"] and $by["string-literal"] == ["lit_name"] and $by["char-literal"] == ["lit_letter"]
    and .sources[0].hidden == []' "$out/only_lit/lit.json" || fail "$CUR: bad lit report"
tool holds '.header_constants.objects == 2 and ([.header_constants.constants[] | [.name, .literal, .function, .k]] | sort)
    == [["LIT_ERR_HIGH", "2", "lit_check", 2], ["LIT_ERR_LOW", "1", "lit_check", 2], ["LIT_OK", "0", "lit_check", 2]]
    and ([.header_constants.constants[].file] | unique) == ["selftest/scratch_mut/m/lit.h"]
    and ([.header_constants.constants[] | [.name, [.mutants[].replacement]]] | sort) == [["LIT_ERR_HIGH", ["3", "1"]], ["LIT_ERR_LOW", ["2", "0"]], ["LIT_OK", ["1"]]]
    and all(.header_constants.constants[].objects[]; (.paths | length) > 0)
    and ([.mutants[] | select(.operator == "header-constant") | [.header.name, .replacement, ([.runs[].rc] | any(. != 0))]] | sort)
      == [["LIT_ERR_HIGH", "1", false], ["LIT_ERR_HIGH", "3", false], ["LIT_ERR_LOW", "0", true], ["LIT_ERR_LOW", "2", false], ["LIT_OK", "1", true]]' "$out/only_lit/lit.json" \
  || fail "$CUR: bad header constants of lit: $(tool say .header_constants "$out/only_lit/lit.json")"
echo "    header constants of lit.h: all three are used by lit.c and lit_test.c (lit_test.c names LIT_OK, a word of the same enum); of their 5 mutants 3 survive, 2 are killed"
# the header mutants of lit.h: LIT_ERR_HIGH 2 -> 3 and 2 -> 1 and LIT_ERR_LOW 1 -> 2 survive (the test compares with the names, and no
# other value meets), LIT_OK 0 -> 1 and LIT_ERR_LOW 1 -> 0 are killed (two statuses become equal)
# (the condition and return-value mutants of `p != NULL` compile to the function-body mutant's object at -O2 but not at -O0)
echo "    survivors exactly as expected: $(printf '%s\n' "$got" | wc -l)"
printf '[module."%s:pinned_mutants"]\n' "$pkg" > "$out/policy.toml"

begin "GREEN: struct returns, direct and through typedefs, get mutants that all compile, and a strong test kills them all (T050)"
cat >> "$scratch/m/BUCK" <<'EOF'

c_library(name = "rec", srcs = ["rec.c"], headers = ["rec.h"])
c_test(name = "rec_test", srcs = ["rec_test.c"], deps = [":rec"])
c_mutants(name = "rec_mutants", module = ":rec", tests = [":rec_test"])
EOF
cat > "$scratch/m/rec.h" <<'EOF'
#ifndef REC_H
#define REC_H
typedef struct { int a; int b; } rec_box_t;
typedef struct rec_span { int ptr; int len; } rec_span_t;
typedef rec_span_t rec_span2_t;
struct rec_pair { int lo; int hi; };
rec_box_t rec_box(int x, int y);
rec_span_t rec_span(int len);
rec_span2_t rec_span2(int len);
struct rec_pair rec_pair(int x, int y);
#endif
EOF
cat > "$scratch/m/rec.c" <<'EOF'
#include "rec.h"

rec_box_t rec_box(int x, int y)
{
    rec_box_t r;
    r.a = x;
    r.b = y;
    return r;
}

rec_span_t rec_span(int len)
{
    rec_span_t r;
    r.ptr = 7;
    r.len = len;
    return r;
}

rec_span2_t rec_span2(int len)
{
    rec_span2_t r;
    r.ptr = 9;
    r.len = len;
    return r;
}

struct rec_pair rec_pair(int x, int y)
{
    struct rec_pair r;
    r.lo = x;
    r.hi = y;
    return r;
}
EOF
cat > "$scratch/m/rec_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "rec.h"

static void t_rec(ctest_t *t)
{
    rec_box_t b = rec_box(3, 4);
    rec_span_t s = rec_span(5);
    rec_span2_t s2 = rec_span2(6);
    struct rec_pair p = rec_pair(1, 2);
    CHECK_EQ_I64(t, b.a, 3);
    CHECK_EQ_I64(t, b.b, 4);
    CHECK_EQ_I64(t, s.ptr, 7);
    CHECK_EQ_I64(t, s.len, 5);
    CHECK_EQ_I64(t, s2.ptr, 9);
    CHECK_EQ_I64(t, s2.len, 6);
    CHECK_EQ_I64(t, p.lo, 1);
    CHECK_EQ_I64(t, p.hi, 2);
}

CTEST_SUITE("rec", { "rec", t_rec })
EOF
run "$out/build_rec.log" build "$pkg:rec_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_rec.log"
p="$(awk -v t="$pkg:rec_mutants" 'index($1, t) {print $2}' "$out/build_rec.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for rec"
mkdir -p "$out/only_rec"; cp "$p" "$out/only_rec/rec.json"
printf '[module."%s:rec_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_rec"
[ "$GATE_CODE" = 0 ] || fail "$CUR: expected exit 0, got $GATE_CODE" "$out/gate.log"
tool holds '(.sources[0].functions | list | length > 0 and all(.reason == null)) and (.mutants | length) > 0 and all(.mutants[]; .compile | need("status") != "unviable")
  and (.mutants as $mutants | all("rec_box", "rec_span", "rec_span2", "rec_pair"; . as $name | ["function-body", "return-value"] - [$mutants[] | select(need("function") == $name).operator] == []))' \
  "$out/only_rec/rec.json" || fail "$CUR: bad rec report"
echo "    gate green: no unviable mutant, no no-assert-kill-function, no survivor"

begin "GREEN: a module of two sources in two directories (the right object is swapped on relink)"
mkdir -p "$out/only_multi"; cp "$RES/multi.json" "$out/only_multi/"
printf '[module."%s:multi_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_multi"
[ "$GATE_CODE" = 0 ] || fail "$CUR: expected exit 0, got $GATE_CODE" "$out/gate.log"
tool holds '([.mutants[].file] | unique) as $files | $files == ["selftest/scratch_mut/m/multi_a.c", "selftest/scratch_mut/m/sub/multi_b.c"]
  and (.sources | length == 2 and all(.baseline.hash == (.original.hash | text))) and ([.mutants[] | select((need("runs") | length) > 0).file] | unique) == $files' "$RES/multi.json" ||
  fail "$CUR: bad multi report"
echo "    $(verdicts)"

begin "RED: code no mutant can reach (a function made by a macro, an inline function in a header) fails"
mkdir -p "$out/only_hidden"; cp "$RES/hidden.json" "$out/only_hidden/"
printf '[module."%s:hidden_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_hidden"
[ "$GATE_CODE" = 1 ] || fail "$CUR: unreachable functions passed (exit $GATE_CODE)" "$out/gate.log"
[ "$(rules)" = '["unmutated-function"]' ] || fail "$CUR: unexpected rules $(rules)" "$out/gate.log"
got="$(json '[.findings[] | .function + ":" + .reason] | sort | join("\n")')"
[ "$got" = "inl:header
twice:macro" ] || fail "$CUR: unexpected functions: $got"
echo "    $(echo $got | tr '\n' ' ')- and plain() was mutated: $(verdicts)"

begin "RED: tampered reports fail closed (a live mutant without a run, a red baseline, a harness that is not the real build)"
printf '[module."%s:pinned_mutants"]\n' "$pkg" > "$out/policy.toml"
for case in missing-run baseline-red harness-mismatch; do
  rm -rf "$out/tamper"; mkdir -p "$out/tamper"
  case "$case" in
    missing-run) change='(first(.mutants[] | select(.runs != {})) | .runs) = {}' ;;
    baseline-red) change='.baseline_runs["selftest_scratch_mut_m__pinned_test"].results |= sub("\"status\":\"pass\""; "\"status\":\"fail\"")' ;;
    *) change='.sources[0].original.hash = "0" * 64' ;;
  esac
  jq -c "$change" "$RES/pinned.json" > "$out/tamper/pinned.json" && ! tool holds '.[0] == .[1]' "$RES/pinned.json" "$out/tamper/pinned.json" > /dev/null 2>&1 || fail "$CUR: cannot make $case"
  gate "$out/tamper"
  [ "$GATE_CODE" = 1 ] || fail "$CUR: $case passed (exit $GATE_CODE)" "$out/gate.log"
  [ "$(rules)" = "[\"$case\"]" ] || fail "$CUR: $case gave $(rules)" "$out/gate.log"
  echo "    $case -> $(rules)"
done

# #270: an equivalent mutant loosens a check, so the approval also needs a countersignature by a key of the human
# signers file. Both keys are throwaway keys made here: `orchestrator` is the agent role, `owner` the human.
begin "equivalent-mutant approvals: unsigned survivor fails, agent-only approval fails human-signature-missing, countersigned approval of its id passes, other ids do not"
mkdir -p "$out/only_equiv"; cp "$RES/equiv.json" "$out/only_equiv/"
printf '[module."%s:equiv_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_equiv"
[ "$GATE_CODE" = 1 ] || fail "$CUR: the equivalent survivor passed without approval" "$out/gate.log"
id="$(json '[.findings[] | select(need("rule") == "survived-mutant").id][0]')"
old_line="$(json '[.findings[] | select(need("rule") == "survived-mutant").line][0]')"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant")] | length')" = 1 ] || fail "$CUR: expected one survivor" "$out/gate.log"
ssh-keygen -q -t ed25519 -N "" -C orchestrator -f "$out/key" >/dev/null || fail "$CUR: ssh-keygen"
ssh-keygen -q -t ed25519 -N "" -C owner -f "$out/human_key" >/dev/null || fail "$CUR: ssh-keygen"
printf 'orchestrator namespaces="c-rigor-gate" %s\n' "$(cat "$out/key.pub")" > "$out/allowed_signers"
printf 'owner namespaces="c-rigor-gate-human" %s\n' "$(cat "$out/human_key.pub")" > "$out/human_signers"
head_sha="$(git rev-parse HEAD)"
mkdir -p "$out/approvals" "$out/approvals_wrong"
approval="$("${RIGOR[@]}" approve --kind equivalent-mutant --scope "$id" --reason "n <= 0 and n < 0 agree at 0" \
  --repo-sha "$head_sha" --key "$out/key" --out "$out/approvals")" || fail "$CUR: approve"
wrong="$("${RIGOR[@]}" approve --kind equivalent-mutant --scope "0000000000000000" --reason "wrong id" \
  --repo-sha "$head_sha" --key "$out/key" --out "$out/approvals_wrong")" || fail "$CUR: approve"
AP=(--allowed-signers "$out/allowed_signers" --human-signers "$out/human_signers" --repo . --head "$head_sha")
gate "$out/only_equiv" --approvals "$out/approvals" "${AP[@]}"
[ "$GATE_CODE" = 1 ] || fail "$CUR: an approval signed only by the agent role passed (exit $GATE_CODE)" "$out/gate.log"
[ "$(json '[.findings[] | select(need("rule") == "forged-approval").reason] | sort')" = '["human-signature-missing"]' ] ||
  fail "$CUR: the agent-only approval did not fail human-signature-missing" "$out/gate.log"
"${RIGOR[@]}" countersign --approval "$approval" --key "$out/human_key" >/dev/null || fail "$CUR: countersign"
"${RIGOR[@]}" countersign --approval "$wrong" --key "$out/human_key" >/dev/null || fail "$CUR: countersign"
gate "$out/only_equiv" --approvals "$out/approvals" "${AP[@]}"
[ "$GATE_CODE" = 0 ] || fail "$CUR: a countersigned approval of the id did not pass (exit $GATE_CODE)" "$out/gate.log"
gate "$out/only_equiv" --approvals "$out/approvals_wrong" "${AP[@]}"
[ "$GATE_CODE" = 1 ] || fail "$CUR: an approval of another id passed" "$out/gate.log"
echo "    survivor $id: fails alone, fails with an agent-only approval, passes countersigned, fails with another id's"

begin "mutant ids do not depend on line numbers (a comment line is inserted at the top of equiv.c)"
sed -i '1i /* an unrelated first line */' "$scratch/m/equiv.c"
run "$out/build_ids.log" build "$pkg:equiv_mutants" "$pkg:multi_mutants" "$pkg:hidden_mutants" --show-full-output || fail "$CUR: build" "$out/build_ids.log"
p="$(awk -v t="$pkg:equiv_mutants" 'index($1, t) {print $2}' "$out/build_ids.log" | tail -1)"
mkdir -p "$out/shifted"; cp "$p" "$out/shifted/equiv.json"
gate "$out/shifted"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant").id][0]')" = "$id" ] || fail "$CUR: the survivor id changed"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant").line][0]')" = $((old_line + 1)) ] || fail "$CUR: the line did not move"
echo "    same id $id, line moved $old_line -> $((old_line + 1))"
sed -i '1d' "$scratch/m/equiv.c"

# T058 / B18 (R001 R6): ids are bound to the mutated token and to the body of the function. The approved `<=` -> `<`
# of twice_pos is rewritten so that the same group and ordinal now names a mutation that changes the result for
# n = 100 and that no test checks. The old approval must not cover it. (This is a step here and not a canary because
# the canary pack carries no signed approvals.)
begin "approval drift: after the function body changes, the old equivalent-mutant approval covers nothing"
cp "$scratch/m/equiv.c" "$out/equiv.c.orig"
cat > "$scratch/m/equiv.c" <<'EOF'
#include "equiv.h"

int twice_pos(int n)
{
    if (n > 0 && n <= 100) {
        return n * 2;
    }
    return 0;
}
EOF
run "$out/build_drift.log" build "$pkg:equiv_mutants" --show-full-output || fail "$CUR: build" "$out/build_drift.log"
p="$(awk -v t="$pkg:equiv_mutants" 'index($1, t) {print $2}' "$out/build_drift.log" | tail -1)"
mkdir -p "$out/drift"; cp "$p" "$out/drift/equiv.json"
gate "$out/drift" --approvals "$out/approvals" "${AP[@]}"
[ "$GATE_CODE" = 1 ] || fail "$CUR: the old approval covered the drifted function (exit $GATE_CODE)" "$out/gate.log"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant" and need("original") == "<=" and need("replacement") == "<") | need("id")] != []')" = true ] || fail "$CUR: the untested <= -> < mutant is not a survivor" "$out/gate.log"
[ "$(json '[.findings[] | select(type != "object" or .id == "'"$id"'")]')" = "[]" ] || fail "$CUR: the old id still names a mutant of the edited function" "$out/gate.log"
[ "$(json '.metadata.approvals_used')" = "[]" ] || fail "$CUR: the old approval was used" "$out/gate.log"
echo "    old id $id names nothing now; no approval used; the same-ordinal <= -> < survives"
cp "$out/equiv.c.orig" "$scratch/m/equiv.c"

begin "WARM: an unchanged tree executes no action"
build_all "$out/build2.log" || fail "$CUR: buck2 build failed" "$out/build2.log"
n="$(executed "$out/build2.log")"
[ "$n" = 0 ] || fail "$CUR: $n actions executed on an unchanged tree" "$out/build2.log"
echo "    0 actions executed"

begin "a one-line test strengthening kills a survivor and re-runs only the weak module's mutants"
live="$(tool say '[.mutants[] | select((need("runs") | length) > 0)] | length' "$RES/weak.json")"
# (the constant is random, so that the same edit made in an earlier run cannot come from the RE cache)
k=$((RANDOM + 1))
sed -i "s|    CHECK_EQ_I64(t, double_it(0), 0);|    CHECK_EQ_I64(t, double_it(0), 0);\n    CHECK_EQ_I64(t, double_it($k), $((2 * k)));|" "$scratch/m/weak_test.c"
grep -q "double_it($k)" "$scratch/m/weak_test.c" || fail "$CUR: the test edit did not apply"
build_all "$out/build3.log" || fail "$CUR: buck2 build failed" "$out/build3.log"
n="$(executed "$out/build3.log")"
echo "    executed $n actions; the weak module has $live live mutants"
# T064: the live mutants of the weak module run in batches of at most 16 (one action per batch and test), plus the
# test's compile, the baseline run and the report; before batching this was one action per live mutant
[ "$n" -ge 3 ] && [ "$n" -le 8 ] || fail "$CUR: expected 3 to 8 actions for $live live mutants (batched), got $n" "$out/build3.log"
printf '[module."%s:weak_mutants"]\n' "$pkg" > "$out/policy.toml"
mkdir -p "$out/weak_after"; cp "$RES/weak.json" "$out/weak_after/"
gate "$out/weak_after"
[ "$GATE_CODE" = 1 ] || fail "$CUR: expected survivors to remain" "$out/gate.log"
survivors="$(json '[.findings[] | select(need("rule") == "survived-mutant") | select(need("function") == "double_it")] | length')"
[ "$survivors" = 0 ] || fail "$CUR: the double_it survivor is still there"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant")] | length')" = 5 ] || fail "$CUR: expected 5 survivors left"
echo "    double_it body survivor killed; 5 survivors left"

begin "WARM again"
build_all "$out/build4.log" || fail "$CUR: buck2 build failed" "$out/build4.log"
[ "$(executed "$out/build4.log")" = 0 ] || fail "$CUR: actions executed on an unchanged tree" "$out/build4.log"
echo "    0 actions executed"

begin "GREEN: tests that use a header-only kit are mutated (no archive of the kit is linked), failures carry normalised reasons only (T034, T067)"
mkdir -p "$out/only_uninit"; cp "$RES/uninit.json" "$out/only_uninit/"
tool holds '[.mutants[] | .runs[]] as $runs | $runs != [] and all($runs[]; IN(.rc; 0, 1, -1, -9))
  and ([$runs[] | .results // "" | split("\n")[] | select(. != "") | fromjson | select(has("id"))] as $rows
    | all($rows[]; .asserts == 0 or .asserts == 1)
      and ([$rows[] | select(.status == "fail").reason] as $reasons | any($reasons[]; startswith("0 of 0"))
        and all($reasons[]; . == "0 of 0 checks failed; first: (not stored)" or (startswith("0 of 0") or test("[0-9]") | not))))' "$RES/uninit.json" || fail "$CUR: bad uninit report"
printf '[module."%s:uninit_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_uninit"
[ "$GATE_CODE" = 0 ] || [ "$GATE_CODE" = 1 ] || fail "$CUR: the gate did not grade the module (exit $GATE_CODE)" "$out/gate.log"
echo "    graded: $(verdicts)"

begin "RED: a dependency that provides neither a library nor a header is a build error, not silently dropped (T034)"
if run "$out/bare.log" build "$pkg:bare_mutants"; then fail "$CUR: the build with a bare dependency succeeded" "$out/bare.log"; fi
grep -q "provides neither a library nor headers" "$out/bare.log" || fail "$CUR: the build failed for another reason" "$out/bare.log"
echo "    failed in analysis: $(grep -m1 'provides neither a library nor headers' "$out/bare.log" | sed 's/^ *//' | cut -c1-160)"

begin "DETERMINISM: two cold-keyed grades of the same module give byte-identical reports (T034)"
# A nonce in a string of the test (a comment would not change the object) re-keys every test link and run without
# changing a byte the report records about the module, so every live mutant is run again; the uninit mutants read
# garbage. The layout mutants read heap memory whose bits follow the address layout: with the layout chosen at random, the
# two builds of each of them agree only by chance (#427). The count of executed actions printed below shows it.
det_build() {
  local nonce="$1" side="$2" log="$out/det_$1.log" p name
  for name in uninit layout; do
    sed -i "/^const char det_nonce\[\]/d" "$scratch/m/${name}_test.c"
    sed -i "1i const char det_nonce[] = \"$nonce\";" "$scratch/m/${name}_test.c"
  done
  run "$log" build "$pkg:uninit_mutants" "$pkg:layout_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$log"
  for name in uninit layout; do
    p="$(awk -v t="$pkg:${name}_mutants" 'index($1, t) {print $2}' "$log" | tail -1)"
    [ -f "$p" ] || fail "$CUR: no report for $name" "$log"
    cp "$p" "$out/det_${name}_$side.json"
  done
  echo "    nonce $nonce: executed $(executed "$log") actions"
}
n1="$(date +%s%N)-a"; n2="$(date +%s%N)-b"
det_build "$n1" a
det_build "$n2" b
for name in uninit layout; do
  a="$out/det_${name}_a.json" b="$out/det_${name}_b.json"
  cmp -s "$a" "$b" || fail "$CUR: the two reports of $name differ" <(diff <(jq -S . "$a") <(jq -S . "$b"))
  echo "    $name reports identical: $(wc -c < "$a") bytes, sha256 $(sha256sum "$a" | cut -c1-16)"
done

begin "RED/GREEN: a mutation the optimiser folds to the baseline object at -O2 is not equivalent unless it is at -O0 too (T051, B15)"
cat >> "$scratch/m/BUCK" <<'EOF'

c_library(name = "fold", srcs = ["fold.c"], headers = ["fold.h"])
c_test(name = "fold_test", srcs = ["fold_test.c"], deps = [":fold"])
c_mutants(name = "fold_mutants", module = ":fold", tests = [":fold_test"])
EOF
printf '#ifndef FOLD_H\n#define FOLD_H\nint fold_flag(int a);\nint fold_unit(void);\n#endif\n' > "$scratch/m/fold.h"
# `a + 1 < a` is false for every int that is defined: signed overflow is undefined, so the optimiser assumes the branch never
# runs and deletes it. A mutation in that branch (7 -> 8) therefore compiles to the baseline object at -O2. Without the
# optimiser the addition wraps, the branch runs for INT_MAX, and the mutation changes what the function returns.
cat > "$scratch/m/fold.c" <<'EOF'
#include "fold.h"

int fold_flag(int a)
{
    return (a + 1 < a) ? 7 : 3;
}

int fold_unit(void)
{
    return 1 * 1;
}
EOF
cat > "$scratch/m/fold_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "fold.h"

static void t_fold(ctest_t *t)
{
    CHECK_EQ_I64(t, fold_flag(0), 3);
    CHECK_EQ_I64(t, fold_flag(2147483647), 3);
    CHECK_EQ_I64(t, fold_unit(), 1);
}

CTEST_SUITE("fold", { "fold", t_fold })
EOF
run "$out/build_fold.log" build "$pkg:fold_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_fold.log"
p="$(awk -v t="$pkg:fold_mutants" 'index($1, t) {print $2}' "$out/build_fold.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for fold"
echo "    built, executed $(executed "$out/build_fold.log") actions"
mkdir -p "$out/only_fold"; cp "$p" "$out/only_fold/fold.json"
if [ -n "${MUTATE_SAVE_RES:-}" ]; then cp "$p" "$MUTATE_SAVE_RES/fold.json"; cp "$out/det_uninit_a.json" "$MUTATE_SAVE_RES/det_a.json"; cp "$out/det_layout_a.json" "$MUTATE_SAVE_RES/det_layout_a.json"; fi
tool holds '.sources[0].baseline.hash as $o2 | .sources[0].baseline_o0.hash as $o0 | ($o2 | text) != ($o0 | text)
  and (first(.mutants[] | select(need("function") == "fold_flag" and need("original") == "7" and need("replacement") == "8")) | .compile.hash == $o2 and (.compile.o0.hash | text) != $o0 and (.runs | length) > 0)
  and (first(.mutants[] | select(need("function") == "fold_unit" and need("operator") == "arithmetic")) | .compile.hash == $o2 and .compile.o0.hash == $o0 and .runs == {})' "$out/only_fold/fold.json" ||
  fail "$CUR: bad fold report"
echo "    fold_flag 7 -> 8: -O2 object == baseline, -O0 object differs, ran;  fold_unit 1 * 1 -> 1 / 1: identical at both, no run"
tool say '"    -O0 compiles in this report: \([.mutants[] | select(.compile | has("o0"))] | length) of \(.mutants | length) mutants, plus \(.sources | length) baseline"' "$out/only_fold/fold.json"
printf '[module."%s:fold_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_fold"
[ "$GATE_CODE" = 1 ] || fail "$CUR: expected exit 1, got $GATE_CODE" "$out/gate.log"
got="$(json '[.findings[] | .function + "|" + .operator + "|" + .replacement] | sort | join("\n")')"
want='fold_flag|integer-literal|0'
[ "$got" = "$want" ] || fail "$CUR: findings differ from the expected list" <(printf 'got:\n%s\nwant:\n%s\n' "$got" "$want")
tool holds '[.metadata.modules[]] | length == 1 and (.[0] | (.tce.equivalent_o0 | number) > 0 and .tce.equivalent_o0 < (.tce.equivalent_o2 | number)
  and .verdicts.equivalent == .tce.equivalent_o0 and .verdicts["killed-assert"] >= 2 and .verdicts.survived == 1)' "$out/result.json" || fail "$CUR: tce metadata"
echo "    the folded mutants ran at -O0: the INT_MAX check kills the ones that change the result, 1 -> 0 survives (it returns 3 like the optimised build); fold_unit stays equivalent"

begin "RED/GREEN: a mutant that only leaves a variable unused compiles and runs, it is not unviable (#430)"
cat >> "$scratch/m/BUCK" <<'EOF'

c_library(name = "quiet", srcs = ["quiet.c"], headers = ["quiet.h"])
c_test(name = "quiet_test", srcs = ["quiet_test.c"], deps = [":quiet"])
c_mutants(name = "quiet_mutants", module = ":quiet", tests = [":quiet_test"])
EOF
printf '#ifndef QUIET_H\n#define QUIET_H\nint quiet_twice(int value);\n#endif\n' > "$scratch/m/quiet.h"
# Deleting the call leaves `noted` unused: under the module's -Werror the mutant would not compile, and a test that
# misses the deletion would never be seen. Mutants are compiled with warnings off.
cat > "$scratch/m/quiet.c" <<'EOF'
#include "quiet.h"

static int quiet_seen;

static void quiet_note(int value)
{
    quiet_seen = value;
}

int quiet_twice(int value)
{
    int noted = value * 2;
    quiet_note(noted);
    return quiet_seen;
}
EOF
cat > "$scratch/m/quiet_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "quiet.h"

static void t_twice(ctest_t *t)
{
    CHECK_EQ_I64(t, quiet_twice(3), 6);
}

CTEST_SUITE("quiet", { "twice", t_twice })
EOF
run "$out/build_quiet.log" build "$pkg:quiet_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_quiet.log"
p="$(awk -v t="$pkg:quiet_mutants" 'index($1, t) {print $2}' "$out/build_quiet.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for quiet"
tool holds '(first(.mutants[] | select(need("function") == "quiet_twice" and need("replacement") == "(void)0")) | .compile.status != "unviable" and (.runs | length) > 0)
  and all(.mutants[]; .compile | need("status") != "unviable")' "$p" || fail "$CUR: the deleted call is unviable or did not run" "$p"
echo "    quiet_note(noted) -> (void)0 compiled with \`noted\` unused and ran; no mutant of the module is unviable"

begin "RED/GREEN: a mutant that makes a real-directory test write forever is stopped by the resource limits and is killed (T097)"
cat >> "$scratch/m/BUCK" <<'EOF'

c_library(name = "runaway", srcs = ["runaway.c"], headers = ["runaway.h"])
c_test(name = "runaway_test", srcs = ["runaway_test.c"], deps = [":runaway"])
c_mutants(name = "runaway_mutants", module = ":runaway", tests = [":runaway_test"])
EOF
cat > "$scratch/m/runaway.h" <<'EOF'
#ifndef RUNAWAY_H
#define RUNAWAY_H
typedef long (*runaway_sink)(void *ctx, const char *p, unsigned long n);
int runaway_store(runaway_sink sink, void *ctx, const char *p, unsigned long n);
#endif
EOF
# The write retry of the incident: `left -= w` -> `left += w` never finishes, and the sink writes the same bytes forever.
cat > "$scratch/m/runaway.c" <<'EOF'
#include "runaway.h"

int runaway_store(runaway_sink sink, void *ctx, const char *p, unsigned long n)
{
    unsigned long left = n;
    while (left > 0) {
        long w = sink(ctx, p, left);
        if (w <= 0) {
            return -1;
        }
        left -= (unsigned long)w;
    }
    return 0;
}
EOF
cat > "$scratch/m/runaway_test.c" <<'EOF'
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include "ctest/ctest.h"
#include "runaway.h"

typedef struct { int fd; long total; } file_t;

/* A real file under $TMPDIR. Its own bound (1 GiB) only matters if the harness had no limits. */
static long file_sink(void *ctx, const char *p, unsigned long n)
{
    file_t *f = ctx;
    long w;
    if (f->total > (1L << 30)) {
        return -1;
    }
    w = (long)write(f->fd, p, n > 4096 ? 4096 : n);
    f->total += w > 0 ? w : 0;
    return w;
}

static void t_store(ctest_t *t)
{
    static char buf[10000];
    static char path[512];
    const char *dir = getenv("TMPDIR");
    file_t f;
    (void)snprintf(path, sizeof path, "%s/runaway.dat", dir == NULL ? "/tmp" : dir);
    f.fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    f.total = 0;
    CHECK(t, f.fd >= 0);
    CHECK_EQ_I64(t, runaway_store(file_sink, &f, buf, sizeof buf), 0);
    CHECK_EQ_I64(t, f.total, (long)sizeof buf);
    (void)close(f.fd);
}

CTEST_SUITE("runaway", { "store", t_store })
EOF
t0=$SECONDS
run "$out/build_runaway.log" build "$pkg:runaway_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_runaway.log"
echo "    built in $((SECONDS - t0)) s, executed $(executed "$out/build_runaway.log") actions"
p="$(awk -v t="$pkg:runaway_mutants" 'index($1, t) {print $2}' "$out/build_runaway.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for runaway"
mkdir -p "$out/only_runaway"; cp "$p" "$out/only_runaway/runaway.json"
tool holds '[.mutants[] | select(need("function") == "runaway_store" and need("operator") == "compound-assignment" and need("replacement") == "+=")] | length == 1
  and ([.[0].runs[]][0] | .timed_out == false and .rc == 1
    and ([.results | split("\n")[] | select(. != "") | fromjson | select(.status == "fail").reason][0] | text | startswith("0 of 0 checks failed")))' "$out/only_runaway/runaway.json" ||
  fail "$CUR: bad runaway report"
echo "    runaway mutant: rc 1, not timed out, test failed by its own check (the write returned EFBIG at 64 MiB)"
printf '[module."%s:runaway_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_runaway"
[ "$GATE_CODE" = 0 ] || [ "$GATE_CODE" = 1 ] || fail "$CUR: the gate did not grade the module (exit $GATE_CODE)" "$out/gate.log"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant") | select(need("function") == "runaway_store" and need("replacement") == "+=")]')" = "[]" ] \
    || fail "$CUR: the runaway mutant survived"
echo "    graded: $(verdicts)"

begin "RED/GREEN: a mutant that hangs in a test is killed at the adaptive limit (20 x the baseline run, at least 5 s), not at 180 s (T122)"
cat >> "$scratch/m/BUCK" <<'EOF'

c_library(name = "hang", srcs = ["hang.c"], headers = ["hang.h"])
c_test(name = "hang_test", srcs = ["hang_test.c"], deps = [":hang"])
c_mutants(name = "hang_mutants", module = ":hang", tests = [":hang_test"])
EOF
cat > "$scratch/m/hang.h" <<'EOF'
#ifndef HANG_H
#define HANG_H
unsigned long hang_count_down(unsigned long n);
#endif
EOF
# `left -= 1` -> `left += 1` never reaches 0 (2^64 steps): the test binary hangs.
cat > "$scratch/m/hang.c" <<'EOF'
#include "hang.h"

unsigned long hang_count_down(unsigned long n)
{
    volatile unsigned long left = n;
    while (left != 0) {
        left -= 1;
    }
    return left;
}
EOF
cat > "$scratch/m/hang_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "hang.h"

static void t_down(ctest_t *t)
{
    CHECK_EQ_I64(t, (long)hang_count_down(5), 0);
}

CTEST_SUITE("hang", { "down", t_down })
EOF
t0=$SECONDS
run "$out/build_hang.log" build "$pkg:hang_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_hang.log"
echo "    built in $((SECONDS - t0)) s, executed $(executed "$out/build_hang.log") actions"
p="$(awk -v t="$pkg:hang_mutants" 'index($1, t) {print $2}' "$out/build_hang.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for hang"
mkdir -p "$out/only_hang"; cp "$p" "$out/only_hang/hang.json"
tool holds '([.mutants[] | select(need("function") == "hang_count_down" and need("operator") == "compound-assignment" and need("replacement") == "+=")] | length == 1 and ([.[0].runs[]][0] | .timed_out == true and .rc == -9 and .limit == "adaptive"))
  and ([.baseline_runs[]][0] | .rc == 0 and .timed_out == false)' "$out/only_hang/hang.json" || fail "$CUR: bad hang report"
echo "    hanging mutant: timed out (rc -9) at the adaptive limit, below the fixed 180 s (#557: the run records which limit stopped it)"
printf '[module."%s:hang_mutants"]\n' "$pkg" > "$out/policy.toml"
gate "$out/only_hang"
[ "$GATE_CODE" = 0 ] || [ "$GATE_CODE" = 1 ] || fail "$CUR: the gate did not grade the module (exit $GATE_CODE)" "$out/gate.log"
[ "$(json '[.findings[] | select(need("rule") == "survived-mutant") | select(need("function") == "hang_count_down" and need("replacement") == "+=")]')" = "[]" ] \
    || fail "$CUR: the hanging mutant survived"
echo "    graded: $(verdicts)"

# --------------------------------------------------------------------------------------
# T095: `system_libs = ["pthread"]`. A module that starts a real pthread links into its c_test (release and san), a
# c_binary and every mutant binary of its c_mutants; the same code without the declaration does not link.
# thread_test stops after a failed sum of 4 (#363): checks do not stop a test, so `i <= n` -> `i > n` went on into
# thread_sum(0) and counted to INT_MAX at -O0, about 2^31 steps against a 5 s limit, and timed out on a slow worker.
# Every mutant that the guard stops has already failed the check before it, so it is killed as before, only fast.
# --------------------------------------------------------------------------------------
PLAT=toolchains//:linux_
slpkg="//selftest/scratch_mut/sl"
must_pass() { local log="$out/$step.log"; run "$log" "$@" || fail "$CUR: buck2 $* failed" "$log"; }
mkdir -p "$scratch/sl"
cd "$scratch/sl"
cat > BUCK <<'EOF'
load("@gate//rules:c.bzl", "c_binary", "c_library", "c_mutants", "c_test")

c_library(name = "thread", srcs = ["thread.c"], headers = ["thread.h"], system_libs = ["pthread"], visibility = ["PUBLIC"])
c_test(name = "thread_test", srcs = ["thread_test.c"], deps = [":thread"])
c_binary(name = "thread_bin", srcs = ["thread_bin.c"], deps = [":thread"])
c_mutants(name = "thread_mutants", module = ":thread", tests = [":thread_test"])

# a library one level up: the tests of `outer` link `thread` through it, and the mutants name it in `deps`
c_library(name = "outer", srcs = ["outer.c"], headers = ["outer.h"], deps = [":thread"], visibility = ["PUBLIC"])
c_test(name = "outer_test", srcs = ["outer_test.c"], deps = [":outer"])
c_mutants(name = "outer_mutants", module = ":outer", tests = [":outer_test"], deps = [":thread"])

# the same code without the declaration does not link: the flag is what links libpthread
c_library(name = "bare", srcs = ["thread.c"], headers = ["thread.h"])
c_test(name = "bare_test", srcs = ["thread_test.c"], deps = [":bare"])
EOF
cat > thread.h <<'EOF'
#ifndef THREAD_H
#define THREAD_H
int thread_sum(int n, int *out);
#endif
EOF
cat > thread.c <<'EOF'
#include <pthread.h>
#include "thread.h"

struct job {
    int n;
    int sum;
};

static void *job_run(void *arg)
{
    struct job *job = arg;
    int i;

    job->sum = 0;
    for (i = 1; i <= job->n; i++) {
        job->sum += i;
    }
    return arg;
}

int thread_sum(int n, int *out)
{
    pthread_t th;
    struct job job;
    void *ret = 0;

    job.n = n;
    job.sum = 0;
    if (pthread_create(&th, 0, job_run, &job) != 0) {
        return -1;
    }
    if (pthread_join(th, &ret) != 0) {
        return -1;
    }
    *out = job.sum;
    return 0;
}
EOF
cat > thread_test.c <<'EOF'
#include "ctest/ctest.h"
#include "thread.h"

static void t_sum(ctest_t *t)
{
    int out = -1;

    CHECK_EQ_I64(t, thread_sum(4, &out), 0);
    CHECK_EQ_I64(t, out, 10);
    if (out != 10) {
        return;
    }
    CHECK_EQ_I64(t, thread_sum(0, &out), 0);
    CHECK_EQ_I64(t, out, 0);
    CHECK_EQ_I64(t, thread_sum(1, &out), 0);
    CHECK_EQ_I64(t, out, 1);
}

CTEST_SUITE("thread", { "sum", t_sum })
EOF
cat > thread_bin.c <<'EOF'
#include "thread.h"

int main(void)
{
    int out = 0;

    if (thread_sum(3, &out) != 0) {
        return 1;
    }
    return out == 6 ? 0 : 2;
}
EOF
cat > outer.h <<'EOF'
#ifndef OUTER_H
#define OUTER_H
int outer_double_sum(int n);
#endif
EOF
cat > outer.c <<'EOF'
#include "outer.h"
#include "thread.h"

int outer_double_sum(int n)
{
    int out = -1;

    if (thread_sum(n, &out) != 0) {
        return -1;
    }
    return out + out;
}
EOF
cat > outer_test.c <<'EOF'
#include "ctest/ctest.h"
#include "outer.h"

static void t_double(ctest_t *t)
{
    CHECK_EQ_I64(t, outer_double_sum(4), 20);
    CHECK_EQ_I64(t, outer_double_sum(0), 0);
}

CTEST_SUITE("outer", { "double", t_double })
EOF
cd "$root"

begin "release and san: the c_test starts a real pthread and passes (libpthread comes from the declaration)"
for m in release san; do
  must_pass build --target-platforms ${PLAT}$m "$slpkg:thread_test_results" "$slpkg:outer_test_results"
  echo "  $m: thread_test and outer_test (through a dependent library) pass"
done

begin "a c_binary that links the library links in release and san"
for m in release san; do
  must_pass build --target-platforms ${PLAT}$m "$slpkg:thread_bin"
  echo "  $m: thread_bin links"
done

begin "without the declaration the same code does not link (undefined pthread_create)"
if run "$out/sl_bare.log" build "$slpkg:bare_test"; then fail "$CUR: bare_test linked" "$out/sl_bare.log"; fi
grep -q "pthread_create" "$out/sl_bare.log" || fail "$CUR: failed for the wrong reason" "$out/sl_bare.log"
echo "  bare_test: link fails on pthread_create"

begin "c_mutants: the baseline and every mutant binary link and run (release)"
run "$out/sl_mut.log" build "$slpkg:thread_mutants" "$slpkg:outer_mutants" --show-full-output || fail "$CUR: build failed" "$out/sl_mut.log"
for name in thread outer; do
  report="$(awk -v t="$slpkg:${name}_mutants" 'index($1, t) {print $2}' "$out/sl_mut.log" | tail -1)"
  [ -f "$report" ] || fail "$CUR: no report for $name '$report'" "$out/sl_mut.log"
  tool holds '(.baseline_runs | length > 0 and all(.[]; .rc == 0 and .timed_out == false and (.results | text | length) > 0))
    and ([.mutants[].runs[]] | length > 0 and all(.results != null) and any(.rc | number != 0))' "$report" || fail "$CUR: report of $name"
  tool say --arg name "$name" '[.mutants[].runs[]] | "    \($name): baseline passes, \(length) mutant runs, \(map(select(.rc != 0)) | length) killed, every one linked"' "$report"
done

begin "header mutants: a constant of a library's header is recompiled into the module, the library and the test, and run"
hdpkg="//selftest/scratch_mut/hd"
mkdir -p "$scratch/hd"
cat > "$scratch/hd/BUCK" <<'EOF'
load("@gate//rules:c.bzl", "c_library", "c_mutants", "c_test")

c_library(name = "unit", srcs = ["unit.c"], headers = ["unit.h"])
c_library(name = "scale", srcs = ["scale.c"], headers = ["scale.h"], deps = [":unit"])
c_test(name = "scale_test", srcs = ["scale_test.c"], deps = [":scale", ":unit"])
c_mutants(name = "scale_mutants", module = ":scale", tests = [":scale_test"], deps = [":unit"])
EOF
cat > "$scratch/hd/unit.h" <<'EOF'
#ifndef UNIT_H
#define UNIT_H
enum { UNIT_STEP = 3 };
int unit_next(int v);
#endif
EOF
cat > "$scratch/hd/unit.c" <<'EOF'
#include "unit.h"

int unit_next(int v) { return v + UNIT_STEP; }
EOF
cat > "$scratch/hd/scale.h" <<'EOF'
#ifndef SCALE_H
#define SCALE_H
int scale_jump(int v);
#endif
EOF
cat > "$scratch/hd/scale.c" <<'EOF'
#include "scale.h"
#include "unit.h"

int scale_jump(int v) { return unit_next(v) * UNIT_STEP; }
EOF
cat > "$scratch/hd/scale_test.c" <<'EOF'
#include "ctest/ctest.h"
#include "scale.h"
#include "unit.h"

static void t_jump(ctest_t *t)
{
    CHECK_EQ_I64(t, scale_jump(1), (1 + UNIT_STEP) * UNIT_STEP);
    CHECK(t, scale_jump(1) > 10);
}

CTEST_SUITE("scale", { "jump", t_jump })
EOF
run "$out/build_hd.log" build "$hdpkg:scale_mutants" --show-full-output || fail "$CUR: buck2 build failed" "$out/build_hd.log"
p="$(awk -v t="$hdpkg:scale_mutants" 'index($1, t) {print $2}' "$out/build_hd.log" | tail -1)"
[ -f "$p" ] || fail "$CUR: no report for scale"
mkdir -p "$out/only_hd"; cp "$p" "$out/only_hd/scale.json"
tool holds '[.header_constants.constants[] | [.name, .k, ([.objects[].src | split("/") | last] | sort)]] == [["UNIT_STEP", 3, ["scale.c", "scale_test.c", "unit.c"]]]
  and ([.mutants[] | select(.operator == "header-constant") | [.replacement, .compile.status, .header.name, (.runs | length)]] | sort)
    == [["2", "ok", "UNIT_STEP", 1], ["4", "ok", "UNIT_STEP", 1]]' "$out/only_hd/scale.json" \
  || fail "$CUR: bad header mutants of scale: $(tool say '[.header_constants, [.mutants[] | select(.operator == "header-constant")]]' "$out/only_hd/scale.json")"
printf '[module."%s:scale_mutants"]\n' "$hdpkg" > "$out/policy.toml"
gate "$out/only_hd"
[ "$GATE_CODE" = 1 ] || fail "$CUR: expected exit 1, got $GATE_CODE" "$out/gate.log"
got="$(json '[.findings[] | select(need("rule") == "survived-mutant") | .function + "|" + .operator + "|" + .replacement] | sort | join(" ")')"
[ "$got" = "scale_jump|header-constant|4" ] || fail "$CUR: survivors: $got" "$out/gate.log"
echo "    UNIT_STEP 3 -> 4 survives only because unit.c, scale.c and scale_test.c all see 4; 3 -> 2 is killed; $(verdicts)"
printf '[module."%s:pinned_mutants"]\n' "$pkg" > "$out/policy.toml"

echo "elapsed ${SECONDS}s"
echo "selftest/mutate.sh: all checks passed in $SECONDS s"
