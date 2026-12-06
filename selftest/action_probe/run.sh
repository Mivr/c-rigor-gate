#!/usr/bin/env bash
# selftest/action_probe/run.sh [RUNS]: what is around an action on the farm's workers (#548). Run by hand; not part of the validate run.
# Needs bash, awk, tools/buck2 and the RE farm.
#
# selftest/action_probe/probe.c runs as RUNS remote actions (default 20), each with a fresh salt, so none comes from a cache. The
# action is a shell on a script file, the shape the product actions had before #542. Each writes KEY=VALUE lines:
#   - self.uid, self.euid, self.gid of the action;
#   - for each process above it, up to pid 1: ancestor.N.comm, ancestor.N.uid, ancestor.N.fd.FD (the target, read with readlink;
#     nothing is opened) and ancestor.N.env (the names of its environment variables, never the values);
#   - script.* for the file the shell reads its script from, and input.K.* for the program, a source file and a toolchain program:
#     nlink (above 1: the file is shared with another path, such as a store of the worker), mode, owner, and writable (0: the
#     action may write it, else the errno).
#   - directory.N.* for the action's directory and the three above it: the same facts.
# The worker is named by the sha256 of its host name. It prints, for each worker, the values of the action and its inputs seen over
# all runs, then the whole output of one run of that worker. The output names paths of the worker: read it, do not publish it.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root" || exit 2
B=(tools/buck2)
runs="${1:-20}"
scratch="selftest/scratch_ap"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
fail() { echo "FAIL: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }

rm -rf "$scratch"
mkdir -p "$scratch"
cp selftest/action_probe/probe.c "$scratch/"
cat > "$scratch/defs.bzl" <<'EOF'
def _probe_run_impl(ctx):
    out = ctx.actions.declare_output("probe.txt")
    script = ctx.actions.write("probe.sh", [
        "set -u",
        'out="$1"; probe="$2"; shift 2',
        "{",
        '  echo "worker=$(uname -n | sha256sum | cut -c1-12)"',
        '  "$probe" "$probe" "$@"; echo "probe_exit=$?"',
        '} > "$out" 2>&1',
    ], is_executable = True)
    ctx.actions.run(cmd_args(["/bin/sh", script, out.as_output(), ctx.attrs.probe[RunInfo], ctx.attrs.source, ctx.attrs._symbolizer[RunInfo]]),
                    env = {"ACTION_PROBE_SALT": ctx.attrs.salt}, category = "action_probe")
    return [DefaultInfo(default_output = out)]

_probe_run = rule(impl = _probe_run_impl, attrs = {
    "probe": attrs.exec_dep(providers = [RunInfo]),
    "salt": attrs.string(),
    "source": attrs.source(),
    "_symbolizer": attrs.exec_dep(default = "toolchains//:llvm-symbolizer", providers = [RunInfo]),
})

def probe_runs(count):
    salt = read_root_config("action_probe", "salt", "none")
    for index in range(1, count + 1):
        _probe_run(name = "run{}".format(index), probe = ":probe", source = "probe.c", salt = "{}-{}".format(salt, index))
EOF
cat > "$scratch/BUCK" <<EOF
load("//native:c.bzl", "rigor_c_binary")
load(":defs.bzl", "probe_runs")

rigor_c_binary(name = "probe", srcs = ["probe.c"])
probe_runs($runs)
EOF

nonce="$(date +%s%N)-$$"
targets=()
for index in $(seq 1 "$runs"); do targets+=("//$scratch:run$index"); done
"${B[@]}" build -c "action_probe.salt=$nonce" "${targets[@]}" --show-full-output 2>&1 | strip_ansi > "$out/build.log" ||
  fail "the probe build failed" "$out/build.log"
"${B[@]}" log what-ran --format json 2> "$out/ran.err" | jq -r 'select((.identity // "") | test("action_probe")) | (.reproducer.executor // "none")' |
  sort | uniq -c > "$out/executors" || fail "what-ran" "$out/ran.err"
if [ "$(awk '{ n += $1 } END { print n + 0 }' "$out/executors")" != "$runs" ] || grep -qiv ' re$' "$out/executors"; then
  fail "every probe must run on a remote worker: $(tr '\n' ' ' < "$out/executors")"
fi

: > "$out/all"
for index in $(seq 1 "$runs"); do
  file="$(awk -v t=":run$index" 'substr($1, length($1) - length(t) + 1) == t { print $NF }' "$out/build.log" | tail -n 1)"
  [ -s "$file" ] || fail "run$index wrote no output" "$out/build.log"
  grep -q '^probe_exit=0$' "$file" || fail "run$index: the probe failed" "$file"
  worker="$(sed -n 's/^worker=//p' "$file")"
  [ -f "$out/one.$worker" ] || cp "$file" "$out/one.$worker"
  awk -v worker="$worker" -F= '$1 ~ /^(self|script|input|directory)\./ && $1 !~ /\.path$/ { print worker "\t" $0 }' "$file" >> "$out/all"
done

echo "action probe: $runs remote runs on $(cut -f1 "$out/all" | sort -u | wc -l) worker(s)"
sort -u "$out/all" | awk -F'\t' '{ split($2, kv, "="); key = $1 "\t" kv[1]; value = substr($2, length(kv[1]) + 2)
    if (index(" " seen[key] " ", " " value " ") == 0) seen[key] = seen[key] " " value }
  END { for (key in seen) { split(key, part, "\t"); printf "worker %s\t%s =%s\n", part[1], part[2], seen[key] } }' | sort
for file in "$out"/one.*; do
  echo "---- one run of worker ${file##*.} ----"
  cat "$file"
done
