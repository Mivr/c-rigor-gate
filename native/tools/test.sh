#!/bin/sh
# Run every test of a build directory made by native/tools/cc_build.sh:  native/tools/test.sh OUT_DIR
# or only some, named as native/modules names them (unit:NAME, cases:COLLECTION/NAME or COLLECTION/*, script:NAME):
#   native/tools/test.sh OUT_DIR --only TEST...     for example --only $(native/tools/modules tests $(native/tools/modules affected -)); docs/modules.md
# Every part runs even when an earlier one failed (native/tools/coverage.sh needs them all); the exit code is 1 when any failed.
# OUT_DIR/mode says which build it is (release or san, with the trace shims or without), so that a part runs only on its build:
# a release build without the shims (CC_BUILD_TRACE=0) runs no part of a san build, and says which of its own it did not run.
set -eu
out="$1"
shift
here="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" = --only ]; then
  shift
  exec "$here/tools/test_only" "$out" "$@"
fi
mode="" trace=""
[ ! -r "$out/mode" ] || read -r mode trace < "$out/mode"
case "$mode $trace" in
  "release 1" | "release 0" | "san 0") ;;
  *) echo "test.sh: $out/mode does not say release 1, release 0 or san 0; build with native/tools/cc_build.sh" >&2; exit 2 ;;
esac
(cd "$here/tests" && sha256sum -c --quiet vectors.sums)
"$here/tools/modules" check
modules_tap=$("$here/tools/modules_test") || { echo "$modules_tap" | grep -v "^ok"; exit 1; }
"$out/catalog_cases" "$here/scan/catalog_tests" > "$out/catalog_cases.tap" || { grep -v "^ok" "$out/catalog_cases.tap"; exit 1; }
"$here/scan/catalog_tests/compile_check"
# shellcheck disable=SC2016 # the script of sh has its own variables
printf '%s\n' "$out"/*_test | xargs -P "${JOBS:-6}" -I '{}' sh -c 'code=0; said="$("$1" "$2" 2>&1)" || code=$?; echo "== $(basename "$1")
$said"; exit "$code"' sh '{}' "$here/tests"
"$out/scopes_cases" "$here/scopes_test/cases" > "$out/scopes_cases.tap" || { grep -v "^ok" "$out/scopes_cases.tap"; exit 1; }
"$out/events_cases" "$here/events_test/cases" > "$out/events_cases.tap" || { grep -v "^ok" "$out/events_cases.tap"; exit 1; }
prove "$here/tests/judge_archives"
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
if [ "$mode" = release ]; then # the sanitizers do not go with it
  prove "$here/tests/judge_scale" :: "$out" || code=1
fi
"$here/tools/test_only" "$out" script:trace_test script:grade_looks script:judge_looks script:arena_poison || code=1
[ "$code" = 0 ]
