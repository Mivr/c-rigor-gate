#!/usr/bin/env bash
# native/isolate's cases (#551) as remote actions on the farm's workers, whose kernels differ from this host's (docs/isolate.md).
# Needs bash, awk, jq, tools/buck2 and the RE farm.
#
# //native/isolate/test:isolate_test runs as RUNS remote actions, each with a fresh salt, so none comes from a cache. Each action
# writes its worker (the sha256 of its host name, never the name), its kernel and the test's TAP lines. The script prints, for
# each worker, its kernel and its runs, and fails when any run on any worker has a case that is not ok, a missing case, or no
# output.
#   selftest/isolate.sh [RUNS]      (default 20)
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
runs="${1:-20}"
scratch="selftest/scratch_is"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
fail() { echo "FAIL: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }

rm -rf "$scratch"
mkdir -p "$scratch"
cat > "$scratch/defs.bzl" <<'END'
def _isolate_run_impl(ctx):
    out = ctx.actions.declare_output("isolate.txt")
    script = ctx.actions.write("isolate.sh", [
        "set -u",
        'test="$(pwd)/$1"; out="$(pwd)/$2"; salt="$3"',
        'work="$(dirname "$out")/work"; rm -rf "$work"; mkdir -p "$work"',
        "{",
        '  echo "# salt=$salt"',
        '  echo "# worker=$(uname -n | sha256sum | cut -c1-12)"',
        '  echo "# kernel=$(uname -r)"',
        '  TMPDIR="$work" "$test"; echo "# exit=$?"',
        '} > "$out" 2>&1',
        'rm -rf "$work"',
    ], is_executable = True)
    ctx.actions.run(cmd_args(["/bin/sh", script, ctx.attrs.test[RunInfo], out.as_output(), ctx.attrs.salt]), category = "isolate_remote_run")
    return [DefaultInfo(default_output = out)]

_isolate_run = rule(impl = _isolate_run_impl, attrs = {"salt": attrs.string(), "test": attrs.exec_dep(providers = [RunInfo])})

def isolate_runs(count):
    salt = read_root_config("isolate_cases", "salt", "none")
    for index in range(1, count + 1):
        _isolate_run(name = "run{}".format(index), test = "//native/isolate/test:isolate_test", salt = "{}-{}".format(salt, index))
END
cat > "$scratch/BUCK" <<END
load(":defs.bzl", "isolate_runs")

isolate_runs($runs)
END

nonce="$(date +%s%N)-$$"
targets=()
for index in $(seq 1 "$runs"); do targets+=("//$scratch:run$index"); done
"${B[@]}" build -c "isolate_cases.salt=$nonce" "${targets[@]}" --show-full-output 2>&1 | strip_ansi > "$out/build.log" ||
  fail "the build of the runs failed" "$out/build.log"
"${B[@]}" log what-ran --format json 2> "$out/ran.err" | jq -r 'select((.identity // "") | test("isolate_remote_run")) | (.reproducer.executor // "none")' |
  sort | uniq -c > "$out/executors" || fail "what-ran" "$out/ran.err"
[ "$(awk '{ n += $1 } END { print n + 0 }' "$out/executors")" = "$runs" ] && ! grep -qiv ' re$' "$out/executors" ||
  fail "every run must be on a remote worker: $(tr '\n' ' ' < "$out/executors")"

: > "$out/all"
for index in $(seq 1 "$runs"); do
  file="$(awk -v t=":run$index" 'substr($1, length($1) - length(t) + 1) == t { print $NF }' "$out/build.log" | tail -n 1)"
  [ -s "$file" ] || fail "run$index wrote no output" "$out/build.log"
  cp "$file" "$out/run$index.txt"
  awk -v run="$index" '/^# worker=/ { worker = substr($0, 10) } { print worker "\t" run "\t" $0 }' "$file" >> "$out/all"
done

# Per worker: its kernel, its runs, and the cases that were not ok, with the number of runs where each was not.
awk -F'\t' '
  $3 ~ /^# kernel=/ { kernel[$1] = substr($3, 10) }
  $3 ~ /^# exit=/ { runs[$1]++; if ($3 != "# exit=0") failed[$1]++ }
  $3 ~ /^1\.\./ { split($3, plan, "\\.\\."); planned[$1, $2] = plan[2] }
  $3 ~ /^ok / { passed[$1, $2]++ }
  $3 ~ /^not ok / { name = $3; sub(/^not ok [0-9]+ - /, "", name); bad[$1 "\t" name]++ }
  END {
    for (worker in runs) {
      printf "worker %s (kernel %s): %d runs, %d with a case not ok\n", worker, kernel[worker], runs[worker], failed[worker] + 0
      if (failed[worker]) wrong = 1
    }
    for (key in bad) { split(key, part, "\t"); printf "NOT OK on worker %s in %d runs: %s\n", part[1], bad[key], part[2] }
    for (key in planned) if (passed[key] + 0 != planned[key]) { split(key, part, SUBSEP); printf "run %s on worker %s: %d of %d cases ok\n", part[2], part[1], passed[key] + 0, planned[key]; wrong = 1 }
    exit wrong
  }' "$out/all" || {
  for index in $(seq 1 "$runs"); do grep -q '^# exit=0$' "$out/run$index.txt" || { echo "---- run$index ----"; cat "$out/run$index.txt"; break; }; done
  fail "a case of native/isolate is not ok on a worker of the farm"
}
echo "isolate: every case is ok on every run"
