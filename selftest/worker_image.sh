#!/usr/bin/env bash
# Self-test of the worker image in every action key (#363, docs/trust.md "Worker image"). Run by
# selftest/product_checks.sh. Needs bash, git, python3 (stdlib), tools/buck2 and the RE farm.
#
# The gate pins the image the RE workers run (`[rbe] worker_image_digest` in .buckconfig); toolchains/BUCK sends it as
# the platform property `sb.worker_image`, which is part of the action digest. The steps build judge closures and
# evidence (compile, facts, test run) of a scratch copy with a fresh nonce, so each of their actions runs:
#   1. with the pin: every action that runs on RE carries the pinned image (what-ran shows no properties for a cache hit);
#   2. in a copy of the project without the pin (its own daemon): every one of those actions has another digest;
#   3. in that copy with an image no worker runs: the judge's action gets a third digest and never runs (it stays queued),
#      so a pin that disagrees with the farm can only stop a grade, never reuse a result of another image.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_wi"
lib="//$scratch/rigor_lib"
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
in_proj() { (cd "$proj" && "${B[@]}" "$@"); }

pin_of() {  # pin_of <.buckconfig>: the pinned image as the grade reads it (grade_tree.worker_image), or empty
  python3 -I - "$1" <<'PY'
import sys
sys.path.insert(0, "gate")
from rigor_lib import grade_tree
print(grade_tree.worker_image(open(sys.argv[1], "rb").read()) or "")
PY
}

set_pin() {  # set_pin <.buckconfig> <image or empty>: replaces the [rbe] worker_image_digest line
  python3 -I - "$1" "$2" <<'PY'
import sys
path, image = sys.argv[1], sys.argv[2]
lines = open(path).read().split("\n")
kept = [line for line in lines if line.strip().partition("=")[0].strip() != "worker_image_digest"]
assert len(lines) - len(kept) <= 1 and "[rbe]" in lines, "not one [rbe] worker_image_digest in %s" % path
text = "\n".join(kept)
if image:
    text = text.replace("[rbe]\n", "[rbe]\n  worker_image_digest = %s\n" % image, 1)
open(path, "w").write(text)
PY
}

ran() {  # ran <out.json> [what-ran args]: the last command's actions of the current directory's project
  "${B[@]}" log what-ran --format json "${@:2}" > "$1" 2> "$out/ran.err" || fail "$CUR: what-ran" "$out/ran.err"
}

pin="$(pin_of .buckconfig)"
[ -n "$pin" ] || fail "the gate's .buckconfig pins no worker image ([rbe] worker_image_digest = sha256:<64 hex>)"
closures="$(python3 -I tools/pydeps.py --closures)" || fail "tools/pydeps.py --closures"
[ -n "$closures" ] || fail "no rigor_py_closure in //gate/rigor_lib"
targets=()
for name in $closures; do targets+=("$lib:$name"); done
targets+=("$pkg:lib_facts" "$pkg:lib_test_results")

rm -rf "$scratch"
mkdir -p "$scratch/rigor_lib" "$scratch/p"
cp gate/rigor_lib/BUCK gate/rigor_lib/*.py "$scratch/rigor_lib/"
cp examples/hello/hello.c examples/hello/hello.h examples/hello/hello_test.c "$scratch/p/"
cat > "$scratch/p/BUCK" <<'EOF'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "lib", srcs = ["hello.c"], headers = ["hello.h"])
c_test(name = "lib_test", srcs = ["hello_test.c"], deps = [":lib"])
EOF
nonce="$(date +%s%N)-$$"
printf '\nSELFTEST_NONCE = "%s"\n' "$nonce" >> "$scratch/rigor_lib/__init__.py"
printf '\n/* nonce %s */\n' "$nonce" >> "$scratch/p/hello.c"
# In the suite's name, so the test binary and its results change too (a comment alone leaves the objects as they were).
sed -i "s/CTEST_SUITE(\"hello\"/CTEST_SUITE(\"hello_${nonce//-/_}\"/" "$scratch/p/hello_test.c"
grep -q "CTEST_SUITE(\"hello_${nonce//-/_}\"" "$scratch/p/hello_test.c" || fail "no nonce in the test suite's name"

begin "with the pin ($pin): every judge and evidence action runs on RE with sb.worker_image = the pin"
"${B[@]}" build "${targets[@]}" 2>&1 | strip_ansi > "$out/pinned.log"
[ "${PIPESTATUS[0]}" = 0 ] || fail "$CUR: build" "$out/pinned.log"
ran "$out/pinned.json"
python3 -I - "$out/pinned.json" "$pin" $closures <<'PY' || fail "$CUR"
import collections, json, re, sys
path, pin, closures = sys.argv[1], sys.argv[2], sys.argv[3:]
seen, hits = collections.Counter(), []
for line in open(path):
    if not line.strip():
        continue
    item = json.loads(line)
    executor, details = item["reproducer"]["executor"], item["reproducer"]["details"]
    if executor.lower().startswith("cache"):
        hits.append(item["identity"])  # what-ran shows no properties for a hit; step 2 compares its digest
        continue
    assert executor.lower().startswith("re"), ("not executed on RE", item["identity"], executor)
    image = details["platform_properties"].get("sb.worker_image")
    assert image == pin, ("an action without the pin", item["identity"], image)
    seen[re.match(r"\S+?:(\S+) ", item["identity"]).group(1)] += 1
for target in ["lib", "lib_facts", "lib_test", "lib_test_results"] + closures:
    assert seen[target] > 0, ("no action of", target, "ran on RE", dict(seen))
judges = sum(seen[name] for name in closures)
print("  %d actions ran on RE, every one with sb.worker_image %s: %d of the %d judge closures, %s; %d cache hits" % (
    sum(seen.values()), pin, judges, len(closures),
    ", ".join("%s %d" % item for item in sorted(seen.items()) if item[0] not in closures), len(hits)))
PY

begin "a copy of the project without the pin (its own daemon): every one of those actions has another digest"
mkdir -p "$proj"
git ls-files -z | tar --null -T - -cf - | tar -xf - -C "$proj" || fail "$CUR: copy the project"
cp -R "$scratch" "$proj/selftest/"
set_pin "$proj/.buckconfig" ""
[ -z "$(pin_of "$proj/.buckconfig")" ] || fail "$CUR: the copy still pins an image"
in_proj build "${targets[@]}" 2>&1 | strip_ansi > "$out/unpinned.log"
[ "${PIPESTATUS[0]}" = 0 ] || fail "$CUR: build" "$out/unpinned.log"
(cd "$proj" && ran "$out/unpinned.json")
python3 -I - "$out/pinned.json" "$out/unpinned.json" "$pin" <<'PY' || fail "$CUR"
import json, re, sys
local = []
def digests(path, image):
    found = {}
    for line in open(path):
        if line.strip():
            item = json.loads(line)
            executor, details = item["reproducer"]["executor"].lower(), item["reproducer"]["details"]
            if not executor.startswith(("re", "cache")):
                local.append("%s %s" % (executor, item["identity"]))
                continue
            if executor.startswith("re"):
                assert details["platform_properties"].get("sb.worker_image") == image, (item["identity"], details)
            found[re.sub(r"#[0-9a-f]+\)", ")", item["identity"])] = details["digest"]
    return found
pinned = digests(sys.argv[1], sys.argv[3])
assert not local, local
unpinned = digests(sys.argv[2], None)
if local:
    print("  local actions of the copy, not keyed by a platform: %s" % "; ".join(sorted(local)))
missing = sorted(set(pinned) - set(unpinned))
assert not missing, ("actions the copy did not run", missing[:5])
same = sorted(key for key in pinned if pinned[key] == unpinned[key])
assert not same, ("same digest with and without the pin", same[:5])
key = next(key for key in sorted(pinned) if "judge_layering" in key)
print("  all %d actions have another digest without the pin; e.g. %s: %s -> %s" % (len(pinned), key, pinned[key], unpinned[key]))
PY
in_proj kill > /dev/null 2>&1

begin "the copy pinned to an image no worker runs ($OTHER): the judge's action gets a third digest and never runs"
set_pin "$proj/.buckconfig" "$OTHER"
[ "$(pin_of "$proj/.buckconfig")" = "$OTHER" ] || fail "$CUR: the copy does not pin $OTHER"
# 15 s: from the command's start the action reaches the RE queue in under 1 s with a cold daemon (measured), so the
# wait is about 20 times that; the build must still be running when the time limit stops it (exit 124).
(cd "$proj" && timeout 15 "${B[@]}" build "$lib:judge_layering") 2>&1 | strip_ansi > "$out/other.log"
code="${PIPESTATUS[0]}"
[ "$code" = 124 ] || fail "$CUR: the build ended by itself (exit $code), it did not wait on the queue" "$out/other.log"
# A queued action has no command in `what-ran`; its digest is in the event log, on the RE queue stage. judge_layering's
# import action is the only remote action of this build (its closure manifest and links are local writes).
(cd "$proj" && "${B[@]}" log show > "$out/other.events" 2> "$out/ran.err") || fail "$CUR: log show" "$out/ran.err"
in_proj kill > /dev/null 2>&1
python3 -I - "$out/pinned.json" "$out/unpinned.json" "$out/other.events" "$OTHER" <<'PY' || fail "$CUR"
import json, sys
def layering(path):
    found = [json.loads(line) for line in open(path) if line.strip()]
    found = [item for item in found if "rigor_py_imports judge_layering)" in item["identity"]]
    assert len(found) == 1, (path, found)
    return found[0]["reproducer"]["details"]["digest"]
def queued(node, path=()):
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "action_digest" and value and path[-5:] == ("ExecutorStage", "stage", "Re", "stage", "Queue"):
                yield value
            yield from queued(value, path + (key,))
    elif isinstance(node, list):
        for value in node:
            yield from queued(value, path)
pinned, unpinned = layering(sys.argv[1]), layering(sys.argv[2])
other = {digest for line in open(sys.argv[3]) if line.strip() for digest in queued(json.loads(line))}
assert len(other) == 1, ("remote actions on the RE queue (none: it never reached the queue)", other)
other = other.pop()
assert len({pinned, unpinned, other}) == 3, (pinned, unpinned, other)
print("  judge_layering: %s (pinned), %s (no pin), %s (%s: queued, never run in the 15 s the build waited)" % (
    pinned, unpinned, other, sys.argv[4]))
PY

echo "elapsed ${SECONDS}s"
echo "ALL CHECKS PASSED ($step)"
