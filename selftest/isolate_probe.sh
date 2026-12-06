#!/usr/bin/env bash
# What an action may do on the farm's workers, for the supervisor that isolates the programs the gate runs (#540). Needs bash, awk,
# jq, tools/buck2 and the RE farm.
#
# selftest/isolate_probe/probe.c runs as RUNS remote actions, each with a fresh salt, so none comes from a cache. Each action writes
# what its worker allowed, one KEY=VALUE a line: 0 is allowed, a positive number the errno, landlock_abi the ABI version. The worker
# is named by the sha256 of its host name, never by the name. The script prints, for each worker, the values seen, and fails
# when a fact that the supervisor needs is missing on any run:
#   - Landlock, and a child restricted by it can write its scratch directory but not the outputs, and cannot reach its parent's
#     descriptors (/proc/<ppid>/fd, pidfd_getfd), memory (/proc/<ppid>/mem, process_vm_readv) or ptrace it;
#   - a seccomp listener on exit_group, and the parent reads the notified child's memory and lets it exit;
#   - personality(ADDR_NO_RANDOMIZE).
# The namespace calls, the signals, the child without Landlock, Yama and perf_event_open are printed and not required.
#   selftest/isolate_probe.sh [RUNS]      (default 20)
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
runs="${1:-20}"
scratch="selftest/scratch_ip"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
fail() { echo "FAIL: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }

rm -rf "$scratch"
mkdir -p "$scratch"
cp selftest/isolate_probe/probe.c "$scratch/"
cat > "$scratch/defs.bzl" <<'EOF'
def _probe_run_impl(ctx):
    out = ctx.actions.declare_output("probe.txt")
    script = ctx.actions.write("probe.sh", [
        "set -u",
        'probe="$(pwd)/$1"; out="$(pwd)/$2"; salt="$3"',
        'work="$(dirname "$out")/work"; rm -rf "$work"; mkdir -p "$work/scratch" "$work/outputs"',
        "{",
        '  echo "salt=$salt"',
        '  echo "worker=$(uname -n | sha256sum | cut -c1-12)"',
        '  (cd "$work" && "$probe" scratch outputs); echo "probe_exit=$?"',
        '} > "$out" 2>&1',
        'rm -rf "$work"',
    ], is_executable = True)
    ctx.actions.run(cmd_args(["/bin/sh", script, ctx.attrs.probe[RunInfo], out.as_output(), ctx.attrs.salt]), category = "isolate_probe")
    return [DefaultInfo(default_output = out)]

_probe_run = rule(impl = _probe_run_impl, attrs = {"probe": attrs.exec_dep(providers = [RunInfo]), "salt": attrs.string()})

def probe_runs(count):
    salt = read_root_config("isolate_probe", "salt", "none")
    for index in range(1, count + 1):
        _probe_run(name = "run{}".format(index), probe = ":probe", salt = "{}-{}".format(salt, index))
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
"${B[@]}" build -c "isolate_probe.salt=$nonce" "${targets[@]}" --show-full-output 2>&1 | strip_ansi > "$out/build.log" ||
  fail "the probe build failed" "$out/build.log"
"${B[@]}" log what-ran --format json 2> "$out/ran.err" | jq -r 'select((.identity // "") | test("isolate_probe")) | (.reproducer.executor // "none")' |
  sort | uniq -c > "$out/executors" || fail "what-ran" "$out/ran.err"
[ "$(awk '{ n += $1 } END { print n + 0 }' "$out/executors")" = "$runs" ] && ! grep -qiv ' re$' "$out/executors" ||
  fail "every probe must run on a remote worker: $(tr '\n' ' ' < "$out/executors")"

: > "$out/all"
for index in $(seq 1 "$runs"); do
  file="$(awk -v t=":run$index" 'substr($1, length($1) - length(t) + 1) == t { print $NF }' "$out/build.log" | tail -n 1)"
  [ -s "$file" ] || fail "run$index wrote no output" "$out/build.log"
  awk -F= -v run="$index" '$1 == "worker" { worker = $2 } $1 != "worker" && $1 != "salt" && NF >= 2 { print worker "\t" run "\t" $0 }' "$file" >> "$out/all"
done

echo "isolate probe: $runs remote runs on $(cut -f1 "$out/all" | sort -u | wc -l) worker(s)"
awk -F'\t' '{ split($3, kv, "="); key = kv[1]; value = substr($3, length(key) + 2); slot = $1 "\t" key
    if (index(" " seen[slot] " ", " " value " ") == 0) seen[slot] = seen[slot] " " value
    if (!(($1, $2) in counted)) { counted[$1, $2] = 1; runs[$1]++ } }
  END { for (slot in seen) { split(slot, part, "\t"); printf "worker %s (%d runs)\t%s =%s\n", part[1], runs[part[1]], part[2], seen[slot] } }' "$out/all" | sort

required='landlock_setup=0 landlock_write_scratch=0 notify_listener=0 notify_ready=0 notify_received=0 notify_read_child=0 notify_continue=0
  notify_exit=7 personality_fixed_layout=0 probe_exit=0'
denied='landlock_write_outputs landlock_proc_parent_fd landlock_pidfd_getfd_parent landlock_proc_parent_mem landlock_vm_read_parent
  landlock_ptrace_parent'
bad=0
for pair in $required; do
  key="${pair%%=*}"; want="${pair#*=}"
  n="$(awk -F'\t' -v k="$key" -v w="$want" 'index($3, k "=") == 1 && substr($3, length(k) + 2) == w { c++ } END { print c + 0 }' "$out/all")"
  [ "$n" = "$runs" ] || { echo "MISSING: $key=$want on $n of $runs runs" >&2; bad=1; }
done
for key in $denied; do
  n="$(awk -F'\t' -v k="$key" 'index($3, k "=") == 1 && substr($3, length(k) + 2) + 0 > 0 { c++ } END { print c + 0 }' "$out/all")"
  [ "$n" = "$runs" ] || { echo "MISSING: $key denied on $n of $runs runs" >&2; bad=1; }
done
n="$(awk -F'\t' 'index($3, "landlock_abi=") == 1 && substr($3, 14) + 0 >= 1 { c++ } END { print c + 0 }' "$out/all")"
[ "$n" = "$runs" ] || { echo "MISSING: Landlock on $n of $runs runs" >&2; bad=1; }
[ "$bad" = 0 ] || fail "a worker lacks what the supervisor needs (above)"
echo "isolate probe: every run has what the supervisor needs"
