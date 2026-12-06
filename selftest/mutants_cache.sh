#!/usr/bin/env bash
# Self-test of the mutants gate's reuse (T121): the `mutant_run` actions are Buck2 actions, so a grade of unchanged
# modules must be answered by the RE action cache whatever the work dir, the module's position in the grading or the
# chunking; and a cache hit must give the same verdict as the run that filled it (the verdict is read from the cached
# action OUTPUT).
#   (a) the same head graded twice in two work dirs: ZERO mutant_run actions execute, every digest is identical;
#   (b) a head that changes one module (an independent one): only that module's mutant_run actions execute;
#   (c) a head with a surviving mutant, graded twice: the second grade executes nothing and reports the same survivors.
#   (d) a head that changes util, which only ANOTHER package's test links into core (//util:core_test lists //core:core):
#       only util's mutant_run actions execute. A module's mutants run against its own package's tests, so what a
#       foreign test links is no input of them (docs/grade.md, "Tests").
# Needs bash, git, jq and tools/buck2. Scratch lives under $TMPDIR (default /var/tmp), removed on exit
# (RIGOR_GRADE_KEEP=1 keeps it).
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
export TMPDIR="${TMPDIR:-/var/tmp}"
work="$(mktemp -d "$TMPDIR/rigor-mcache.XXXXXX")"
repo="$work/repo"

chains=()
cleanup() {
  local t
  if [ "${#chains[@]}" -gt 0 ]; then wait "${chains[@]}" 2> /dev/null; fi # the grades end before their work dirs go
  for t in "$work"/*/tree; do
    [ -f "$t/gate/tools/buck2" ] && (cd "$t" && bash gate/tools/buck2 kill >/dev/null 2>&1)
  done
  if [ "${RIGOR_GRADE_KEEP:-}" = 1 ]; then echo "kept $work"; else rm -rf "$work" 2>/dev/null || { chmod -R u+w "$work"; rm -rf "$work"; }; fi
}
trap cleanup EXIT
fail() { echo "FAIL: $1" >&2; exit 1; }

export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export GIT_AUTHOR_NAME=selftest GIT_AUTHOR_EMAIL=selftest@example.invalid
export GIT_COMMITTER_NAME=selftest GIT_COMMITTER_EMAIL=selftest@example.invalid

mkdir -p "$repo"
cp -r selftest/grade_product/. "$repo/"
# util's tests link core, so a change of core re-runs util's mutants; a third module that nothing else links is added
# for (b): the canary `new-module` has exactly that (//core:extra) and the policy gets its entry.
(cd "$repo" && bash "$root/canaries/new-module/edit.sh")
mkdir -p "$work/product"
cp products/selftest/product.toml products/selftest/policy.toml "$work/product/"
cp canaries/new-module/expected-tests.json "$work/product/expected-tests.json"
cat >> "$work/product/policy.toml" <<'EOT'

[module."//core:extra"]
impl = ["core/extra.c"]
allow = []
exports = ["extra_twice"]

[module."//core:extra_test"]
allow = []
exports = ["main"]
EOT
product="$work/product/product.toml"
printf '\n/* selftest nonce %s-%s */\n' "$(date +%s%N)" "$$" >> "$repo/core/core.c"   # the first grade really executes
git -C "$repo" init -q -b main
git -C "$repo" add -A
git -C "$repo" commit -q -m base
base="$(git -C "$repo" rev-parse HEAD)"
printf 'id = "selftest"\nallowed = ["core/**", "util/**", ".buckconfig", "extra/**", "third_party/**"]\n' > "$work/task.toml"

head_of() {  # head_of <name> <edit command run in the repo>: a commit on top of base
  git -C "$repo" checkout -q -f -B "case-$1" "$base"
  git -C "$repo" clean -q -fdx
  (cd "$repo" && eval "$2")
  git -C "$repo" add -A
  git -C "$repo" commit -q -m "$1"
  git -C "$repo" rev-parse HEAD
}

grade() {  # grade <name> <head>: its own work dir; the exit code is not judged here (c fails the mutants gate on purpose)
  gate/rigor grade --product-repo "$repo" --base "$base" --head "$2" --task "$work/task.toml" \
      --product "$product" --work "$work/$1" --out "$work/$1.verdict.json" > "$work/$1.log" 2>&1
  echo "  graded $1 (exit $?)"
}

tool() { bash selftest/tool.sh "$@"; }
# ran <name>: every mutant_run action of that grading, to $work/<name>.ran
ran() { tool ran "$work/$1/tree" > "$work/$1.ran" || fail "what ran in the grading $1?"; }
CACHED='(. != {} and all(.[]; .[0] == "Cache"))'
# executed_only FILE PART: actions of the module whose identity has PART were executed, and no other action was. There are others
executed_only() {
  tool holds --arg part "$2" '([keys[] | select(contains($part))] | length) as $own | [to_entries[] | select((.value | list | .[0] | text) != "Cache") | .key] as $executed
    | $own > 0 and $own < length and $executed != [] and ($executed | all(contains($part)))' "$1" || return 1
  jq -r --arg part "$2" '([keys[] | select(contains($part))] | length) as $own
    | "  executed \([.[] | select(.[0] != "Cache")] | length) of \($own) mutant_run actions with \($part), 0 of the \(length - $own) others"' "$1"
}

mutants_findings() { jq -S -c '.findings | sort | .[]' "$work/$1/results/mutants.json"; }  # the mutants gate's findings, canonical

# The heads first: this is the only writing to the product repo, and the grades clone it (`--no-local`) and only read it.
# (b) a change of the object code, not of a comment: a comment would give the same objects and every action would stay cached
# (a constant that is new every run, on a path the test does not take: without it a second run of this script would
# find the head's actions in the cache from the first run). (d) likewise.
salt=$((RANDOM * 32768 + RANDOM))
h_extra="$(head_of extra "sed -i 's/return a + a;/return a + a + (a > 1000000 ? $salt : 0);/' core/extra.c")"
git -C "$repo" diff --quiet "$base" "$h_extra" -- core/extra.c && fail "(b) the edit changed nothing"
h_weak="$(head_of weak "sed -i '/core_sign(0), 0/d' core/core_test.c")"
salt=$((RANDOM * 32768 + RANDOM))
h_util="$(head_of util "sed -i 's/ramp\[i\] = v;/ramp[i] = v + (count > 1000000 ? $salt : 0);/' util/util.c")"
git -C "$repo" diff --quiet "$base" "$h_util" -- util/util.c && fail "(d) the edit changed nothing"

# a1 fills the cache that a2, b and d are checked against; c2 is checked against c1's. After a1 these four chains are
# independent, so they run together (#584), each line of output kept in a file and printed in its old place.
chain_names=(a2 b c d)
chain_a2() { grade a2 "$base"; }
chain_b() { grade b "$h_extra"; }
chain_c() { grade c1 "$h_weak"; grade c2 "$h_weak"; }
chain_d() { grade d "$h_util"; }
grade a1 "$base" > "$work/chain-a1.out"
for name in "${chain_names[@]}"; do
  ( "chain_$name" ) > "$work/chain-$name.out" 2>&1 &
  chains+=($!)
done
for pid in "${chains[@]}"; do wait "$pid"; done
chains=()

# (a) same head, two work dirs
echo "[a] the same head in two work dirs"
cat "$work/chain-a1.out" "$work/chain-a2.out"
ran a1; ran a2
tool holds ".[1] | $CACHED" "$work/a1.ran" "$work/a2.ran" && tool holds 'map(map_values(.[1] | text)) | .[0] == .[1] and (.[0] | length) > 0' "$work/a1.ran" "$work/a2.ran" ||
  fail "(a) a repeat grade re-executed mutant_run actions, or their digests differ"
echo "  $(jq length "$work/a2.ran") mutant_run actions, 0 executed in the repeat, digests identical"

# (b) one module changes: only its mutant_run actions execute
echo "[b] a change to the independent module only"
cat "$work/chain-b.out"
ran b
executed_only "$work/b.ran" _core_extra_ || fail "(b) a mutant_run action of an unchanged module executed, or the changed module's did not"

# (c) a surviving mutant stays a survivor on a cache hit
echo "[c] a surviving mutant, graded twice"
cat "$work/chain-c.out"
ran c1; ran c2
tool holds "$CACHED" "$work/c2.ran" || fail "(c) the repeat grade executed mutant_run actions"
echo "  repeat: $(jq length "$work/c2.ran") mutant_run actions, all answered by the cache"
f1="$(mutants_findings c1)" && f2="$(mutants_findings c2)" && [ "$f1" = "$f2" ] && grep -q '"rule":"survived-mutant"' <<< "$f1" ||
  fail "(c) the cached grade did not report the same surviving mutants"
echo "  $(wc -l <<< "$f1") findings, identical on the cache hit, with survived-mutant"

# (d) util changes: core's mutants do not link it (only //util:core_test, a test of another package, does)
echo "[d] a change to a module that only another package's test links into core"
cat "$work/chain-d.out"
ran d
tool holds 'any(keys[]; contains("_core_core_"))' "$work/d.ran" && executed_only "$work/d.ran" _util_util_ ||
  fail "(d) a mutant_run action of core executed after a change to util, or util's did not"
echo "mutants cache selftest: PASS"
