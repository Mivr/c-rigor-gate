#!/usr/bin/env bash
# Self-test of the lane entry point (T123): `tools/mutants` builds the grade's own mutant actions, so after a lane
# measured a module the grade of the same head executes ZERO mutant_run actions for it, with identical verdicts.
#   (a) a head that changes the source of the independent module //core:extra (fresh code every run, so the lane
#       really executes): extra_twice subtracts and adds back a salt, so every mutant of the new code changes
#       extra_twice(4) and the module's own test kills it (every survivor is an error, #31):
#       `tools/mutants //core:extra` executes mutant actions, prints a table, exit 0, and writes nothing in the repo;
#   (b) `rigor grade` of the same head: every mutant_run action of //core:extra is answered by the cache, and its
#       report and verdict counts equal the lane's;
#   (c) a module that is not mutated is refused (exit 2).
# Needs bash, git, jq and tools/buck2. Scratch lives under $TMPDIR (default /var/tmp), removed on exit
# (RIGOR_GRADE_KEEP=1 keeps it).
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
export TMPDIR="${TMPDIR:-/var/tmp}"
work="$(mktemp -d "$TMPDIR/rigor-lane.XXXXXX")"
repo="$work/repo"

cleanup() {
  local t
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
# core and util are coupled (util's tests link core and core's mutants link what util's test links), so a third module
# that nothing else links is added: the canary `new-module` has exactly that (//core:extra) and the policy gets its entry.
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

salt=$((RANDOM * 32768 + RANDOM + 1))
git -C "$repo" show "$base:core/extra.c" > "$work/extra.base" || fail "no core/extra.c in the base"
h_extra="$(head_of extra "sed -i 's/return a + a;/return (a - $salt) + a + $salt;/' core/extra.c")"
cmp -s "$work/extra.base" "$repo/core/extra.c" && fail "the edit changed nothing"
git -C "$repo" rev-parse -q --verify "$h_extra^{commit}" > /dev/null || fail "the edited head is not a commit: $h_extra"
git -C "$repo" checkout -q -f "$h_extra"

echo "[a] the lane command on //core:extra"
status_before="$(git -C "$repo" status --porcelain --ignored)"
bash tools/mutants //core:extra --product "$product" --repo "$repo" --work "$work/lane" > "$work/lane.out" 2> "$work/lane.err"
code=$?
[ "$code" = 0 ] || { cat "$work/lane.out" "$work/lane.err" >&2; fail "(a) the lane command exited $code"; }
[ "$status_before" = "$(git -C "$repo" status --porcelain --ignored)" ] || fail "(a) the lane command changed the product checkout"
rows='^(killed-[a-z]+|survived|unviable|unrun|equivalent|duplicate)[[:space:]]'
grep -Eq "$rows" "$work/lane.out" && grep -Eq 'mutant actions: [1-9][0-9]* executed' "$work/lane.out" && grep -qF "verdict of //core:extra: PASS" "$work/lane.out" ||
  { cat "$work/lane.out" >&2; fail "(a) no mutant table, no executed actions or no PASS"; }
echo "  $(grep -Ec "$rows" "$work/lane.out") mutants listed, $(grep -Eo 'mutant actions: [0-9]+ executed' "$work/lane.out")"

echo "[b] the grade of the same head"
grade g "$h_extra"
ran g
tool holds '[to_entries[] | select(.key | contains("_core_extra_")) | .value[0]] | . != [] and all(. == "Cache")' "$work/g.ran" ||
  fail "(b) the grade executed a mutant_run action of //core:extra"
echo "  $(jq '[keys[] | select(contains("_core_extra_"))] | length' "$work/g.ran") mutant_run actions of //core:extra, 0 executed by the grade"
lane="$(echo "$work"/lane/mutants-reports/*.json)"
label="$(tool say '.label | select(contains("m_core_extra_"))' "$lane")" || fail "(b) not one report of //core:extra"
# a grade keeps no report. Its tree has it in the action cache
graded="$(tool made "$work/g/tree" linux_release "//grade/product${label#/}")" || fail "(b) the grade has no report of //core:extra"
tool holds '(.[0] | need("label")) == (.[1] | need("label"))' "$lane" "$graded" && cmp "$lane" "$graded" || fail "(b) the lane's report differs from the grade's"
# the rows of the table, counted by their first word, are the verdicts of the grade that are not 0
counted="$(awk '{ print $1 }' "$work/lane.out" | jq -R -s -c 'split("\n") | group_by(.) | map({(.[0]): length}) | add')"
tool holds --argjson counted "$counted" '.metadata.modules["//core:extra"].verdicts as $verdicts | ($verdicts | length) > 0
  and ($counted | with_entries(select(.key as $key | $verdicts | has($key)))) == ($verdicts | with_entries(select((.value | number) > 0)))' "$work/g/results/mutants.json" ||
  fail "(b) the lane's verdicts differ from the grade's"
echo "  the report is byte-identical and the verdict counts are the grade's"

echo "[c] a module that is not mutated"
bash tools/mutants //core:nothing --product "$product" --repo "$repo" --work "$work/lane2" > "$work/c.out" 2> "$work/c.err"
[ "$?" = 2 ] || fail "(c) expected exit 2"
grep -q "not a mutated module" "$work/c.err" || fail "(c) no explanation"
echo "lane mutants cache selftest: PASS"
