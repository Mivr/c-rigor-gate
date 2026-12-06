#!/usr/bin/env bash
# Self-test of the hermetic C toolchain. Runs every acceptance check, stops at the first
# failure and names it. Needs only bash, jq and tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
PLAT=toolchains//:linux_
scratch="selftest/scratch"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "selftest/scratch_x11" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
# run <logfile> <args...>: runs buck2, stores ANSI-stripped combined output, returns buck2's status
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
must_pass() { local log="$out/$step.log"; run "$log" "$@" || fail "$CUR: buck2 $* failed" "$log"; }
must_fail_with() { # <regex> <args...>
  local re="$1"; shift; local log="$out/$step.log"
  if run "$log" "$@"; then fail "$CUR: buck2 $* unexpectedly succeeded" "$log"; fi
  grep -Eq "$re" "$log" || fail "$CUR: failed, but not for the right reason (wanted /$re/)" "$log"
}

begin "every package loads, and every label that it, a rule or a toolchain names exists"
packages="$(git ls-files '*BUCK' ':!canaries' ':!selftest' ':!toolchains' ':!native/tests/oracle/judges' | sed 's#^#//#; s#/\?BUCK$#:#')"
[ "$(wc -l <<< "$packages")" -gt 15 ] || fail "$CUR: these are not all packages: $packages"
for platform in linux_release linux_san linux_cov linux_fuzz linux_msan linux_tsan android_release; do
  must_pass cquery --target-platforms "toolchains//:$platform" "deps(set($(tr '\n' ' ' <<< "$packages")toolchains//:))"
done
git ls-files '*.bzl' toolchains/BUCK ':!selftest' ':!canaries' | xargs -d '\n' sed 's/#.*//' \
  | grep -oE '(toolchains//|gate//[a-z_/]*|prelude//(cpu|os)/constraints):[A-Za-z0-9_.+-]+' | grep -v '\.bzl$' | sort -u > "$out/labels"
[ "$(wc -l < "$out/labels")" -gt 40 ] || fail "$CUR: these are not all labels" "$out/labels"
mapfile -t labels < "$out/labels"
must_pass targets "${labels[@]}"

begin "hello builds on RE (release)"
must_pass build //examples/hello:hello

begin "hello tests pass: release"
must_pass test //examples/hello/...
begin "hello tests pass: san"
must_pass test --target-platforms ${PLAT}san //examples/hello/...
begin "hello tests pass: cov"
must_pass test --target-platforms ${PLAT}cov //examples/hello/...

begin "coverage report from the fetched llvm-cov / llvm-profdata (line, branch, MC/DC)"
log="$out/$step.log"
run "$log" build --target-platforms ${PLAT}cov //examples/hello:hello_test_coverage --show-output || fail "$CUR" "$log"
rep="$(awk '/hello_test_coverage/ && /buck-out/ {print $2}' "$log" | tail -1)"
[ -f "$rep" ] || fail "$CUR: no report file" "$log"
grep -q "MC/DC" "$rep" && grep -q "Branches" "$rep" && grep -Eq "^(examples/hello/)?hello\.c +[0-9]+ +0 +100\.00%" "$rep" || fail "$CUR: report lacks expected content: $(cat "$rep")"
grep -q "MC/DC" "$(dirname "$rep")/detail.txt" || true

begin "sealed flags: bad/warn fails to build for -Werror (unused variable)"
must_fail_with "unused variable.*-Werror|-Werror.*unused variable" build //examples/bad/warn:warn

begin "sealed flags: warn also fails in every mode"
for m in release san cov fuzz; do
  must_fail_with "unused variable" build --target-platforms ${PLAT}$m //examples/bad/warn:warn
done

begin "san: bad/ubsan fails with an UndefinedBehaviorSanitizer report"
must_fail_with "runtime error: signed integer overflow" test --target-platforms ${PLAT}san //examples/bad/ubsan:ubsan
begin "san: bad/asan fails with heap-buffer-overflow"
must_fail_with "AddressSanitizer: heap-buffer-overflow" test --target-platforms ${PLAT}san //examples/bad/asan:asan
begin "san: bad/leak fails with LeakSanitizer"
must_fail_with "LeakSanitizer: detected memory leaks" test --target-platforms ${PLAT}san //examples/bad/leak:leak
begin "san: bad/flex fails with an index past a one-element array at the end of a struct (-fstrict-flex-arrays=3, #438)"
must_fail_with "runtime error: index 2 out of bounds for type .(const )?uint8_t\\[1\\]." test --target-platforms ${PLAT}san //examples/bad/flex:flex
begin "fuzz: bad/flexfuzz finds its read past a one-element array at the end of a struct (-fstrict-flex-arrays=3, #438)"
must_fail_with "runtime error: index [1-3] out of bounds for type .uint8_t\\[1\\]." test --target-platforms ${PLAT}fuzz //examples/bad/flexfuzz:flexfuzz

begin "fuzz: fuzzme finds its planted crash with -seed=1 -runs=200000 (3 times, same crash)"
sums=""
for i in 1 2 3; do
  log="$out/fuzz$i.log"
  if run "$log" test --target-platforms ${PLAT}fuzz //examples/bad/fuzzme:fuzzme; then fail "$CUR: fuzzme did not fail" "$log"; fi
  grep -q "fuzz: -seed=1 -runs=200000 verdict: fail" "$log" || fail "$CUR: seed/runs not reported" "$log"
  grep -q "AddressSanitizer: heap-buffer-overflow" "$log" || fail "$CUR: wrong crash kind" "$log"
  grep -q "reproducer: crash-" "$log" || fail "$CUR: no crash artifact named in the report" "$log"
  grep -Eq "in LLVMFuzzerTestOneInput examples/bad/fuzzme/fuzzme\.c:[0-9]+" "$log" || fail "$CUR: crash not symbolized" "$log"
  sums="$sums $(grep -o 'crash-[0-9a-f]*' "$log" | head -1)"
done
[ "$(echo $sums | tr ' ' '\n' | sort -u | wc -l)" = 1 ] || fail "$CUR: crash input differs between runs:$sums"

begin "sealed flags: macros reject every flag argument"
mkdir -p "$scratch"
for macro in c_library c_binary c_test c_fuzz; do
  for kw in compiler_flags preprocessor_flags linker_flags copts cflags exported_linker_flags exported_preprocessor_flags; do
    cat > "$scratch/BUCK" <<BUCK
load("@gate//rules:c.bzl", "$macro")
$macro(name = "x", srcs = ["x.c"], $kw = ["-Wno-error"])
BUCK
    log="$out/neg.log"
    if run "$log" build //selftest/scratch:x; then fail "$CUR: $macro accepted $kw" "$log"; fi
    grep -Eq "$kw" "$log" && grep -Eq "[Ee]xtra named|unexpected|no parameter" "$log" || fail "$CUR: $macro/$kw rejected for the wrong reason" "$log"
  done
done
rm -rf "$scratch"

begin "sealed flags: srcs/headers cannot carry per-file flags (tuple src, non-.c src, dict or non-.h headers)"
mkdir -p "$scratch"
reject() { # <regex> <macro-call-args>
  local re="$1" macro="$2" args="$3" log="$out/rej.log"
  printf 'load("@gate//rules:c.bzl", "%s")\n%s(name = "x", %s)\n' "$macro" "$macro" "$args" > "$scratch/BUCK"
  if run "$log" build //selftest/scratch:x; then fail "$CUR: $macro($args) was accepted" "$log"; fi
  grep -Eq "$re" "$log" || fail "$CUR: $macro($args) rejected for the wrong reason (wanted /$re/)" "$log"
}
for macro in c_library c_binary c_test c_fuzz; do
  reject "entries must be plain strings, got tuple" "$macro" 'srcs = [("a.c", ["-Wno-error"])]'
  reject "entries must be plain strings, got list" "$macro" 'srcs = [["a.c", "-Wno-error"]]'
  reject "must be plain file names ending in .c" "$macro" 'srcs = ["a.cpp"]'
  reject "must be plain file names ending in .c" "$macro" 'srcs = ["//other:gen"]'
  reject "must be a list of plain file names, got dict" "$macro" 'srcs = {"a.c": ["-Wno-error"]}'
done
reject "must be a list of plain file names, got dict" c_library 'srcs = ["a.c"], headers = {"a.h": "a.h"}'
reject "entries must be plain strings, got tuple" c_library 'srcs = ["a.c"], headers = [("a.h", ["-Wno-error"])]'
reject "must be plain file names ending in .h" c_library 'srcs = ["a.c"], headers = ["a.hpp"]'
rm -rf "$scratch"

begin "X11 from the pinned sysroot (T117): system_libs = [\"X11\"] links libX11 and a test calls XOpenDisplay(\":99999\") in release and san"
xs="selftest/scratch_x11"
mkdir -p "$xs/ok" "$xs/bare"
cp selftest/x11_product/xlink.h selftest/x11_product/xlink.c selftest/x11_product/xlink_test.c "$xs/ok/"
cp selftest/x11_product/xlink.h selftest/x11_product/xlink.c selftest/x11_product/xlink_test.c "$xs/bare/"
sed -i 's|scratch_x11/ok|scratch_x11/bare|' "$xs/bare/xlink_test.c"
cat > "$xs/ok/BUCK" <<'BUCK'
load("@gate//rules:c.bzl", "c_library", "c_test")
c_library(name = "xlink", srcs = ["xlink.c"], headers = ["xlink.h"], system_libs = ["X11"])
c_test(name = "xlink_test", srcs = ["xlink_test.c"], deps = [":xlink"])
BUCK
cat > "$xs/bare/BUCK" <<'BUCK'
load("@gate//rules:c.bzl", "c_library", "c_test")
c_library(name = "xlink", srcs = ["xlink.c"], headers = ["xlink.h"])
c_test(name = "xlink_test", srcs = ["xlink_test.c"], deps = [":xlink"])
BUCK
for m in release san; do
  must_pass build --target-platforms ${PLAT}$m //selftest/scratch_x11/ok:xlink_test_results --show-output
  res="$(awk '/xlink_test_results/ && /buck-out/ {print $2}' "$out/$step.log" | tail -1)"
  [ -f "$res" ] || fail "$CUR: no results file ($m)" "$out/$step.log"
  bash selftest/tool.sh passed "$res" x11/keysym x11/no_display || fail "$CUR: results are not two passing tests ($m)"
  echo "  $m: x11/no_display and x11/keysym pass"
done

begin "X11 is opt-in: the same code without system_libs does not link (undefined XOpenDisplay), in release and san"
for m in release san; do
  must_fail_with "undefined symbol: XOpenDisplay" build --target-platforms ${PLAT}$m //selftest/scratch_x11/bare:xlink_test
  echo "  $m: bare link fails on XOpenDisplay"
done
rm -rf "$xs"

begin "NDK and SDK trees (T-G1, T-G3): the pinned trees verify against their manifests uncached; a tree that differs in one byte makes the grader's verifier fail (ndk, build-tools, jdk each)"
# plant GATE TREE MEMBER: in this checkout the verifier expects another sha256 for the first file of TREE that ends in MEMBER, as if the action
# cache had answered with a changed tree. (A changed TREE.manifest itself already fails the unpacking.) Prints the file's path.
plant() {
  local dir="$1/toolchains" path
  path="$(sed -n "s|^[0-9a-f]\{64\}  \(.*$3\)\$|\1|p" "$dir/$2.manifest" | sed -n 1p)"
  [ -n "$path" ] && mkdir "$dir/planted" || return 1
  awk -v path="$path" '/^[0-9a-f]{64}  / && substr($0, 67) == path { $0 = (/^0/ ? "1" : "0") substr($0, 2) } { print }' "$dir/$2.manifest" > "$dir/planted/$2.manifest"
  sed -i "s|manifest = t + \".manifest\"|manifest = (\"planted/\" if t == \"$2\" else \"\") + t + \".manifest\"|" "$dir/BUCK"
  git -C "$1" add toolchains && git -C "$1" -c user.name=selftest -c user.email=selftest@invalid commit -q -m "selftest: another $2 tree" && echo "$path"
}
trees=(llvm sysroot ndk android_build_tools android_platform jdk)
copy_gate() { # copy_gate <dir>: the gate's commit in a checkout of its own, whose daemon has compared nothing yet
  { git init -q -b copy "$1" && git -C "$1" fetch -q --no-tags "$root" HEAD && git -C "$1" reset -q --hard FETCH_HEAD; } || fail "$CUR: copy of the gate commit"
}
drop_copy() { (cd "$1" && bash tools/buck2 kill > /dev/null 2>&1); rm -rf "${1:?}"; }
verify() { # verify <checkout> <log>: as a grade does it. The trees may come from the cache, what compares them with their manifests may not
  local refs=("${trees[@]/%/_ref}") checks=("${trees[@]/%/_verified}")
  (cd "$1" && bash tools/buck2 build --target-platforms ${PLAT}release --materializations none "${refs[@]/#/toolchains//:}") > "$2" 2>&1 || fail "$CUR: cannot fetch the trees" "$2"
  (cd "$1" && bash tools/buck2 build --target-platforms ${PLAT}release --materializations none --no-remote-cache "${checks[@]/#/toolchains//:}") 2>&1 | strip_ansi > "$2"
  [ "${PIPESTATUS[0]}" = 0 ] || return 1
  (cd "$1" && bash tools/buck2 log what-ran) 2>&1 | strip_ansi > "$out/ran"
  local tree
  for tree in "${trees[@]}"; do
    awk -F '\t' -v what="(verify_tree ${tree}_verified)" 'index($2, what) { ran++; on_re += $3 ~ /^re\(/ } END { exit !(ran == 1 && on_re == 1) }' "$out/ran" ||
      fail "$CUR: no worker compared the tree $tree with its manifest" "$out/ran"
  done
}
must_pass build --no-remote-cache toolchains//:ndk_verified toolchains//:android_build_tools_verified toolchains//:android_platform_verified toolchains//:jdk_verified
for entry in "ndk|/bin/clang-21" "android_build_tools|/aapt2" "jdk|/bin/java"; do
tree="${entry%%|*}"; member="${entry#*|}"
flip="$out/flip-$tree"
copy_gate "$flip"
flipped="$(plant "$flip" "$tree" "$member")" || fail "$CUR: plant"
verify "$flip" "$out/flip-$tree.log" && fail "$CUR: a changed $tree tree was accepted" "$out/flip-$tree.log"
grep -q "(verify_tree ${tree}_verified)" "$out/flip-$tree.log" && grep -Fq "the tree is not the one of toolchains/planted/$tree.manifest:" "$out/flip-$tree.log" && grep -Fxq "changed: $flipped" "$out/flip-$tree.log" \
  && [ "$(grep -o '(verify_tree [a-z_]*)' "$out/flip-$tree.log" | sort -u | wc -l)" = 1 ] || fail "$CUR: the changed $tree tree was not refused as expected" "$out/flip-$tree.log"
echo "FAILS as wanted: toolchains/$tree.manifest, changed: $flipped"
drop_copy "$flip"
done
copy_gate "$out/clean"
verify "$out/clean" "$out/verified.log" || fail "$CUR: the committed manifests do not verify" "$out/verified.log"
echo "the committed manifests (${trees[*]}) verify"
drop_copy "$out/clean"

begin "a tree that is not the one of its manifest fails the action that unpacks it"
us="$root/selftest/scratch_unpack"; mkdir -p "$us"
cp toolchains/unpack.sh toolchains/tree_manifest.sh "$us/" && cp toolchains/android_platform.manifest "$us/same.manifest"
sed 's|^[0-9a-f]\{64\}\(  android-35/source.properties\)$|0000000000000000000000000000000000000000000000000000000000000000\1|' "$us/same.manifest" > "$us/other.manifest"
cat > "$us/BUCK" <<'BUCK'
load("@toolchains//:fetch.bzl", "fetched_zip_tree")
[
    fetched_zip_tree(
        name = name,
        url = "https://dl.google.com/android/repository/platform-35_r02.zip",
        sha256 = "0988cacad01b38a18a47bac14a0695f246bc76c1b06c0eeb8eb0dc825ab0c8e0",
        size_bytes = 64273788,
        manifest = manifest,
        members = members,
        tree_manifest = "tree_manifest.sh",
        unpack = "unpack.sh",
    )
    for name, manifest, members in [
        ("same", "same.manifest", ["android-35/android.jar", "android-35/source.properties"]),
        ("other", "other.manifest", ["android-35/android.jar", "android-35/source.properties"]),
        ("fewer", "same.manifest", ["android-35/source.properties"]),
        ("more", "same.manifest", ["android-35/android.jar", "android-35/source.properties", "android-35/build.prop"]),
        ("none", "same.manifest", ["android-35/android.jar", "android-35/source.properties", "android-35/gone"]),
    ]
]
BUCK
must_pass build //selftest/scratch_unpack:same
must_fail_with "^changed: android-35/source.properties$" build //selftest/scratch_unpack:other
must_fail_with "^missing: android-35/android.jar$" build //selftest/scratch_unpack:fewer
must_fail_with "^extra: android-35/build.prop$" build //selftest/scratch_unpack:more
must_fail_with "filename not matched: +android-35/gone" build //selftest/scratch_unpack:none
echo "  another byte, a missing file, an extra file and a member that is not there: each refused"
rm -rf "$us"

begin "hardened release profile (T139): automatic variables start zeroed; an array overrun is NOT trapped"
mkdir -p "$scratch"
cat > "$scratch/BUCK" <<'BUCK'
load("@gate//rules:c.bzl", "c_test")
c_test(name = "hx", srcs = ["hx.c"])
BUCK
cat > "$scratch/hx.c" <<'C'
#include <stddef.h>
#include <string.h>
#include "ctest/ctest.h"

static volatile size_t g_idx = 4;
struct box { int a[4]; int b; };

/* An index that is one past a fixed array inside a struct: written through, it lands in the neighbour. */
__attribute__((noinline)) static void t_overrun(ctest_t *t) {
    struct box s;
    s.b = 0;
    memset(s.a, 0, sizeof s.a);
    s.a[g_idx] = 7;
    CHECK_EQ_I64(t, s.b, 0);
}

__attribute__((noinline)) static void dirty(void) {
    unsigned char junk[256];
    size_t i;
    for (i = 0; i < sizeof junk; i++) { junk[i] = 0xA5; }
    __asm__ volatile("" : : "r"(junk) : "memory");
}
__attribute__((noinline)) static void leave(unsigned char *p) { __asm__ volatile("" : : "r"(p) : "memory"); }
__attribute__((noinline)) static long sum_uninit(void) {
    unsigned char buf[256];
    long s = 0;
    size_t i;
    leave(buf);
    for (i = 0; i < sizeof buf; i++) { s += buf[i]; }
    return s;
}
/* Reads an automatic array nobody wrote, right after a call left 0xA5 on that part of the stack. */
static void t_uninit(ctest_t *t) { dirty(); CHECK_EQ_I64(t, sum_uninit(), 0); }

CTEST_SUITE("hx", { "overrun", t_overrun }, { "uninit", t_uninit })
C
log="$out/$step.log"
run "$log" build //selftest/scratch:hx_results --show-output || fail "$CUR: build failed" "$log"
res="$(awk '/hx_results/ && /buck-out/ {print $2}' "$log" | tail -1)"
[ -f "$res" ] || fail "$CUR: no results file" "$log"
# -ftrivial-auto-var-init=zero makes `uninit` pass. Not covered: -fsanitize=bounds is not in the release profile (docs/toolchain.md), so the write of
# `overrun` lands in the neighbour
bash selftest/tool.sh tests 'keys == ["hx/overrun", "hx/uninit"] and .["hx/uninit"].status == "pass"
  and (.["hx/overrun"] | .status == "fail" and (.reason | contains("s.b") and (contains("signal") | not)))' "$res" || fail "$CUR: results are not the expected two" "$res"
rm -rf "$scratch"

begin "remote: compile, link and test all execute on RE (fresh, uncached sources)"
mkdir -p "$scratch"
nonce="$(date +%s%N)-$$"
cat > "$scratch/BUCK" <<'BUCK'
load("@gate//rules:c.bzl", "c_library", "c_test")
c_library(name = "l", srcs = ["l.c"], headers = ["l.h"])
c_test(name = "t", srcs = ["t.c"], deps = [":l"])
BUCK
printf 'int scratch_one(void);\n' > "$scratch/l.h"
# The nonce lands in the object file, so compile, archive and link cannot be cache hits.
printf '#include "l.h"\nconst char scratch_nonce[] = "%s";\nint scratch_one(void) { return 1; }\n' "$nonce" > "$scratch/l.c"
printf '#include "l.h"\nconst char scratch_nonce_t[] = "%s";\nint main(void) { return scratch_one() == 1 ? 0 : 1; }\n' "$nonce" > "$scratch/t.c"
must_pass test //selftest/scratch:t
"${B[@]}" log what-ran 2>/dev/null | strip_ansi > "$out/whatran.txt"
for want in "(c_compile l.c)" "(c_compile t.c)" "(archive " "(cxx_link_executable)"; do
  grep -qF "$want" "$out/whatran.txt" || fail "$CUR: no $want action in what-ran" "$out/whatran.txt"
done
grep -q '^test.run' "$out/whatran.txt" || fail "$CUR: no test.run in what-ran" "$out/whatran.txt"
# Fresh-nonce actions (the scratch targets and their test run) must have executed on RE. Dependency actions (the
# fetched toolchain, the sysroot, ctest) are not nonce-stamped, so a cache hit on them is legitimate and depends on
# farm and daemon history; they may be `cache` or `re`. Nothing may be `local`.
if grep -v '^Showing' "$out/whatran.txt" | awk -F'\t' '
    NF >= 3 && ($1 == "test.run" || $2 ~ /^root\/\/selftest\/scratch:/) && $3 !~ /^re\(/ { bad = 1 }
    END { exit !bad }'; then
  fail "$CUR: a fresh-nonce action did not run on RE" "$out/whatran.txt"
fi
if grep -v '^Showing' "$out/whatran.txt" | awk -F'\t' 'NF >= 3 && $3 !~ /^(re\(|cache)/ { bad = 1 } END { exit !bad }'; then
  fail "$CUR: an action ran locally or on an unknown executor" "$out/whatran.txt"
fi
grep -q "local: 0)" "$out/$step.log" || fail "$CUR: local executions reported" "$out/$step.log"
rm -rf "$scratch"

begin "hermetic: no action command references host paths or the host clang"
seen=0
for plat in release san cov fuzz; do
  query="deps(//examples/hello:hello_test)"
  [ "$plat" != fuzz ] || query="deps(//examples/bad/fuzzme:fuzzme)"
  "${B[@]}" aquery --target-platforms "${PLAT}$plat" "$query" --output-attribute=cmd > "$out/aquery.json" 2> "$out/aquery.log" || fail "$CUR: aquery failed" "$out/aquery.log"
  bash selftest/tool.sh holds '[to_entries[] | select(.value | objects // error("not an action") | .cmd | . != null and . != "") | .key as $action | .value.cmd | text
      | {action: $action, token: (splits("[\\s,\\[\\]]+") | select((startswith("/") and . != "/bin/sh")
          or (test("(^|/)(gcc|cc|c\\+\\+|ld|clang|clang\\+\\+|clang-\\d+)$") and (startswith("buck-out/") | not))))},
        (select(test("(^|[\\s=:\\x27\"])/(usr/include|usr/lib|usr/local|usr/bin|lib|lib64|opt)(/|\\b)")) | {action: $action, path: .[:400]}),
        (select(contains("clang") and (contains("buck-out/v2/art/toolchains/") | not)) | {action: $action, clang: "not from the fetched archive"})] == []' "$out/aquery.json" ||
    fail "$CUR: $plat"
  seen=$((seen + $(jq '[.[].cmd | select(. != null and . != "")] | length' "$out/aquery.json")))
done
[ "$seen" -gt 0 ] || fail "$CUR: no command"
echo "checked $seen action commands"

begin "every compile and link action of native/ gets exactly the flags of native/tools/cc_build.sh, release and san (#561); a per-file flag is red, whatever its shape, and so is a toolchain path with .."
# flag_actions PLATFORM SCOPE TARGET...: the C actions of TARGET... (and their deps) on PLATFORM, compared by selftest/cc_build_flags.jq
flag_actions() {
  local platform="$1" scope="$2" mode="${1#linux_}"; shift 2
  "${B[@]}" aquery --target-platforms "toolchains//:$platform" "deps(set($*))" --output-all-attributes > "$out/flags.json" 2> "$out/flags.log" ||
    fail "$CUR: aquery failed" "$out/flags.log"
  jq --arg scope "$scope" --argjson compile "$(sh native/tools/cc_build.sh flags "$mode" | jq -R 'split(" ")')" \
    --argjson link "$(sh native/tools/cc_build.sh link "$mode" | jq -R 'split(" ")')" -f selftest/cc_build_flags.jq "$out/flags.json" > "$out/flags.result" ||
    fail "$CUR: the actions could not be compared" "$out/flags.result"
}
packages="$(git ls-files 'native/*BUCK' ':!native/tests/oracle' | sed 's#^#//#; s#/BUCK$#:#' | tr '\n' ' ')"
for platform in linux_release linux_san; do
  must_pass cquery --target-platforms "toolchains//:$platform" "kind('cxx_(library|binary)', set($packages))"
  mapfile -t targets < <(grep -o '^root//native/[^ ]*' "$out/$step.log" | sed 's/^root//' | sort -u)
  [ "${#targets[@]}" -gt 20 ] || fail "$CUR: these are not all the C targets of native/" "$out/$step.log"
  flag_actions "$platform" 'root//native/' "${targets[@]}"
  jq -e '.compiles > 400 and .links > 15 and .wrong == []' "$out/flags.result" > /dev/null || fail "$CUR: $platform" "$out/flags.result"
  jq -r '"\(.compiles) compiles and \(.links) links"' "$out/flags.result"
done
mkdir -p "$scratch"
# Per-file flags, two of them in the shape of the toolchain's own arguments (lane 2): each must be the one difference of its file.
cat > "$scratch/BUCK" <<'BUCK'
load("//native:c.bzl", "rigor_c_library")
rigor_c_library(name = "x", srcs = ["a.c", ("b.c", ["-w"]), ("c.c", ["-isystem", "buck-out/v2/art/toolchains/x"]), ("d.c", ["-nostdinc"])])
BUCK
for name in a b c d; do printf 'int scratch_%s(void);\nint scratch_%s(void) { return 1; }\n' "$name" "$name" > "$scratch/$name.c"; done
flag_actions linux_release 'root//selftest/scratch:' //selftest/scratch:x
sh native/tools/cc_build.sh flags release | jq -R 'split(" ")' > "$out/compile.json"
jq -e --slurpfile compile "$out/compile.json" '.compiles == 4 and ([.wrong[] | {file, left}] | sort_by(.file)) == [
    {file: "selftest/scratch/b.c", left: ($compile[0] + ["-w"])},
    {file: "selftest/scratch/c.c", left: ($compile[0] + ["-isystem", "buck-out/v2/art/toolchains/x"])},
    {file: "selftest/scratch/d.c", left: ($compile[0] + ["-nostdinc"])}]' "$out/flags.result" > /dev/null ||
  fail "$CUR: the per-file flags of b.c, c.c and d.c are not the three differences" "$out/flags.result"
# The toolchain's own arguments are left out only where the wrapper puts them, and only with their own paths: one `..` makes a.c wrong.
jq '(.[] | select(.category == "c_compile" and (.cmd | endswith("selftest/scratch/a.c]"))) | .cmd) |= sub("/usr/include, -o, "; "/usr/include/../../../../native/src, -o, ")' \
  "$out/flags.json" > "$out/flags_dots.json"
jq --arg scope 'root//selftest/scratch:' --argjson compile "$(cat "$out/compile.json")" --argjson link '[]' -f selftest/cc_build_flags.jq "$out/flags_dots.json" > "$out/flags_dots.result" ||
  fail "$CUR: the actions with a .. could not be compared" "$out/flags_dots.result"
jq -e '[.wrong[] | select(.left == null) | .file] == ["selftest/scratch/a.c"]' "$out/flags_dots.result" > /dev/null ||
  fail "$CUR: a .. in a path of the toolchain's -isystem is not wrong" "$out/flags_dots.result"
rm -rf "$scratch"

begin "warm: a second build executes 0 actions"
must_pass build //examples/hello:hello
must_pass build //examples/hello:hello
n="$("${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -vc '^Showing\|^$')"
[ "$n" = 0 ] || fail "$CUR: $n actions executed on the second build"

begin "wasm32 (P008): examples/wasm builds tally_wasm.wasm exporting exactly tally_char (both forms), its native test passes"
wasm_out() { awk '/tally_wasm/ && /buck-out/ {print $2}' "$1" | tail -1; }
must_pass test //examples/wasm:tally_test
log="$out/$step.default.log"
run "$log" build //examples/wasm:tally_wasm --show-output || fail "$CUR: build failed" "$log"
w1="$(wasm_out "$log")"
[ -f "$w1" ] && [ "${w1##*/}" = tally_wasm.wasm ] || fail "$CUR: no tally_wasm.wasm" "$log"
# The bytes of the export section: two exports, memory 0 as "memory" and a function as "tally_char". Its index is the last byte.
run "$out/exports.log" run toolchains//:llvm-objcopy -- --dump-section=EXPORT="$out/exports" "$root/$w1" /dev/null || fail "$CUR: llvm-objcopy" "$out/exports.log"
printf '\2\6memory\2\0\12tally_char\0' > "$out/expected"
head -c -1 "$out/exports" | cmp - "$out/expected" || fail "$CUR: the exports are not exactly the memory and tally_char"
log="$out/$step.flag.log"
run "$log" build --target-platforms toolchains//:wasm32_release //examples/wasm:tally_wasm --show-output || fail "$CUR: build failed" "$log"
w2="$(wasm_out "$log")"
cmp -s "$w1" "$w2" || fail "$CUR: --target-platforms toolchains//:wasm32_release built a different module" "$log"
"${B[@]}" aquery 'deps(//examples/wasm:tally_wasm)' --output-attribute=cmd 2>/dev/null > "$out/wasm_aquery.json" \
  || fail "$CUR: aquery failed"
# The gate's own compile of fsl.c carries every flag inline (the prelude's compiles of tally.c use an argsfile).
compile="--target=wasm32-unknown-unknown -nostdinc -ffreestanding -nostdlib -std=c17 -O2 -Werror -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
  -Wshadow -Wcast-qual -Wcast-align -Wcast-function-type -Wvla -Wexpansion-to-defined -Wframe-larger-than=512 -Wformat=2 -Wnull-dereference -Wimplicit-fallthrough"
link="--no-entry --export=tally_char -z stack-size=65536 --initial-memory=2097152 --max-memory=2097152 --strip-debug"
bash selftest/tool.sh holds --arg compile "$compile" --arg link "$link" '[.[] | objects // error("not an action") | [.cmd // "" | splits("[\\s,\\[\\]\"\\x27]+")]] as $commands
  | [$commands[] | select(any(endswith("fsl.c")) and index("-c"))] as $compiles | [$commands[] | select(index("-flavor") and index("wasm"))] as $links
  | ($compiles | length) == 1 and ($links | length) == 1
    and ([$compile | splits("\\s+")] - $compiles[0]) == [] and ([$link | splits("\\s+")] - $links[0]) == []
    and ([$compiles[0][] | select(contains("sysroot") or test("^(-fsanitize|-fprofile|-fcoverage-mapping|-g)"))] == [])
    and ([$links[0][] | select(startswith("--export"))] | length) == 1' "$out/wasm_aquery.json" || fail "$CUR" "$out/wasm_aquery.json"
echo "wasm32 compile and link commands as documented"

begin "wasm32: libc headers other than <string.h> do not exist, an undefined symbol and a missing export fail the link; memchr links"
mkdir -p "$scratch"
for hdr in stdio.h stdlib.h errno.h unistd.h; do
  printf '#include <%s>\nint w(void) { return 1; }\n' "$hdr" > "$scratch/w.c"
  printf 'load("@gate//rules:c.bzl", "c_library", "c_wasm")\nc_library(name = "w", srcs = ["w.c"])\nc_wasm(name = "m", deps = [":w"], exports = ["w"])\n' > "$scratch/BUCK"
  must_fail_with "'$hdr' file not found" build //selftest/scratch:m
done
printf 'unsigned long malloc_size(void);\nint w(void) { return (int)malloc_size(); }\n' > "$scratch/w.c"
must_fail_with "undefined symbol: malloc_size" build //selftest/scratch:m
printf '#include <stddef.h>\n#include <string.h>\nint w(void) { static const char text[] = "abc"; return memchr(text, 99, sizeof text) != NULL; }\n' > "$scratch/w.c"
must_pass build //selftest/scratch:m
printf 'int w(void) { return 1; }\n' > "$scratch/w.c"
printf 'load("@gate//rules:c.bzl", "c_library", "c_wasm")\nc_library(name = "w", srcs = ["w.c"])\nc_wasm(name = "m", deps = [":w"], exports = ["w", "nope"])\n' > "$scratch/BUCK"
must_fail_with "symbol exported via --export not found: nope" build //selftest/scratch:m
printf 'load("@gate//rules:c.bzl", "c_library", "c_wasm")\nc_library(name = "w", srcs = ["w.c"], system_libs = ["pthread"])\nc_wasm(name = "m", deps = [":w"], exports = ["w"])\n' > "$scratch/BUCK"
must_fail_with "a wasm32 module links none" build //selftest/scratch:m
rm -rf "$scratch"

echo "elapsed ${SECONDS}s"
echo "ALL CHECKS PASSED ($step)"
