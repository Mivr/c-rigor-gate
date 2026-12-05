#!/usr/bin/env bash
# The gate's actions without Python (#452). The workers keep python3 in their image, and selftest/files.sh reads only text, so a call
# that a rule or a script builds at run time would work on the farm and go unseen. Here the actions run in the pinned worker image
# itself, with every `python*` program and every `libpython*` library of the image replaced by one that fails and writes down its caller:
#   1. the image of `[rbe] worker_image_digest` is on this host, and in a container of it every such program is the stand-in, and a
#      program built there that loads such a library and runs Python with it runs only without the stand-in;
#   2. a private scheduler, store and worker in that container (the image's own nativelink, nothing shared with the farm), and a copy
#      of the gate whose `[buck2_re_client]` names it, so every action of a grade runs there and no result comes from the farm's cache;
#   3. a planted call that the text check cannot see (in rules/grade_judge.sh, ignoring its failure) turns this selftest red (the control canary only);
#   4. the canaries graded with the copy of the gate as it is: nothing called Python, and the pack is green.
# Usage: selftest/no_py_image.sh [--or-skip] [-- PACK ARGUMENTS...]   (default: --only control; `-- --jobs 2` for the pack)
# The farm validator's runner has neither the image nor a container runtime: there, with --or-skip, this selftest says so and exits
# 0. The guard of the actions is local only. Needs bash, git, jq, docker and the image; run it through a PID namespace of its own.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
export TMPDIR="${TMPDIR:-/var/tmp}"
or_skip=0 pack=(--only control)
while [ "$#" -gt 0 ]; do
  case "$1" in
    --or-skip) or_skip=1; shift ;;
    --) shift; pack=("$@"); break ;;
    *) echo "usage: selftest/no_py_image.sh [--or-skip] [-- PACK ARGUMENTS...]" >&2; exit 2 ;;
  esac
done

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -z "${2:-}" ] || { echo "---- $2 ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; }

image="$(bash selftest/tool.sh pin .buckconfig)" || fail "the gate's .buckconfig pins no worker image"
if ! command -v docker > /dev/null || ! docker image inspect "$image" > /dev/null 2>&1; then
  [ "$or_skip" = 1 ] || fail "this host has no docker or no image $image"
  echo "SKIPPED (local only): no docker or no image $image here; the farm's workers keep python3 in it"
  exit 0
fi

work="$(realpath "$(mktemp -d "$TMPDIR/no-python.XXXXXX")")"
name="crg-no-py-${work##*.}"
cleanup() {
  docker rm -f "$name" > /dev/null 2>&1
  [ -s "$work/nopy/log/calls" ] && { echo "---- the calls of Python ----"; head -n 200 "$work/nopy/log/calls"; } >&2
  if [ "${NO_PY_IMAGE_KEEP:-}" = 1 ]; then echo "kept $work" >&2; return; fi
  rm -rf "$work" 2>/dev/null || { chmod -R u+w "$work"; rm -rf "$work"; }
}
trap cleanup EXIT
trap 'exit 2' HUP INT QUIT TERM
mkdir -p "$work/nopy/log" "$work/nopy/store" "$work/tmp"
chmod 777 "$work/nopy/log"
calls="$work/nopy/log/calls"

cat > "$work/nopy/python" <<'EOF'
#!/bin/sh
record="python called: $0 $*
  cwd: $PWD"
pid=$$
for depth in 1 2 3 4 5 6 7 8; do
  parent=$(sed -n 's/^PPid:[[:space:]]*//p' "/proc/$pid/status" 2>/dev/null)
  [ -n "$parent" ] && [ "$parent" -gt 1 ] || break
  record="$record
  caller $depth: $(tr '\0' ' ' < "/proc/$parent/cmdline" 2>/dev/null)"
  pid=$parent
done
printf '%s\n' "$record" >> /nopy/log/calls
echo "python is not available to the gate" >&2
exit 1
EOF
chmod 755 "$work/nopy/python"

begin "every python program and library of the image $image is the stand-in"
docker run --rm --network none --entrypoint /bin/sh "$image" -c \
  'find / -xdev \( -name "python*" -o -name "pypy*" \) -type f -perm -u+x -path "*/bin/*" 2>/dev/null' > "$work/programs" ||
  fail "cannot list the programs of the image"
[ -s "$work/programs" ] || fail "the image has no python program: what does this selftest replace?"
docker run --rm --network none --entrypoint /bin/sh "$image" -c \
  'find / -xdev \( -name "libpython*.so*" -o -name "libpypy*.so*" \) 2>/dev/null' > "$work/libraries" ||
  fail "cannot list the libraries of the image"
[ -s "$work/libraries" ] || fail "the image has no python library: what does this selftest replace?"
cp "$work/programs" "$work/nopy/programs"
cp "$work/libraries" "$work/nopy/libraries"
cat > "$work/nopy/load.c" <<'EOF'
#include <dlfcn.h>
typedef void start_function(void);
typedef int run_function(const char *);
int main(int count, char **arguments) {
  if (count != 2) return 2;
  void *library = dlopen(arguments[1], RTLD_NOW | RTLD_GLOBAL);
  if (!library) return 1;
  start_function *start = (start_function *)dlsym(library, "Py_Initialize");
  run_function *run = (run_function *)dlsym(library, "PyRun_SimpleString");
  if (!start || !run) return 1;
  start();
  return run("pass") == 0 ? 0 : 1;
}
EOF
loads='for library in $(cat /nopy/libraries); do /nopy/load "$library" || exit 1; done'
refused='for library in $(cat /nopy/libraries); do ! /nopy/load "$library" 2> /dev/null || exit 1; done'
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$work/nopy:/nopy" --entrypoint /bin/sh "$image" -c "cc -o /nopy/load /nopy/load.c && $loads" ||
  fail "a program of the image that loads a python library cannot run Python even without the stand-in: the check of the libraries proves nothing"
mounts=(-v "$work/nopy:/nopy")
while IFS= read -r program; do mounts+=(-v "$work/nopy/python:$program:ro"); done < "$work/programs"
docker run --rm --network none --entrypoint /bin/sh "$image" -c \
  'find / -xdev \( -name "libpython*.so*" -o -name "libpypy*.so*" \) -type f 2>/dev/null' > "$work/library_files" ||
  fail "cannot list the library files of the image"
while IFS= read -r library; do mounts+=(-v "$work/nopy/python:$library:ro"); done < "$work/library_files"
docker run --rm --network none --user "$(id -u):$(id -g)" "${mounts[@]}" --entrypoint /bin/sh "$image" -c \
  'for program in python3 $(cat /nopy/programs); do ! "$program" -c "print(1)" 2> /dev/null || exit 1; done' > /dev/null ||
  fail "a python program of the image still runs"
[ "$(grep -c '^python called: ' "$calls")" = "$(($(wc -l < "$work/programs") + 1))" ] || fail "the stand-in did not write down every call" "$calls"
docker run --rm --network none --user "$(id -u):$(id -g)" "${mounts[@]}" --entrypoint /bin/sh "$image" -c "$refused" ||
  fail "a program of the image that loads a python library still runs Python"
: > "$calls"

begin "a private scheduler, store and worker in that image, and a copy of the gate that sends its actions there"
free_port() {
  local port
  for port in $(shuf -i 20000-60000 -n 50); do
    (exec 3<> "/dev/tcp/127.0.0.1/$port") 2> /dev/null || { echo "$port"; return 0; }
  done
  return 1
}
public="$(free_port)" && workers="$(free_port)" && [ "$public" != "$workers" ] || fail "no free port"
jq -n --argjson public "$public" --argjson workers "$workers" --arg image "$image" -f /dev/stdin > "$work/nopy/nativelink.json" <<'EOF'
def store($path; $bytes): {filesystem: {content_path: "/nopy/store/\($path)", temp_path: "/nopy/store/\($path)-tmp", eviction_policy: {max_bytes: $bytes}}};
def offered: {OSFamily: "linux", cpu_arch: "x86_64", "container-image": "", "sb-gate": "1", cpu_count: "1", "sb.worker_image": $image};
{
  stores: [
    {name: "CAS"} + store("cas"; 80000000000),
    {name: "AC"} + store("ac"; 4000000000),
    {name: "WORKER_CAS", fast_slow: {fast: store("worker"; 40000000000), slow: {ref_store: {name: "CAS"}}}}
  ],
  schedulers: [{name: "MAIN", simple: {supported_platform_properties: (offered | map_values("exact"))}}],
  workers: [{local: {
    worker_api_endpoint: {uri: "grpc://127.0.0.1:\($workers)"},
    cas_fast_slow_store: "WORKER_CAS",
    upload_action_result: {ac_store: "AC"},
    work_directory: "/nopy/store/work",
    max_inflight_tasks: 3,
    platform_properties: (offered | map_values({values: [.]}))
  }}],
  servers: [
    {name: "public", listener: {http: {socket_address: "127.0.0.1:\($public)"}}, services: {
      cas: [{instance_name: "", cas_store: "CAS"}],
      ac: [{instance_name: "", ac_store: "AC"}],
      bytestream: [{instance_name: "", cas_store: "CAS"}],
      execution: [{instance_name: "", cas_store: "CAS", scheduler: "MAIN"}],
      capabilities: [{instance_name: "", remote_execution: {scheduler: "MAIN"}}]}},
    {name: "workers", listener: {http: {socket_address: "127.0.0.1:\($workers)"}}, services: {worker_api: {scheduler: "MAIN"}}}
  ]
}
EOF
# The seccomp profile of the worker: selftest/no_py_image.seccomp.json is docker's default profile byte for byte (moby/moby at the
# tag docker-v29.10.1, vendor/github.com/moby/profiles/seccomp/default.json, profiles v0.3.0), and the one rule added here lets two
# calls through with any argument, calls that the gate's actions make on the farm. personality(2): MSan turns off address randomization with it, which
# the default allows only for a few arguments; without it the msan tests die before their first test (exit 77, an empty log).
# perf_event_open(2): the perf gate counts with it, which the default allows only with CAP_PERFMON; without it the perf canaries
# get perf-counter-unavailable.
stock=6416b47770785a41ac59073cdc77d9fe98517df2799dc83ef207e622de3053f6
[ "$(sha256sum < selftest/no_py_image.seccomp.json | cut -d ' ' -f 1)" = "$stock" ] || fail "selftest/no_py_image.seccomp.json is not docker's"
jq '.syscalls += [{names: ["personality", "perf_event_open"], action: "SCMP_ACT_ALLOW"}]' selftest/no_py_image.seccomp.json > "$work/seccomp.json" ||
  fail "cannot write the seccomp profile"
docker run -d --rm --name "$name" --network host --user "$(id -u):$(id -g)" --memory 3g --cpus 3 --pids-limit 4096 \
  --security-opt "seccomp=$work/seccomp.json" "${mounts[@]}" "$image" /nopy/nativelink.json > /dev/null || fail "the private worker did not start"
for _ in $(seq 300); do
  [ "$(docker logs "$name" 2>&1 | grep -c 'Worker registered with scheduler')" -ge 1 ] && break
  sleep 1
done
docker logs "$name" 2>&1 | grep -q 'Worker registered with scheduler' || { docker logs "$name" > "$work/worker.log" 2>&1; fail "the private worker did not register" "$work/worker.log"; }

gate_copy() { # gate_copy DIR: the gate as it is in this directory, committed, with the private worker in [buck2_re_client]
  local commit
  commit="$(git stash create)"
  git clone -q --shared --no-checkout "$root" "$1" && git -C "$1" checkout -q --detach "${commit:-HEAD}" || return 1
  sed -i -E "s#^(engine_address|action_cache_address|cas_address) = .*#\\1 = grpc://127.0.0.1:$public#" "$1/.buckconfig"
  [ "$(grep -cE "^(engine|action_cache|cas)_address = grpc://127.0.0.1:$public\$" "$1/.buckconfig")" = 3 ] || return 1
  git -C "$1" -c user.name=selftest -c user.email=selftest@invalid commit -q -am "no_py_image: the private worker"
}
gate_copy "$work/gate" || fail "cannot make the copy of the gate"

grade() { # grade GATE LOG PACK ARGUMENTS...: the canaries with that gate
  local gate="$1" log="$2"
  shift 2
  (export TMPDIR="$work/tmp"; GATE="$gate" "$gate/selftest/canary/pack" "$@") > "$log" 2>&1
}

begin "a call of Python that the text check cannot see is red"
git -c advice.detachedHead=false clone -q --shared "$work/gate" "$work/planted" || fail "cannot copy the gate"
printf '%s\n' 'interpreter=pyth; "${interpreter}on3" -c "pass" > /dev/null 2>&1 || true' >> "$work/planted/rules/grade_judge.sh"
git -C "$work/planted" -c user.name=selftest -c user.email=selftest@invalid commit -q -am "no_py_image: a planted call"
grade "$work/planted" "$work/planted.log" --only control || fail "the pack with the planted call" "$work/planted.log"
grep -q 'grade_judge.sh' "$calls" || fail "the planted call of Python went unseen" "$calls"
echo "  seen: $(grep -c '^python called: ' "$calls") calls, from rules/grade_judge.sh"
: > "$calls"

begin "the canaries (${pack[*]}) with the gate as it is: nothing calls Python"
grade "$work/gate" "$work/pack.log" "${pack[@]}" || fail "the pack" "$work/pack.log"
grep -q '^Result: PASS' "$work/pack.log" || fail "the pack did not pass" "$work/pack.log"
[ ! -s "$calls" ] || fail "the gate's actions called Python" "$calls"
echo "  $(grep -cE '\.\.+ ok' "$work/pack.log") canaries graded, no call of Python"
echo "ALL CHECKS PASSED ($step)"
