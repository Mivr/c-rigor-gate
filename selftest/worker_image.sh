#!/usr/bin/env bash
# Self-test of the worker image in every action key (#363, docs/trust.md "Worker image"). Run by
# selftest/product_checks.sh. Needs bash, git, jq, tools/buck2 and the RE farm.
#
# The gate pins the image the RE workers run (`[rbe] worker_image_digest` in .buckconfig); toolchains/BUCK sends it as
# the platform property `sb.worker_image`, which is part of the action digest. The steps build one of the gate's C programs and
# evidence (compile, facts, test run) of a scratch copy with a fresh nonce, so each of their actions runs:
# Each step is a build in a copy of the project, with a daemon of its own:
#   1. with the pin: every action that runs on RE carries the pinned image (what-ran shows no properties for a cache hit);
#   2. with the pin, `buck2 test` of the c_test: its test runs on RE through the test profile with the pinned image (#408);
#   3. without the pin: every one of those actions, and every cache hit of the toolchain, has another digest;
#   4. with an image no worker runs: the first actions get a third digest and never run (they stay queued),
#      so a pin that disagrees with the farm can only stop a grade, never reuse a result of another image.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_wi"
pkg="//$scratch/p"
out="$(mktemp -d)"
proj="$out/proj"
OTHER="sha256:$(printf '0%.0s' $(seq 64))"
cleanup() {
  [ -x "$proj/tools/buck2" ] && (cd "$proj" && tools/buck2 kill > /dev/null 2>&1)
  rm -rf "$scratch" "$out"
}
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
tool() { bash selftest/tool.sh "$@"; }
in_proj() { (cd "$proj" && "${B[@]}" "$@"); }

ran() {  # ran <out.json> [what-ran args]: the last command's actions of the current directory's project, as {identity, executor, digest, image}
  "${B[@]}" log what-ran --format json "${@:2}" 2> "$out/ran.err" | jq -s 'map({identity, executor: (.reproducer.executor | ascii_downcase)} + (.reproducer.details | {digest, image: .platform_properties["sb.worker_image"]}))' > "$1" || fail "$CUR: what-ran" "$out/ran.err"
}

pin="$(tool pin .buckconfig)" || fail "the gate's .buckconfig pins no worker image ([rbe] worker_image_digest = sha256:<64 hex>)"
targets=("$pkg:program" "$pkg:lib_facts" "$pkg:lib_test_results")

rm -rf "$scratch"
mkdir -p "$scratch/p"
cp native/scan/main.c "$scratch/p/"
cp examples/hello/hello.c examples/hello/hello.h examples/hello/hello_test.c "$scratch/p/"
cat > "$scratch/p/BUCK" <<'EOF'
load("@gate//rules:c.bzl", "c_library", "c_test")
load("//native:c.bzl", "rigor_c_binary")

rigor_c_binary(name = "program", srcs = ["main.c"], deps = ["//native/scan:scan_lib", "//native/src:rigor_lib"])
c_library(name = "lib", srcs = ["hello.c"], headers = ["hello.h"])
c_test(name = "lib_test", srcs = ["hello_test.c"], deps = [":lib"])
EOF
nonce="$(date +%s%N)-$$"
printf '\nconst char selftest_nonce[] = "%s";\n' "$nonce" >> "$scratch/p/main.c"
printf '\n/* nonce %s */\n' "$nonce" >> "$scratch/p/hello.c"
# In the suite's name, so the test binary and its results change too (a comment alone leaves the objects as they were).
sed -i "s/CTEST_SUITE(\"hello\"/CTEST_SUITE(\"hello_${nonce//-/_}\"/" "$scratch/p/hello_test.c"
grep -q "CTEST_SUITE(\"hello_${nonce//-/_}\"" "$scratch/p/hello_test.c" || fail "no nonce in the test suite's name"

begin "with the pin ($pin): every action of the program and the evidence runs on RE with sb.worker_image = the pin"
mkdir -p "$proj"
git ls-files -z | tar --null -T - -cf - | tar -xf - -C "$proj" || fail "$CUR: copy the project"
cp -R "$scratch" "$proj/selftest/"
in_proj build "${targets[@]}" 2>&1 | strip_ansi > "$out/pinned.log"
[ "${PIPESTATUS[0]}" = 0 ] || fail "$CUR: build" "$out/pinned.log"
(cd "$proj" && ran "$out/pinned.json") || exit 1
in_proj kill > /dev/null 2>&1
# what-ran shows no properties for a cache hit; step 2 compares its digest.
tool holds --arg pin "$pin" '(map(select(.executor | startswith("cache") | not)) | all((.executor | startswith("re")) and .image == $pin))
  and ([.[] | select(.executor | startswith("re")) | .identity | capture("^[^ ]*?:(?<target>[^ ]+) ").target] as $ran
    | all("program", "lib", "lib_facts", "lib_test", "lib_test_results"; . as $target | any($ran[]; . == $target)))' "$out/pinned.json" || fail "$CUR"
tool say --arg pin "$pin" '[.[] | select(.executor | startswith("re"))] | "  \(length) actions ran on RE, every one with sb.worker_image \($pin)"' "$out/pinned.json"

begin "with the pin: buck2 test of the c_test runs its test on RE through the test profile, with sb.worker_image = the pin (#408)"
in_proj test "$pkg:lib_test" 2>&1 | strip_ansi > "$out/test.log"
[ "${PIPESTATUS[0]}" = 0 ] || fail "$CUR: test" "$out/test.log"
(cd "$proj" && ran "$out/tested.json") || exit 1
# Step 1 built the test binary, so what runs on RE now is the test itself: through the remote test profile.
tool holds --arg pin "$pin" 'map(select(.executor | startswith("re"))) as $runs | $runs != [] and all($runs[]; .image == $pin)' "$out/tested.json" || fail "$CUR" "$out/tested.json"
tool say '"  \(map(select(.executor | startswith("re"))) | length) run(s) on RE, every one with the pinned image: \(map(select(.executor | startswith("re")) | .identity) | join(", "))"' "$out/tested.json"
in_proj kill > /dev/null 2>&1

begin "without the pin: every one of those actions has another digest"
sed -i '/worker_image_digest = /d' "$proj/.buckconfig"
! grep -q '^[^#]*worker_image_digest' "$proj/.buckconfig" || fail "$CUR: the copy still pins an image"
in_proj build "${targets[@]}" 2>&1 | strip_ansi > "$out/unpinned.log"
[ "${PIPESTATUS[0]}" = 0 ] || fail "$CUR: build" "$out/unpinned.log"
(cd "$proj" && ran "$out/unpinned.json") || exit 1
# The `#hash` in an identity names the configuration, and the platform is part of it.
tool holds 'def names: map(.identity | gsub("#[0-9a-f]+\\)"; ")")); def digests: map(.digest | text);
  . as [$pinned, $unpinned] | $pinned != [] and all($pinned[], $unpinned[]; .executor | startswith("re") or startswith("cache"))
    and any($pinned[]; .identity | contains("(fetched_tree ")) and all($unpinned[] | select(.executor | startswith("re")); .image == null)
    and ($pinned | names) - ($unpinned | names) == [] and ($pinned | digests) - ($unpinned | digests) == ($pinned | digests)' "$out/pinned.json" "$out/unpinned.json" || fail "$CUR"
tool say '"  all \(.[0] | length) actions have another digest without the pin"' "$out/pinned.json" "$out/unpinned.json"
in_proj kill > /dev/null 2>&1

begin "pinned to an image no worker runs ($OTHER): the first actions get a third digest and never run"
sed "s/$pin/$OTHER/" .buckconfig > "$proj/.buckconfig"
[ "$(tool pin "$proj/.buckconfig")" = "$OTHER" ] || fail "$CUR: the copy does not pin $OTHER"
# The build runs in the background with an event log of its own, and the step waits for the event that puts an action on the RE queue,
# however long a cold daemon on a loaded host takes to get there (#557); QUEUE_WAIT only stops a step that hangs. Load can slow the build
# but cannot end it, so the build must then still be running, and still be running STILL_WAIT seconds later: it waits on the queue.
QUEUE_WAIT=600 STILL_WAIT=10
(cd "$proj" && exec "${B[@]}" build --event-log "$out/other.json-lines" "$pkg:lib") > "$out/other.log" 2>&1 &
build_pid=$!
queued_digests() { [ -f "$out/other.json-lines" ] && jq -R -c 'fromjson? | .. | objects | .ExecutorStage?.stage?.Re?.stage?.Queue? | objects | .action_digest | select(. != null and . != "")' "$out/other.json-lines" | sort -u | jq -s .; }
waited=0
while [ "$waited" -lt "$QUEUE_WAIT" ] && kill -0 "$build_pid" 2> /dev/null; do
  queued_digests > "$out/queued.json" 2> /dev/null && [ "$(jq length "$out/queued.json")" -gt 0 ] && break
  sleep 1
  waited=$((waited + 1))
done
kill -0 "$build_pid" 2> /dev/null || { wait "$build_pid"; fail "$CUR: the build ended by itself (exit $?), it did not wait on the queue" "$out/other.log"; }
[ "$waited" -lt "$QUEUE_WAIT" ] || { kill "$build_pid"; wait "$build_pid"; fail "$CUR: no action reached the RE queue in $QUEUE_WAIT s" "$out/other.log"; }
echo "  an action was on the RE queue about $waited s after the build started"
sleep "$STILL_WAIT"
kill -0 "$build_pid" 2> /dev/null || { wait "$build_pid"; fail "$CUR: the build ended by itself (exit $?) after its action was queued" "$out/other.log"; }
kill "$build_pid"
wait "$build_pid"
queued_digests > "$out/queued.json" || fail "$CUR: the event log" "$out/other.log"
in_proj kill > /dev/null 2>&1
tool holds '.[2] as $queued | $queued != [] and all(.[0, 1]; . != [] and $queued - map(.digest | text) == $queued)' "$out/pinned.json" "$out/unpinned.json" "$out/queued.json" || fail "$CUR"
tool say '"  queued, and never run while the build waited on the queue: \(join(", "))"' "$out/queued.json"

echo "elapsed ${SECONDS}s"
echo "ALL CHECKS PASSED ($step)"
