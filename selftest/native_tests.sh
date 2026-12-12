#!/usr/bin/env bash
# Self-test of the gate's own C programs on the tree that validate.sh checks (the merge result): native/tools/test.sh in full, on a release
# build that native/tools/cc_build.sh makes with the pinned clang and sysroot of toolchains/BUCK (the compile and link commands of
# toolchains//:cc and toolchains//:ld, from tools/buck2). It works in a worktree of its own at REVISION, so its Buck2 daemon and its
# `buck2 log what-ran` are not the root lane's, and it can run beside every other lane. Each part of test.sh must also have run at least as
# much as the floors below say, so a part that finds nothing to test is red.
# The build has no trace shims (CC_BUILD_TRACE=0): they do not build against the pinned glibc 2.31 sysroot yet (#738). So trace_test,
# grade_looks and judge_looks run on the hosted native jobs only, at the head; test.sh says it did not run them, and the floors want that.
#   selftest/native_tests.sh [--jobs N] [REVISION]    N compiles and tests at once (default 4); REVISION defaults to HEAD
# Needs bash, git, prove (with File::Find, which native/tests/changed uses) and tools/buck2.
{ # read whole before it runs: validate.sh may run it while its file changes
set -uo pipefail
export LC_ALL=C
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 1
jobs=4
[ "${1:-}" = --jobs ] && { jobs="${2:?--jobs wants a number}"; shift 2; }
revision="${1:-HEAD}"
[ $# -le 1 ] && [[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "usage: selftest/native_tests.sh [--jobs N] [REVISION]" >&2; exit 2; }
for tool in git prove; do command -v "$tool" > /dev/null || { echo "FAIL: native_tests needs $tool" >&2; exit 1; }; done
scratch="$(mktemp -d)"
tree="$scratch/tree" home="$root"
leave() { # the worktree and its Buck2 daemon go, however this script ends
  [ -d "$tree" ] && (cd "$tree" && tools/buck2 kill) > /dev/null 2>&1
  git -C "$home" worktree remove --force "$tree" > /dev/null 2>&1
  rm -rf "$scratch"
  git -C "$home" worktree prune
}
trap leave EXIT
git worktree add -q --detach "$tree" "$revision" > "$scratch/setup" 2>&1 || { echo "FAIL: no worktree at $revision" >&2; cat "$scratch/setup" >&2; exit 1; }
cd "$tree" || exit 1
step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 80 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }

begin "the pinned clang, lld, llvm-ar and sysroot (toolchains//:cc, toolchains//:ld), and the libraries lld needs from toolchains//:libxml2 and :icu"
tools/buck2 build toolchains//:libxml2 toolchains//:icu --show-full-output > "$scratch/libs" 2> "$scratch/toolchain.log" &&
  tools/buck2 run --emit-shell toolchains//:cc > "$scratch/cc" 2>> "$scratch/toolchain.log" &&
  tools/buck2 run --emit-shell toolchains//:ld > "$scratch/ld" 2>> "$scratch/toolchain.log" || fail "$CUR" "$scratch/toolchain.log"
libs="$(awk '$1 ~ /:(libxml2|icu)$/ { printf "%s%s/usr/lib/x86_64-linux-gnu", sep, $2; sep = ":" }' "$scratch/libs")"
compile="$(cat "$scratch/cc")" link="$(cat "$scratch/ld")"
lld="$(grep -o -E "'--ld-path=[^']+'" "$scratch/ld" | sed -E "s/^'--ld-path=//; s/'$//")"
case "$compile" in */bin/clang-[0-9]*) ;; *) fail "$CUR: not the pinned clang: $compile" ;; esac
[ -x "$lld" ] || fail "$CUR: no pinned ld.lld in: $link"
archiver="$(dirname "$lld")/llvm-ar"
[ -x "$archiver" ] || fail "$CUR: no llvm-ar beside the pinned ld.lld: $archiver"
LD_TRACE_LOADED_OBJECTS=1 LD_LIBRARY_PATH="$libs" "$lld" > "$scratch/resolved" 2>&1
for library in libxml2.so.2 libicuuc.so.67 libicudata.so.67; do
  where="$(awk -v name="$library" '$1 == name { print $3 }' "$scratch/resolved")"
  case "$where" in */__libxml2__/tree/*|*/__icu__/tree/*) ;; *) fail "$CUR: ld.lld takes $library from ${where:-nowhere}, not the pinned trees" "$scratch/resolved" ;; esac
done
printf '#!/bin/sh\nexport LD_LIBRARY_PATH=%s\ncase " $* " in *" -c "* | *" -fsyntax-only "* | *" -E "*) exec %s "$@" ;; esac\nexec %s "$@"\n' "$libs" "$compile" "$link" > "$scratch/clang"
chmod +x "$scratch/clang"

begin "native/tools/cc_build.sh release builds every program and test with it, without the trace shims"
out="$scratch/out"
CC="$scratch/clang" AR="$archiver" CC_BUILD_TRACE=0 JOBS="$jobs" native/tools/cc_build.sh release "$out" > "$scratch/build.log" 2>&1 || fail "$CUR" "$scratch/build.log"
[ "$(cat "$out/mode")" = "release 0" ] || fail "$CUR: the build says it is $(cat "$out/mode"), not release 0"

begin "native/tools/test.sh passes in full on that build"
log="$scratch/test.log"
CC="$scratch/clang" TMPDIR="$scratch" JOBS="$jobs" native/tools/test.sh "$out" > "$log" 2>&1 || fail "$CUR" "$log"

begin "each part of test.sh ran at least its floor"
floor() { # floor COUNT WHAT PATTERN: at least COUNT lines of the log match PATTERN
  local have
  have="$(grep -c -E -- "$3" "$log")"
  [ "$have" -ge "$1" ] || fail "$CUR: $2: $have, want at least $1" "$log"
}
taps() { # taps COUNT WHAT FILE: FILE of the build has at least COUNT lines "ok"
  local have
  have="$(grep -c '^ok' "$out/$3" 2> /dev/null)"
  [ "${have:-0}" -ge "$1" ] || fail "$CUR: $2: ${have:-0} ok in $3, want at least $1" "$log"
}
streams="$(ls native/tests/cases/*/*.cases | wc -l)"
[ "$streams" -ge 80 ] || fail "$CUR: only $streams streams in native/tests/cases"
[ "$(wc -l < native/tests/vectors.sums)" -ge 13 ] || fail "$CUR: native/tests/vectors.sums names fewer than 13 files"
[ "$(grep -c "^module " native/modules)" -ge 10 ] || fail "$CUR: native/modules names fewer than 10 modules for the modules check"
floor 1 "compile_check of the catalog" '^compile_check: ok$'
taps 100 "catalog_cases" catalog_cases.tap
floor 14 "unit tests (== NAME_test)" '^== [a-z_0-9]+_test$'
taps 40 "scopes_cases" scopes_cases.tap
taps 60 "events_cases" events_cases.tap
floor "$streams" "streams replayed" '/native/tests/cases/[a-z_]+/[a-z0-9_-]+\.cases \.+ ok$'
floor 1 "judge_archives" 'judge_archives \.+ ok$'
floor 1 "replay_test" 'replay_test \.+ ok$'
floor 1 "oracle/run" 'oracle/run \.+ ok$'
taps 16 "event_glue_tests" event_glue_tests.tap
floor 4 "grade_faults, lane_faults, grade_choices, grade_runs" '/(grade_faults|lane_faults|grade_choices|grade_runs) \.+ ok$'
changed="$(sed -n -E 's/^changed: ([0-9]+) of \1 runs.*/\1/p' "$log" | head -n 1)"
[ "${changed:-0}" -ge 300 ] || fail "$CUR: changed: ${changed:-no} runs all passing, want at least 300" "$log"
floor 1 "judge_scale (release)" '/judge_scale \.+ ok$'
floor 3 "trace_test, grade_looks, judge_looks named as not run" '^test_only: (trace_test|grade_looks|judge_looks) needs the trace shims; not run'
floor 1 "arena_poison skipped, the san part" '^test_only: arena_poison needs a san build; skipped in a release build$'
echo "native_tests: all passed"
exit 0
}
