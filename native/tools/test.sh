#!/bin/sh
# Run every test of a build directory made by native/tools/cc_build.sh:  native/tools/test.sh OUT_DIR
# or only some, named as native/modules names them (unit:NAME, cases:COLLECTION/NAME or COLLECTION/*, script:NAME):
#   native/tools/test.sh OUT_DIR --only TEST...     for example --only $(native/tools/modules tests $(native/tools/modules affected -)); docs/modules.md
# Every part runs even when an earlier one failed (native/tools/coverage.sh needs them all); the exit code is 1 when any failed.
set -eu
out="$1"
shift
here="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" = --only ]; then
  shift
  exec "$here/tools/test_only" "$out" "$@"
fi
(cd "$here/tests" && sha256sum -c --quiet vectors.sums)
"$here/tools/modules" check
modules_tap=$("$here/tools/modules_test") || { echo "$modules_tap" | grep -v "^ok"; exit 1; }
"$out/catalog_cases" "$here/scan/catalog_tests" > "$out/catalog_cases.tap" || { grep -v "^ok" "$out/catalog_cases.tap"; exit 1; }
"$here/scan/catalog_tests/compile_check"
# shellcheck disable=SC2016 # the script of sh has its own variables
printf '%s\n' "$out"/*_test | xargs -P "${JOBS:-6}" -I '{}' sh -c 'code=0; said="$("$1" "$2" 2>&1)" || code=$?; echo "== $(basename "$1")
$said"; exit "$code"' sh '{}' "$here/tests"
"$out/scopes_cases" "$here/scopes_test/cases"
"$out/events_cases" "$here/events_test/cases"
prove "$here/tests/judge_archives" "$here/tests/catalog_compile"
prove -j 2 "$here/tests/replay_test" "$here/tests/oracle/run" :: "$out" &
beside=$! code=0
prove -j 2 -e "$here/tests/command/real_signer $out" "$here"/tests/cases/command/*.cases &
signer=$!
steps=$("$here/tests/command/same_steps" "$here/tests/command/steps" "$here"/tests/cases/command/*.cases 2>&1) || { echo "$steps" | grep -v '^ok'; code=1; }
# shellcheck disable=SC2046 # the largest first, so that the last one does not run alone; the names have no space
prove -j "${JOBS:-6}" -e "$here/tests/replay $out" $(ls -S "$here"/tests/cases/judge/*.cases "$here"/tests/cases/command/*.cases) || code=1
wait "$beside" || code=1
wait "$signer" || code=1
"$here/generate/event_glue_tests/run" "$out" > "$out/event_glue_tests.tap" || { grep -v "^ok" "$out/event_glue_tests.tap"; code=1; }
tools=$(mktemp)
trap 'rm -f "$tools"' EXIT
{ # the generators and the scanners beside the programs below, which use one processor
  # shellcheck disable=SC2046
  prove -j 2 -e "$here/tests/replay $out" $(ls -S "$here"/tests/cases/tool/*.cases "$here"/tests/cases/scan/*.cases) &&
    "$here/tests/changed" "$out" "$here"/tests/cases/tool/*.cases "$here"/tests/cases/scan/*.cases
} > "$tools" 2>&1 &
beside=$!
prove "$here/tests/grade_faults" "$here/tests/lane_faults" "$here/tests/grade_choices" "$here/tests/grade_runs" :: "$out" || code=1
wait "$beside" || code=1
cat "$tools"
if [ -e "$out/opens.so" ]; then # a release build: the sanitizers do not go with it
  "$here/tests/oracle/trace_test" "$out" || code=1
  prove "$here/tests/grade_looks" "$here/tests/judge_looks" "$here/tests/judge_scale" :: "$out" || code=1
else # a san build: ASan stops a read of what arena_clear took back
  said=$("$out/arena_test" --read-after-clear 2>&1) || true
  case "$said" in
    *use-after-poison*) ;;
    *) echo "arena_test --read-after-clear: no use-after-poison: $said" && code=1 ;;
  esac
fi
[ "$code" = 0 ]
