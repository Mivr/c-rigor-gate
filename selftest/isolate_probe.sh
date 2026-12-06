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

# The facts the supervisor needs, one a line: KEY, then `is VALUE` (the value), `denied` (a positive errno) or `at-least N`.
cat > "$out/needed" <<'END'
landlock_abi	at-least	1
landlock_setup	is	0
landlock_write_scratch	is	0
landlock_write_outputs	denied	-
landlock_proc_parent_fd	denied	-
landlock_pidfd_getfd_parent	denied	-
landlock_proc_parent_mem	denied	-
landlock_vm_read_parent	denied	-
landlock_ptrace_parent	denied	-
notify_listener	is	0
notify_ready	is	0
notify_received	is	0
notify_read_child	is	0
notify_continue	is	0
notify_exit	is	7
personality_fixed_layout	is	0
probe_exit	is	0
END
# Each MISSING line names the fact and every worker that lacks it on any of its runs, with the worker's kernel. A run without the key lacks it.
awk -F'\t' '
  NR == FNR { kind[$1] = $2; want[$1] = $3; facts[++count] = $1; next }
  {
    split($3, pair, "="); key = pair[1]; value = substr($3, length(key) + 2)
    if (!(($1, $2) in seen)) { seen[$1, $2] = 1; runs[$1]++ }
    if (key == "kernel") kernel[$1] = value
    if (!(key in kind)) next
    numeric = value ~ /^-?[0-9]+$/
    good = kind[key] == "is" ? value == want[key] : kind[key] == "denied" ? numeric && value + 0 > 0 : numeric && value + 0 >= want[key] + 0
    if (good) held[$1, key]++
  }
  END {
    for (i = 1; i <= count; i++) {
      key = facts[i]; text = ""
      for (worker in runs) {
        if (held[worker, key] + 0 == runs[worker]) continue
        text = text (text == "" ? "" : "; ") sprintf("worker %s (kernel %s) on %d of %d runs", worker, (worker in kernel) ? kernel[worker] : "unknown", held[worker, key] + 0, runs[worker])
      }
      name = kind[key] == "is" ? key "=" want[key] : kind[key] == "denied" ? key " denied" : key " at least " want[key]
      if (text != "") { print "MISSING: " name ": " text; bad = 1 }
    }
    exit bad
  }' "$out/needed" "$out/all" >&2 ||
  fail "the farm's workers named above lack what the supervisor needs: a worker problem to fix on the farm, not a fault of the change under test"
echo "isolate probe: every run has what the supervisor needs"
