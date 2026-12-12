#!/usr/bin/env bash
# Self-test of the gate's own C programs on the tree that validate.sh checks (the merge result): the unit checks of native/tests built with
# tools/buck2 and the pinned toolchain, and every recorded case of native/tests/cases replayed with the programs it built. The worker image has
# neither git nor perl's File::Find, so the cases run here, as native/tools/test.sh runs them, and not as Buck2 actions. It works in a worktree of
# its own at REVISION, so its Buck2 daemon and its `buck2 log what-ran` are not the root lane's, and it can run beside every other lane.
# It is a subset of native/tools/test.sh for now: it does not run vectors.sums, the modules check and modules_test, catalog_cases with
# compile_check, scopes_cases, events_cases, judge_archives, replay_test, oracle/run, event_glue_tests, grade_faults, lane_faults,
# grade_choices, grade_runs, the release-only trace_test, grade_looks, judge_looks and judge_scale, or the san build; native.yml runs those
# at the pushed head only.
#   selftest/native_tests.sh [--jobs N] [REVISION]    N streams at once (default 4); REVISION defaults to HEAD
# Needs bash, git, perl and tools/buck2.
set -uo pipefail
export LC_ALL=C
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 1
jobs=4
[ "${1:-}" = --jobs ] && { jobs="${2:?--jobs wants a number}"; shift 2; }
revision="${1:-HEAD}"
[ $# -le 1 ] && [[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "usage: selftest/native_tests.sh [--jobs N] [REVISION]" >&2; exit 2; }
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
root="$tree"
cd "$root" || exit 1
buck() { tools/buck2 "$@"; }
step=0 failed=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 60 "$2" >&2; }; failed=1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }

begin "the unit checks of native/tests pass, and the programs of the cases build"
buck uquery 'kind("^check$", //native/tests/...)' > "$scratch/units" 2> "$scratch/build.log" || { fail "$CUR: uquery" "$scratch/build.log"; exit 1; }
mapfile -t units < "$scratch/units"
programs=(//native:programs //native/tests/scan:scan-probe //native/tests/command:command-probe)
buck build "${programs[@]}" "${units[@]}" --show-full-output > "$scratch/built" 2> "$scratch/build.log" || { fail "$CUR" "$scratch/build.log"; exit 1; }
output() { awk -v target="$1" 'substr($1, length($1) - length(target) + 1) == target { print $2 }' "$scratch/built"; }
bin="$scratch/bin"
cp -r "$(output //native:programs)" "$bin" && chmod -R u+w "$bin" &&
  cp "$(output scan-probe)" "$(output command-probe)" "$bin" || { fail "$CUR: no outputs" "$scratch/built"; exit 1; }
[ "${#units[@]}" -ge 10 ] || fail "$CUR: only ${#units[@]} unit checks" "$scratch/units"

replay() { # replay STREAM: its TAP in scratch/tap/NAME, and the stream in scratch/red when a case is not as recorded
  local name="${1#native/tests/cases/}"
  name="${name//\//_}"
  TMPDIR="$scratch" native/tests/replay "$bin" "$root/$1" > "$scratch/tap/$name" 2>&1 || echo "$1 $name" >> "$scratch/red"
}
export -f replay
export scratch bin root

begin "every recorded case of native/tests/cases is as recorded"
mkdir -p "$scratch/tap"
: > "$scratch/red"
streams=$(ls -S native/tests/cases/*/*.cases)
[ "$(wc -l <<< "$streams")" -ge 80 ] || fail "$CUR: only $(wc -l <<< "$streams") streams"
xargs -P "$jobs" -I '{}' bash -c 'replay "$1"' _ '{}' <<< "$streams"
while read -r stream name; do
  echo "$stream:" >&2
  grep -E '^(not ok|Bail out|# again)' "$scratch/tap/$name" >&2
  fail "$CUR: $stream"
done < "$scratch/red"

begin "each command case has the current stand-in of ssh-keygen and the current copy of steps"
real="$scratch/real.log"
for stream in native/tests/cases/command/*.cases; do native/tests/command/real_signer "$bin" "$root/$stream" >> "$real" 2>&1 || fail "$CUR: $stream" "$real"; done
native/tests/command/same_steps native/tests/command/steps native/tests/cases/command/*.cases > "$scratch/steps" 2>&1 || fail "$CUR" "$scratch/steps"

begin "changed inputs of the tool and scan cases give no signal, no report of a sanitizer and no file left behind"
TMPDIR="$scratch" native/tests/changed "$bin" native/tests/cases/tool/*.cases native/tests/cases/scan/*.cases > "$scratch/changed" 2>&1 ||
  fail "$CUR" "$scratch/changed"

[ "$failed" = 0 ] && echo "native_tests: all passed" || echo "native_tests: FAILED"
exit "$failed"
