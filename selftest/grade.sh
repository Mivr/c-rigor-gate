#!/usr/bin/env bash
# Self-test of `rigor grade` (T005): builds a throwaway product repo from selftest/grade_product,
# grades one clean change end to end (real clone, Buck2 on RE) cold, warm, hostile, uncached and with an internal error,
# plus the witness (T039) and test-author (T041) steps;
# the red changes are canaries now (T053), and
# the pack checks that each fails in exactly the gates that should catch it.
# Needs bash, git, jq, ssh-keygen and tools/buck2. Scratch lives under $TMPDIR
# (default /var/tmp) and is removed on exit (set RIGOR_GRADE_KEEP=1 to keep it).
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
export TMPDIR="${TMPDIR:-/var/tmp}"
work="$(realpath "$(mktemp -d "$TMPDIR/rigor-grade.XXXXXX")")"
repo="$work/repo"
rigor=(gate/rigor)
product=products/selftest/product.toml

kill_daemons() {
  local t
  for t in "$work"/*/tree "$work"/*/tree-witness; do
    [ -f "$t/gate/tools/buck2" ] && (cd "$t" && bash gate/tools/buck2 kill >/dev/null 2>&1)
  done
  return 0
}
cleanup() {
  if [ "${#tail_pids[@]}" -gt 0 ]; then wait "${tail_pids[@]}" 2> /dev/null; fi # the steps after the parallel ones end before their work dirs go
  kill_daemons
  if [ "${RIGOR_GRADE_KEEP:-}" = 1 ]; then echo "kept $work"; else rm -rf "$work" 2>/dev/null || { chmod -R u+w "$work"; rm -rf "$work"; }; fi
}
tail_pids=()
trap cleanup EXIT

step=0
tool() { bash selftest/tool.sh "$@"; }
fail() { echo "FAIL [$step]: $1" >&2; exit 1; }
now() { date +%s.%N; }
elapsed() { awk -v a="$1" -v b="$(now)" 'BEGIN { printf "%.1f", b - a }'; }

export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export GIT_AUTHOR_NAME=selftest GIT_AUTHOR_EMAIL=selftest@example.invalid
export GIT_COMMITTER_NAME=selftest GIT_COMMITTER_EMAIL=selftest@example.invalid

# ---------------------------------------------------------------------------------------
# The product repo. A fresh nonce in a comment makes the first (cold) grading really execute
# its actions; the same head graded again must then execute none.
# ---------------------------------------------------------------------------------------
mkdir -p "$repo"
cp -r selftest/grade_product/. "$repo/"
printf '\n/* selftest nonce %s-%s */\n' "$(date +%s%N)" "$$" >> "$repo/core/core.c"
git -C "$repo" init -q -b main
git -C "$repo" add -A
git -C "$repo" commit -q -m base
base="$(git -C "$repo" rev-parse HEAD)"

cat > "$work/task.toml" <<'EOF'
id = "selftest"
allowed = ["core/**", "util/**", ".buckconfig", "extra/**", "third_party/**"]
EOF

# ---------------------------------------------------------------------------------------
# Edits: each runs inside $repo on top of base and changes one thing.
# ---------------------------------------------------------------------------------------
edit_clean() { printf '\n/* clean change */\n' >> core/core.c; }

# ---------------------------------------------------------------------------------------
# check_verdict <verdict.json> <expected "gate:rule" list, comma separated or empty> <exit code> [work dir]
# Each expected failing gate must carry the named finding rule; any other FAIL or NOT_RUN is wrong.
# ---------------------------------------------------------------------------------------
check_verdict() {
  local path="$1" expected="$2" code="$3" results="${4:-}/results" token
  say_gates "$path" || return 1
  # A failed build means there are no results or facts to judge: those gates are NOT_RUN (still a failure).
  # Mutation testing and fuzzing need a clean tree and green tests: they are NOT_RUN after any of these failed.
  tool holds --arg expected "$expected" --argjson code "$code" '
    ([$expected | splits(",") | select(. != "") | split(":")[0]] | unique) as $red
    | ([if any($red[]; . == "build") then "tests-release", "tests-san", "tests-msan", "tests-tsan", "semantic-suppressions", "symbols", "structure",
          "mode-divergence", "catalog", "applicability" else empty end,
        if any($red[]; IN("assemble", "buckfiles", "build", "tests-release", "tests-san")) then "mutants", "fuzz", "sim", "oracle" else empty end] | sort) as $not_run
    | {code: (if $red == [] then 0 else 1 end), red: $red, not_run: $not_run, pass: ($red == [])} as $want
    | .core | [.gates | list[]] as $gates
    | {code: $code, red: ([$gates[] | select(.status == "FAIL") | .id] | sort), not_run: ([$gates[] | select(.status == "NOT_RUN") | .id] | sort),
       pass: (need("overall") == "PASS")} as $got
    | if $got == $want and $gates != [] then true else {wanted: $want, got: $got} end' "$path" || return 1
  for token in ${expected//,/ }; do
    tool holds --arg rule "${token#*:}" '[.findings | list[] | need("rule")] | if any(. == $rule) then true else {wanted: $rule, got: .} end' \
      "$results/${token%%:*}.json" || return 1
  done
}
say_gates() { # say_gates <verdict.json>: the status of each gate
  tool say '.core | "  " + ([.gates | list[] | "\(.id | text)=\(.status | text)"] | join(" ")) + "  overall=" + need("overall")' "$1"
}
stopped() { # stopped <verdict.json>: an error before the build is a FAIL verdict of the contract
  say_gates "$1" && tool holds '.core | need("overall") == "FAIL" and ([.gates | list[] | {(.id): .status}] | add | .contract == "FAIL" and .build == "NOT_RUN")' "$1"
}

# find_daemons <dir>: the processes whose working directory is <dir> or below. The search itself works in $work and must find itself there.
find_daemons() {
  local found own
  found="$(cd "$work" && echo "/proc/$BASHPID/cwd $work" && exec find /proc/[0-9]*/cwd -maxdepth 0 \( -lname "$work" -o -lname "$1" -o -lname "$1/*" \) -printf '%p %l\n' 2> /dev/null)"
  own="${found%%$'\n'*}"
  [[ "${found#"$own"}"$'\n' = *$'\n'"$own"$'\n'* ]] || { echo "the search for processes does not work"; return; }
  grep -v " $work\$" <<< "$found"
}

# run_case <name> <expected failing gates> [extra rigor args]; sets $verdict, $secs
run_case() {
  local name="$1" expected="$2" head code started; shift 2
  step=$((step + 1))
  echo "[$step] $name"
  git -C "$repo" checkout -q -f -B "case-$name" "$base"
  git -C "$repo" clean -q -fdx
  (cd "$repo" && "edit_${name//-/_}")
  git -C "$repo" add -A
  git -C "$repo" commit -q -m "$name"
  head="$(git -C "$repo" rev-parse HEAD)"
  verdict="$work/$name.verdict.json"
  started="$(now)"
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$head" --task "$work/task.toml" \
      --product "$product" --work "$work/$name" --out "$verdict" "$@" > "$work/$name.log" 2>&1
  code=$?
  secs="$(elapsed "$started")"
  echo "  exit $code, ${secs}s"
  check_verdict "$verdict" "$expected" "$code" "$work/$name" || { tail -n 30 "$work/$name.log" >&2; fail "$name"; }
  [ -z "$(find_daemons "$work/$name")" ] || fail "$name: a process is still running in the grading tree"
  last_head="$head"
}

jget() { local file="$1" path; shift; printf -v path '["%s"]' "$@"; tool say ".$path" "$file"; }

# 1. clean change, cold (fresh nonce: everything executes). The other steps need its result (cache, core_sha256).
run_case clean "" ; cold_secs="$secs"
cold_verdict="$verdict"
exec_cold="$(jget "$cold_verdict" metadata gate_metadata build executed_actions)"
[ "$exec_cold" -gt 0 ] || fail "cold run executed no actions: the nonce did not reach the build"
sha_cold="$(jget "$cold_verdict" core_sha256)" || fail "cold: no core_sha256"
# #363: the verdict binds the worker image the gate pins, and the grading tree's .buckconfig pinned it for Buck2.
pin="$(tool pin .buckconfig)" && [ "$(tool pin "$work/clean/tree/.buckconfig")" = "$pin" ] && [ "sha256:$(jget "$cold_verdict" core inputs worker_image_sha256)" = "$pin" ] \
  && [ "$(jget "$work/clean/results/assemble.json" metadata worker_image)" = "$pin" ] \
  || fail "cold: the worker image is not bound"
echo "  worker_image_sha256 ${pin#sha256:} (the gate's pin, in the tree's .buckconfig)"
tool say '[.metadata.gate_metadata.mutants.modules | to_entries[] | "  mutants \(.key): total \(.value.total), \(.value.verdicts | with_entries(select(.value != 0)))"] | join("\n")' "$cold_verdict" \
  && tool holds '.metadata.gate_metadata.mutants | (.modules | keys == ["//core:core", "//util:util"] and (.["//core:core"] | (.total | number) > 0 and need("survivors") == []))
    and (.targets | keys) == (.modules | keys) and (.executed_actions | number) > 0' "$cold_verdict" || fail "cold: the mutants gate did not mutate the modules it should"
for gate in structure mode-divergence tests-msan; do
  [ "$(jget "$cold_verdict" metadata gate_metadata "$gate" executed_actions)" -gt 0 ] \
    || fail "cold run executed no $gate actions: the nonce did not reach them"
done
# T138: tests-msan builds and judges every test of the selftest product; it has no threaded test, so tests-tsan builds nothing.
cold="$work/clean/results"
tool holds '. as [$msan, $tsan] | $msan.status == "PASS" and $tsan.status == "PASS"
  and ($msan.metadata | .mode == "msan" and .expected_count == 5 and (.targets | length) == 3 and (.executed_actions | number) > 0 and .exit_code == 0)
  and [$tsan.findings | list[] | .rule] == ["no-threaded-tests"] and ($tsan.metadata | type == "object" and (has("executed_actions") | not))' \
  "$cold/tests-msan.json" "$cold/tests-tsan.json" \
  && tool say --arg cold "$cold_secs" 'def ran: "\(.executed_actions | number) executed + \(.cached_actions | number) cached actions"; map(.metadata) as [$modes, $msan, $tsan]
    | "  mode-divergence cold: \($modes | ran), \($modes.seconds | number)s; of them the msan twins: \($modes.msan | ran), the tsan twins: \($modes.tsan | ran)\n"
    + "  cold cost of the two gates: tests-msan \($msan | ran), \($msan.seconds | number)s; tests-tsan 0 actions, \($tsan.seconds | number)s (cold grade \($cold)s)"' \
    "$cold/mode-divergence.json" "$cold/tests-msan.json" "$cold/tests-tsan.json" || fail "cold: tests-msan or tests-tsan"

# ---------------------------------------------------------------------------------------
# Witness steps (T039). A test-surface change (a comment in core_test.c) puts //core:core in the witness
# scope. The commits are made here, one after the other (they share $repo); the gradings run in parallel below.
# Witness bundles are made from the commits: `bundle-base` is core.c of $base,
# `bundle-strong` the same plus a comment (a different file with the same behaviour), `bundle-head` the
# witness the head itself would give (identical to the head).
# Red witness cases (a witness that fails a test, a witness survivor, no bundle entry) are canaries (T040).
# ---------------------------------------------------------------------------------------
make_bundle() {  # make_bundle <commit> <out dir>: the bundle of the commit's core/core.c
  mkdir -p "$2/files/core" && git -C "$repo" show "$1:core/core.c" > "$2/files/core/core.c" && chmod 644 "$2/files/core/core.c" || fail "no core/core.c in $1"
  printf '%s\n' 'product = "selftest"' '' '[module."//core:core"]' 'origin = "from-commit"' "written_against = \"$1\"" > "$2/witness.toml"
}
make_bundle "$base" "$work/bundle-base"
cp -r "$work/bundle-base" "$work/bundle-strong"
printf '\n/* witness: the same behaviour, another file */\n' >> "$work/bundle-strong/files/core/core.c"
git -C "$repo" checkout -q -f -B case-witness-tests "$base"
git -C "$repo" clean -q -fdx
printf '\n/* test-surface change %s */\n' "$$" >> "$repo/core/core_test.c"
git -C "$repo" add -A
git -C "$repo" commit -q -m witness-tests
witness_head="$(git -C "$repo" rev-parse HEAD)"
make_bundle "$witness_head" "$work/bundle-head"

# ---------------------------------------------------------------------------------------
# Test-author steps (T041, P002 Q2): role test-author, a head that adds core_pos (1 if value > 0, else 0) with a
# stub and a strong new test `core/pos`, graded against `bundle-ta` (core.c of $base plus the correct core_pos).
# The gate-owned inputs are a scratch copy of products/selftest, as a test author's own acceptance uses (P002 Q1):
# `ta-inputs` adds the new id to expected-tests.json with the old list as expected-tests.previous.json,
# `ta-inputs-old` has no new id. The scratch policy exports core_pos and lets //core:core_test call strcmp.
#
# The new test also checks core_pos(order_ac()), where order_ac() is strcmp("a", "c"): -2 from the C library in
# release, -1 from the ASan interceptor in san (a mode artefact on purpose, invisible to `mode-divergence`). The
# correct core_pos gives 0 for both, so the witness passes in both modes; a stub that is wrong only at -1 passes
# on the stub in release only, one that is wrong only at -2 in san only.
# ---------------------------------------------------------------------------------------
cat > "$work/ta-task.toml" <<'EOF'
id = "selftest"
allowed = ["core/**", "util/**", ".buckconfig", "extra/**", "third_party/**"]
role = "test-author"
EOF
ta_inputs() {  # ta_inputs <dir> <expected-tests.json text>
  mkdir -p "$1"
  cp products/selftest/product.toml "$1/product.toml"
  sed -e 's/^exports = \["core_add", /exports = ["core_add", "core_pos", /' \
      -e '/^\[module."\/\/core:core_test"\]$/,/^allow = / s/^allow = \[\]$/allow = ["strcmp"]/' \
      products/selftest/policy.toml > "$1/policy.toml"
  grep -q '"core_pos"' "$1/policy.toml" && grep -q 'allow = \["strcmp"\]' "$1/policy.toml" \
    || fail "ta_inputs: the scratch policy edit did not apply"
  cp products/selftest/expected-tests.json "$1/expected-tests.previous.json"
  printf '%s\n' "$2" > "$1/expected-tests.json"
}
ta_inputs "$work/ta-inputs" '{"ids": ["core/add", "core/pos", "core/sign", "util/ramp", "util/sum", "utilcore/pair"]}'
ta_inputs "$work/ta-inputs-old" "$(cat products/selftest/expected-tests.json)"
mkdir -p "$work/ta-inputs-none"
cp "$work/ta-inputs/product.toml" "$work/ta-inputs/policy.toml" "$work/ta-inputs/expected-tests.json" "$work/ta-inputs-none/"

ta_pos() {  # ta_pos <body lines>: appends core_pos to core/core.c
  printf '\nint32_t core_pos(int32_t value) {\n%s\n}\n' "$1" >> core/core.c
}
ta_head() {  # ta_head <name> <core_pos body> [sign-stub]: the header, the new test and the stub; sets $ta_<name>
  local name="$1" body="$2" sign="${3:-}"
  git -C "$repo" checkout -q -f -B "case-ta-$name" "$base"
  git -C "$repo" clean -q -fdx
  (
    cd "$repo" || exit 1
    sed -i 's|^int32_t core_sign(int32_t value);$|&\nint32_t core_pos(int32_t value);|' core/core.h
    ta_pos "$body"
    if [ "$sign" = sign-stub ]; then
      sed -i '/^int32_t core_sign(int32_t value) {$/,/^}$/c\int32_t core_sign(int32_t value) {\n    (void)value;\n    return -12345;\n}' core/core.c
      grep -q 'return -12345;' core/core.c || exit 1
    fi
    sed -i 's|^#include "core.h"$|#include <string.h>\n\n&|' core/core_test.c
    sed -i 's|^CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })$|/* strcmp("a", "c"): -2 in release (C library), -1 in san (ASan interceptor). */\nstatic int order_ac(void) {\n    char a[2] = {(char)core_add(97, 0), 0};\n    char c[2] = {(char)core_add(99, 0), 0};\n    return strcmp(a, c);\n}\n\nstatic void t_pos(ctest_t *t) {\n    CHECK_EQ_I64(t, core_pos(1), 1);\n    CHECK_EQ_I64(t, core_pos(9), 1);\n    CHECK_EQ_I64(t, core_pos(0), 0);\n    CHECK_EQ_I64(t, core_pos(-7), 0);\n    CHECK_EQ_I64(t, core_pos(order_ac()), 0);\n}\n\nCTEST_SUITE("core", { "add", t_add }, { "pos", t_pos }, { "sign", t_sign })|' core/core_test.c
    grep -q '{ "pos", t_pos }' core/core_test.c && grep -q 'int32_t core_pos(int32_t value);' core/core.h || exit 1
  ) || fail "ta_head $name: the edit did not apply"
  git -C "$repo" add -A
  git -C "$repo" commit -q -m "ta-$name"
  printf -v "ta_${name//-/_}" '%s' "$(git -C "$repo" rev-parse HEAD)"
}
# The witness: core.c of $base plus the correct core_pos, as a bundle (never committed to a graded head).
git -C "$repo" checkout -q -f -B case-ta-witness "$base"
(cd "$repo" && ta_pos '    if (value > 0) {
        return 1;
    }
    return 0;')
git -C "$repo" commit -q -am ta-witness
make_bundle "$(git -C "$repo" rev-parse HEAD)" "$work/bundle-ta"
sentinel='    (void)value;
    return -12345;'
ta_head green "$sentinel"
ta_head release-pass '    if (value == -1) {
        return 1;
    }
    return value > 0 ? 1 : 0;'
ta_head san-pass '    if (value == -2) {
        return 1;
    }
    return value > 0 ? 1 : 0;'
ta_head timeout '    (void)value;
    for (;;) {
    }'
ta_head a018 "$sentinel" sign-stub

# Red property step (T069): the clean module plus an exported function the policy does not list. The policy is the
# product's own (clean exports only; steps that add a symbol grade against a scratch policy, as ta_inputs does),
# so `symbols` must report unexpected-export. The function goes into core_test.c (its module lists `main` only):
# an untested function in core.c would also fail `mutants`, and one in core.h is a test-surface change either way,
# so the grading carries bundle-base (the witness passes: the function is independent of core.c).
git -C "$repo" checkout -q -f -B case-extra-export "$base"
git -C "$repo" clean -q -fdx
(
  cd "$repo" || exit 1
  printf '\nvoid test_extra(void);\nvoid test_extra(void) {\n}\n' >> core/core_test.c
  grep -q 'void test_extra(void) {' core/core_test.c || exit 1
) || fail "extra-export: the edit did not apply"
git -C "$repo" add -A
git -C "$repo" commit -q -m extra-export
extra_export_head="$(git -C "$repo" rev-parse HEAD)"

# grade_ta <name> <head> <inputs dir> <expected "gate:rule" list>: a test-author grading against bundle-ta
grade_ta() {
  local name="$1" head="$2" inputs="$3" expected="$4"
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$head" --task "$work/ta-task.toml" \
      --product "$inputs/product.toml" --work "$work/$name" --out "$work/$name.verdict.json" \
      --witness "$work/bundle-ta" > "$work/$name.log" 2>&1
  local code=$?
  check_verdict "$work/$name.verdict.json" "$expected" "$code" "$work/$name" || { tail -n 30 "$work/$name.log" >&2; return 1; }
  [ -z "$(find_daemons "$work/$name")" ] || { echo "$name: a process is still running" >&2; return 1; }
}
# ta_check <name> <filter>: the filter holds for the metadata `m` and the result files `r(gate)`; `rules(gate; severity)` are [rule, id, mode] of the findings
ta_check() {
  jq -s '{m: (.[0].metadata.gate_metadata), r: (.[1:] | INDEX(.gate))}' "$work/$1.verdict.json" "$work/$1/results/"*.json > "$work/$1.all.json" || return 1
  tool say '.m["tests-stub"] | "  tests-stub: new \(.new_ids), fail kinds release \(.fail_kinds.release | with_entries(select(.value != 0))), san \(.fail_kinds.san | with_entries(select(.value != 0)))"' "$work/$1.all.json" \
    && tool holds 'def r($gate): .r | need($gate); def m($gate): .m | need($gate);
    def rules($gate; $severity): [r($gate) | .findings | list[] | select(need("severity") == $severity) | [.rule, .id, .mode]] | sort;
    '"$2" "$work/$1.all.json"
}

# grade_witness <name> <head> <bundle dir or "-" for none> [extra rigor args]: a grading that must pass
grade_witness() {
  local name="$1" head="$2" bundle="$3" args=(); shift 3
  [ "$bundle" = "-" ] || args=(--witness "$bundle")
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$head" --task "$work/task.toml" \
      --product "$product" --work "$work/$name" --out "$work/$name.verdict.json" "${args[@]}" "$@" \
      > "$work/$name.log" 2>&1
  local code=$?
  check_verdict "$work/$name.verdict.json" "" "$code" "$work/$name" || { tail -n 30 "$work/$name.log" >&2; return 1; }
  [ -z "$(find_daemons "$work/$name")" ] || { echo "$name: a process is still running" >&2; return 1; }
}

# Steps that depend on nothing but the cold run run in parallel, each in its own work subdir (and so its
# own Buck2 daemon). Each writes its transcript to $work/<name>.out; they are printed in order afterwards.

step_warm() {  # same head in a fresh work dir: nothing executes; the verdict is signed
  local started code gate n
  ssh-keygen -q -t ed25519 -N "" -C selftest -f "$work/key" >/dev/null || fail "warm: ssh-keygen"
  started="$(now)"
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$last_head" --task "$work/task.toml" \
      --product "$product" --work "$work/warm" --out "$work/warm.verdict.json" --sign-key "$work/key" \
      > "$work/warm.log" 2>&1
  code=$?
  echo "  exit $code, $(elapsed "$started")s"
  check_verdict "$work/warm.verdict.json" "" "$code" || { tail -n 30 "$work/warm.log" >&2; fail "warm"; }
  echo "  build actions executed: cold $exec_cold, warm $(jget "$work/warm.verdict.json" metadata gate_metadata build executed_actions)"
  for gate in build symbols mutants structure mode-divergence tests-msan; do
    n="$(jget "$work/warm.verdict.json" metadata gate_metadata "$gate" executed_actions)"
    [ "$n" = 0 ] || fail "warm run executed $n $gate actions"
  done
  [ "$(jget "$work/warm.verdict.json" metadata gate_metadata tests-msan cached_actions)" -gt 0 ] \
    || fail "warm run: tests-msan found nothing in the cache"
  grep -q '"no-threaded-tests"' "$work/warm/results/tests-tsan.json" || fail "warm run: tests-tsan did not pass as no-threaded-tests"
  echo "  tests-msan executed 0 actions, tests-tsan none"
  [ "$sha_cold" = "$(jget "$work/warm.verdict.json" core_sha256)" ] || fail "core_sha256 differs between two runs of the same inputs"
  echo "  core_sha256 identical: $sha_cold"
  ssh-keygen -Y check-novalidate -n c-rigor-gate-verdict -s "$work/warm.verdict.json.sig" < "$work/warm.verdict.json" >/dev/null 2>&1 \
    || fail "verdict.json.sig does not verify"
  ssh-keygen -Y check-novalidate -n c-rigor-gate -s "$work/warm.verdict.json.sig" < "$work/warm.verdict.json" >/dev/null 2>&1 \
    && fail "verdict signature verifies under the wrong namespace"
  echo "  signature verifies (namespace c-rigor-gate-verdict only)"
}

step_tier() {  # T137: tier merge is bound into the verdict; since #31 it mutates every module (the checks run after the parallel steps)
  local started code
  started="$(now)"
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$last_head" --task "$work/task.toml" \
      --product "$product" --work "$work/tier-merge" --out "$work/tier-merge.verdict.json" --tier merge \
      > "$work/tier-merge.log" 2>&1
  code=$?
  echo "  exit $code, $(elapsed "$started")s"
  check_verdict "$work/tier-merge.verdict.json" "" "$code" "$work/tier-merge" || { tail -n 30 "$work/tier-merge.log" >&2; fail "tier merge"; }
  [ -z "$(find_daemons "$work/tier-merge")" ] || fail "tier merge: a process is still running"
}

step_hostile() {  # the pipeline ignores the inherited environment, down to core_sha256
  local started code
  mkdir -p "$work/evil-home/.buckconfig.d"
  printf '[buck2_re_client]\n  engine_address = grpc://127.0.0.1:1\n  cas_address = grpc://127.0.0.1:1\n[build]\n  execution_platforms = evil//:nothing\n' > "$work/evil-home/.buckconfig.local"
  cp "$work/evil-home/.buckconfig.local" "$work/evil-home/.buckconfig.d/evil"
  started="$(now)"
  env HOME="$work/evil-home" XDG_CONFIG_HOME="$work/evil-home" BUCK2_BIN=/bin/false BUCK2_TEST=1 BUCK_LOG=debug \
      LD_PRELOAD=/nonexistent/evil.so LD_LIBRARY_PATH=/nonexistent SSH_AUTH_SOCK=/nonexistent \
      https_proxy=http://127.0.0.1:1 ALL_PROXY=http://127.0.0.1:1 \
      "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$last_head" --task "$work/task.toml" \
      --product "$product" --work "$work/hostile" --out "$work/hostile.verdict.json" > "$work/hostile.log" 2>&1
  code=$?
  echo "  exit $code, $(elapsed "$started")s"
  check_verdict "$work/hostile.verdict.json" "" "$code" "$work/hostile" || { tail -n 30 "$work/hostile.log" >&2; fail "hostile environment"; }
  [ "$(jget "$work/hostile.verdict.json" core_sha256)" = "$sha_cold" ] || fail "core_sha256 changed under a hostile environment"
  echo "  core_sha256 identical to the clean run"
  [ -z "$(find_daemons "$work/hostile")" ] || fail "hostile: a process is still running"
}

step_uncached() {  # every action really runs on a worker, and the verdict says so
  local started code
  started="$(now)"
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$last_head" --task "$work/task.toml" \
      --product "$product" --work "$work/uncached" --out "$work/uncached.verdict.json" --uncached \
      > "$work/uncached.log" 2>&1
  code=$?
  echo "  exit $code, $(elapsed "$started")s"
  check_verdict "$work/uncached.verdict.json" "" "$code" "$work/uncached" || { tail -n 30 "$work/uncached.log" >&2; fail "uncached"; }
  [ -z "$(find_daemons "$work/uncached")" ] || fail "uncached: a process is still running"
}

step_internal() {  # an internal error (unreadable contract) is exit 2 and a FAIL verdict
  local code
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$last_head" --task "$work/no-such-task.toml" \
      --product "$product" --work "$work/internal" --out "$work/internal.verdict.json" > "$work/internal.log" 2>&1
  code=$?
  [ "$code" = 2 ] || fail "internal-error: exit $code instead of 2"
  stopped "$work/internal.verdict.json" || fail "internal-error: verdict"
  [ -z "$(find_daemons "$work/internal")" ] || fail "internal-error: a process is still running"
}

step_witness_na() {  # a pure impl change with a bundle: the witness gates are not applicable, nothing extra runs
  grade_witness witness-na "$last_head" "$work/bundle-base" || fail "witness-na"
  tool holds '(.core.inputs.witness_sha256 | text) != "" and (.metadata.gate_metadata | need("witness-tests").scope == [] and need("mutants-witness").modules == {}
    and all(need("witness-tests"), need("mutants-witness"); has("executed_actions") | not))' "$work/witness-na.verdict.json" || fail "witness-na: wrong witness gates"
  echo "  witness scope is empty: the witness gates ran no action"
}

step_witness_strong() {  # a test-surface change with a strong witness (another file, same behaviour)
  grade_witness witness-strong "$witness_head" "$work/bundle-strong" || fail "witness-strong"
  tool say '.metadata.gate_metadata | "  witness-tests: executed \(.["witness-tests"].executed_actions), cached \(.["witness-tests"].cached_actions); mutants-witness: executed \(.["mutants-witness"].executed_actions), cached \(.["mutants-witness"].cached_actions)"' "$work/witness-strong.verdict.json" \
    && tool holds '.metadata.gate_metadata | .["witness-tests"] as $tests | .["mutants-witness"] as $mutants
      | $tests.judged == ["//core:core"] and $tests.equals_head == false and ($tests.executed_actions | number) > 0 and ($mutants.executed_actions | number) > 0
        and ($mutants.modules["//core:core"] | (.total | number) > 0 and need("survivors") == [])' "$work/witness-strong.verdict.json" || fail "witness-strong: wrong witness gates"
}

step_witness_equal() {  # a witness identical to the head: its results are the head's, with zero actions (cold, then warm)
  local pass
  for pass in cold warm; do
    grade_witness "witness-equal-$pass" "$witness_head" "$work/bundle-head" || fail "witness-equal-$pass"
    tool say --arg pass "$pass" 'def ran: "executed \(.executed_actions | number) cached \(.cached_actions | number)"; .metadata.gate_metadata
        | "  \($pass): head build \(.build | ran); witness-tests \(.["witness-tests"] | ran); mutants-witness \(.["mutants-witness"] | ran)"' "$work/witness-equal-$pass.verdict.json" \
      && tool holds --arg pass "$pass" '.metadata.gate_metadata | .["witness-tests"] as $tests | .["mutants-witness"] as $mutants
        | all($tests, $mutants; .equals_head == true and .executed_actions == 0 and .cached_actions == 0) and ($mutants.modules["//core:core"].total | number) > 0
          and ($pass == "cold" or (.build.executed_actions == 0 and .mutants.executed_actions == 0))' "$work/witness-equal-$pass.verdict.json" \
      || fail "witness-equal-$pass: wrong witness gates"
  done
}

step_ta_green() {  # a stub head with a correct witness: the test-author grade passes
  grade_ta ta-green "$ta_green" "$work/ta-inputs" "" || fail "ta-green"
  ta_check ta-green 'm("tests-stub") as $stub | m("mutants-witness").modules["//core:core"] as $core
    | $stub.new_ids == ["core/pos"] and $stub.fail_kinds.release.check == 1 and $stub.fail_kinds.san.check == 1
      and [r("mutants").findings | list[] | .rule] == ["not-applicable"] and (m("witness-tests") | .judged == ["//core:core"] and .equals_head == false)
      and m("tests-release").statuses_judged == false and m("tests-san").statuses_judged == false
      and ($core.total | number) > 0 and ($core | need("survivors")) == []' \
    && tool say '"  witness mutants of //core:core: total \(.metadata.gate_metadata["mutants-witness"].modules["//core:core"].total), no survivor"' "$work/ta-green.verdict.json" || fail "ta-green: wrong gates"
}

step_ta_release_pass() {  # the new test passes on the stub in release (the stub is wrong only at -1, a san input)
  grade_ta ta-release-pass "$ta_release_pass" "$work/ta-inputs" "tests-stub:test-passes-on-stub" || fail "ta-release-pass"
  ta_check ta-release-pass 'rules("tests-stub"; "error") == [["test-passes-on-stub", "core/pos", "release"]] and m("tests-stub").fail_kinds.san.check == 1' || fail "ta-release-pass: wrong findings"
}

step_ta_san_pass() {  # the new test passes on the stub in san only (the stub is wrong only at -2, a release input)
  grade_ta ta-san-pass "$ta_san_pass" "$work/ta-inputs" "tests-stub:test-passes-on-stub" || fail "ta-san-pass"
  ta_check ta-san-pass 'rules("tests-stub"; "error") == [["test-passes-on-stub", "core/pos", "san"]] and m("tests-stub").fail_kinds.release.check == 1' || fail "ta-san-pass: wrong findings"
}

step_ta_timeout() {  # a stub that never returns: the new test still fails on it (timeout), info stub-timeout
  grade_ta ta-timeout "$ta_timeout" "$work/ta-inputs" "" || fail "ta-timeout"
  ta_check ta-timeout 'rules("tests-stub"; "info") == [["stub-timeout", "core/pos", "release"], ["stub-timeout", "core/pos", "san"]]
    and (m("tests-stub").fail_kinds | .release.timeout == 1 and .san.timeout == 1)' || fail "ta-timeout: wrong findings"
}

step_ta_no_new() {  # the same stub head, but the expected list gains no id: no-new-tests (core/pos is only unexpected)
  grade_ta ta-no-new "$ta_green" "$work/ta-inputs-old" "tests-stub:no-new-tests" || fail "ta-no-new"
  ta_check ta-no-new 'rules("tests-stub"; "error") == [["no-new-tests", null, null]]
    and ([rules("tests-release"; "error"), rules("tests-san"; "error")] == [[], []])
    and ([r("tests-release", "tests-san") | [.findings | list[] | [.rule, .id, .status]]] == [[["unexpected-test", "core/pos", "fail"]], [["unexpected-test", "core/pos", "fail"]]])' || fail "ta-no-new: wrong findings"
}

step_ta_a018() {  # A018 shape: core_sign is stubbed too, so the old core/sign fails on the head; the witness passes it
  grade_ta ta-a018 "$ta_a018" "$work/ta-inputs" "" || fail "ta-a018"
  local mode files
  for mode in release san; do
    files="$(tool made "$work/ta-a018/tree" "linux_$mode" product//core:core_test_results product//util:util_test_results product//util:core_test_results)" || fail "ta-a018: no results of $mode"
    [ "$(xargs cat <<< "$files" | jq -s -c '[.[] | select(.id == "core/sign") | .status]')" = '["fail"]' ] || fail "ta-a018: core/sign does not fail once in $mode"
  done
  ta_check ta-a018 '([rules("tests-release"; "error"), rules("tests-san"; "error")] == [[], []]) and m("tests-stub").new_ids == ["core/pos"] and m("witness-tests").equals_head == false
    and ([r("tests-release", "tests-san") | .metadata.result_files | list | length] == [3, 3])' \
    && echo "  core/sign fails on the head in both modes; tests-release, tests-san and witness-tests pass" || fail "ta-a018: wrong findings"
}

step_ta_no_previous() {  # role test-author without expected-tests.previous.json: exit 2 before any build
  local code
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$ta_green" --task "$work/ta-task.toml" \
      --product "$work/ta-inputs-none/product.toml" --work "$work/ta-no-previous" \
      --out "$work/ta-no-previous.verdict.json" --witness "$work/bundle-ta" > "$work/ta-no-previous.log" 2>&1
  code=$?
  [ "$code" = 2 ] || fail "ta-no-previous: exit $code instead of 2"
  grep -q 'expected-tests.previous.json' "$work/ta-no-previous.log" || fail "ta-no-previous: no reason in the log"
  stopped "$work/ta-no-previous.verdict.json" || fail "ta-no-previous: verdict"
  [ -z "$(find_daemons "$work/ta-no-previous")" ] || fail "ta-no-previous: a process is still running"
}

step_extra_export() {  # the clean policy lists exactly the clean exports: an unlisted one is unexpected-export
  local code
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$extra_export_head" --task "$work/task.toml" \
      --product "$product" --work "$work/extra-export" --out "$work/extra-export.verdict.json" \
      --witness "$work/bundle-base" \
      > "$work/extra-export.log" 2>&1
  code=$?
  check_verdict "$work/extra-export.verdict.json" "symbols:unexpected-export" "$code" "$work/extra-export" \
    || { tail -n 30 "$work/extra-export.log" >&2; fail "extra-export"; }
  tool errors .rule "$work/extra-export/results/symbols.json" unexpected-export || fail "extra-export: wrong findings"
  [ -z "$(find_daemons "$work/extra-export")" ] || fail "extra-export: a process is still running"
}

# ---------------------------------------------------------------------------------------
# The fuzz gate (T129). `products/selftest/` has no fuzz target and `products/**` is not ours to extend, so the step
# below grades a product of its own: the selftest product plus `fz/` (a c_fuzz harness that calls //core:core), a
# gate-owned input directory made from the selftest one (layout, task contract and policy gain `fz`; `//core:core`
# must be fuzzed, with at least 20000 runs). The harness depends on core.c, which carries the run's nonce, so the
# cold grade really runs the fuzz action and the repeat grade must execute none.
# ---------------------------------------------------------------------------------------
fuzz_in="$work/fuzz-inputs"
mkdir -p "$fuzz_in"
cp products/selftest/product.toml products/selftest/policy.toml products/selftest/expected-tests.json "$fuzz_in/"
sed -i 's|include = \["core/\*\*",|include = ["core/**", "fz/**",|' "$fuzz_in/product.toml"
sed -i '/^exports = \["core_add", "core_sign"\]$/a fuzz = true\nfuzz_runs = 20000' "$fuzz_in/policy.toml"
sed 's|"core/\*\*",|"core/**", "fz/**",|' "$work/task.toml" > "$work/task-fuzz.toml"
cat >> "$fuzz_in/policy.toml" <<'EOF'

[module."//fz:core_fuzz"]
allow = []
exports = ["LLVMFuzzerTestOneInput"]
EOF
grep -q '"fz/\*\*"' "$fuzz_in/product.toml" && grep -q '^fuzz_runs = 20000$' "$fuzz_in/policy.toml" && grep -q '"fz/\*\*"' "$work/task-fuzz.toml" \
  || fail "fuzz: the gate-owned inputs were not prepared"
git -C "$repo" checkout -q -f -B case-fuzz "$base"
git -C "$repo" clean -q -fdx
mkdir -p "$repo/fz"
cat > "$repo/fz/BUCK" <<'EOF'
load("@gate//rules:c.bzl", "c_fuzz")

c_fuzz(name = "core_fuzz", srcs = ["core_fuzz.c"], deps = ["//core:core"])
EOF
cat > "$repo/fz/core_fuzz.c" <<'EOF'
#include <stddef.h>
#include <stdint.h>

#include "core/core.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* Adds the input bytes in pairs; the sum is only kept so that the calls stay. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    size_t i;
    int total = 0;
    for (i = 0; i + 1U < size; i += 2U) {
        total += core_add(data[i], data[i + 1U]);
    }
    return total == -1 ? -1 : 0;
}
EOF
git -C "$repo" add -A
git -C "$repo" commit -q -m "fuzz target"
fuzz_head="$(git -C "$repo" rev-parse HEAD)"

# T135: a graded c_fuzz target with a corpus and a budget. Four more heads on top of the fuzz one (the same harness):
# the corpus holds the input of the gate-owned `fuzz-regressions.json` (PASS, replayed), that input removed from the corpus
# (fuzz-regression-missing), a harness that crashes on it (fuzz-crash in phase replay) and `runs` below the policy (fuzz-short, with the info fuzz-budget-declared).
mkdir -p "$work/fuzz-reg-inputs"
cp "$fuzz_in/product.toml" "$fuzz_in/policy.toml" "$fuzz_in/expected-tests.json" "$work/fuzz-reg-inputs/"
fuzz_head_of() {  # fuzz_head_of <branch> <c_fuzz extra args> <files to write: seed regress>: a commit on top of $fuzz_head; sets $made
  git -C "$repo" checkout -q -f -B "$1" "$fuzz_head"
  git -C "$repo" clean -q -fdx
  mkdir -p "$repo/fz/corpus"
  case "$3" in *seed*) printf 'SEED\001' > "$repo/fz/corpus/seed";; esac
  case "$3" in *regress*) printf 'BOOM\007' > "$repo/fz/corpus/regress";; esac
  printf '%s\n' 'load("@gate//rules:c.bzl", "c_fuzz")' '' "c_fuzz(name = \"core_fuzz\", srcs = [\"core_fuzz.c\"], deps = [\"//core:core\"]$2)" > "$repo/fz/BUCK"
  git -C "$repo" add -A
  git -C "$repo" commit -q -m "fuzz corpus case $1"
  made="$(git -C "$repo" rev-parse HEAD)"
}
regress_sha="$(printf 'BOOM\007' | sha256sum | cut -d' ' -f1)"
printf '{"//fz:core_fuzz": ["%s"]}\n' "$regress_sha" > "$work/fuzz-reg-inputs/fuzz-regressions.json"
both=', corpus = ["corpus/seed", "corpus/regress"]'
fuzz_head_of case-fuzz-corpus "$both" "seed regress"; corpus_head="$made"
fuzz_head_of case-fuzz-dropped ', corpus = ["corpus/seed"]' "seed"; dropped_head="$made"
# The crash head: the harness reads a 4-byte table at the index in byte 4 of an input that starts with 'B'.
fuzz_head_of case-fuzz-crash "$both" "seed regress"
sed -i 's|^    return total == -1 ? -1 : 0;|    if (size == 5U \&\& data[0] == 66) {\n        total += table[data[4]];\n    }\n&|; s|^int LLVMFuzzerTestOneInput(const uint8_t \*data, size_t size)$|static const uint8_t table[4] = {1, 2, 3, 4};\n\n&|' "$repo/fz/core_fuzz.c"
git -C "$repo" commit -q -a -m "fuzz corpus case crash: the harness reads out of bounds"
crash_head="$(git -C "$repo" rev-parse HEAD)"
fuzz_head_of case-fuzz-budget ', runs = 10000' ""; budget_head="$made"
git -C "$repo" cat-file -e "$corpus_head" && git -C "$repo" cat-file -e "$dropped_head" && git -C "$repo" cat-file -e "$crash_head" \
  && grep -q "total += table" <(git -C "$repo" show "$crash_head:fz/core_fuzz.c") || fail "fuzz corpus: the heads were not prepared"

grade_fuzz() {  # grade_fuzz <work name> [head [inputs dir [expected tokens]]]: the fuzz product at tier merge (#472: nightly fuzzes ten times longer); sets $code
  local head="${2:-$fuzz_head}" inputs="${3:-$fuzz_in}"
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$head" --task "$work/task-fuzz.toml" \
      --product "$inputs/product.toml" --work "$work/$1" --out "$work/$1.verdict.json" --tier merge > "$work/$1.log" 2>&1
  code=$?
  check_verdict "$work/$1.verdict.json" "${4:-}" "$code" "$work/$1" || { tail -n 30 "$work/$1.log" >&2; return 1; }
  [ -z "$(find_daemons "$work/$1")" ] || { echo "$1: a process is still running" >&2; return 1; }
}

step_fuzz() {  # a clean fuzz target: the gate passes and runs it; the same head again executes no fuzz action
  grade_fuzz fuzz-cold || fail "fuzz (cold)"
  tool say '.metadata as $m | $m.targets["//fz:core_fuzz"] as $t | "  fuzz: \(.status), executed \($m.executed_actions), cached \($m.cached_actions), runs_done \($t.runs_done), corpus \($t.corpus_files)"' "$work/fuzz-cold/results/fuzz.json" \
    && tool findings '[.rule, .severity] | join(" ")' "$work/fuzz-cold/results/fuzz.json" "fuzz-empty-corpus info" \
    && tool holds '.status == "PASS" and (.metadata | .required_modules == ["//core:core"] and (.targets | keys) == ["//fz:core_fuzz"]
      and (.targets["//fz:core_fuzz"] | (.runs_done | number) >= 20000 and .phase == "budget") and (.executed_actions | number) > 0)' "$work/fuzz-cold/results/fuzz.json" \
    || fail "fuzz: wrong result of the cold grade"
  grade_fuzz fuzz-warm || fail "fuzz (warm)"
  tool say '.metadata.gate_metadata.fuzz | "  fuzz repeat grade: executed \(.executed_actions), cached \(.cached_actions)"' "$work/fuzz-warm.verdict.json" \
    && tool holds '. as [$cold, $warm] | $warm.metadata.gate_metadata.fuzz as $fuzz | $fuzz.executed_actions == 0 and ($fuzz.cached_actions | number) > 0
      and ($fuzz | need("targets")) == $cold.metadata.gate_metadata.fuzz.targets and ($cold.core_sha256 | text) == $warm.core_sha256' \
      "$work/fuzz-cold.verdict.json" "$work/fuzz-warm.verdict.json" || fail "fuzz: the repeat grade ran fuzz actions"
}

step_fuzz_corpus() {  # T135: corpus and `runs` of a graded c_fuzz target, end to end through `rigor grade`
  local r="$work/fuzz-reg-inputs"
  grade_fuzz fuzzc-replayed "$corpus_head" "$r" || fail "fuzz corpus (replayed)"
  tool say '.metadata.targets["//fz:core_fuzz"] as $t | "  fuzz corpus: \(.status), corpus \($t.corpus_files), replayed \($t.replayed), phase \($t.phase)"' "$work/fuzzc-replayed/results/fuzz.json" \
    && tool errors . "$work/fuzzc-replayed/results/fuzz.json" && tool findings . "$work/fuzzc-replayed/results/fuzz.json" \
    && tool holds '.metadata.targets["//fz:core_fuzz"] | .corpus_files == 2 and .replayed == 2 and .phase == "budget" and (.runs_done | number) >= 20000' "$work/fuzzc-replayed/results/fuzz.json" \
    && tool holds '(.core.inputs.fuzz_regressions_sha256 | text) != ""' "$work/fuzzc-replayed.verdict.json" || fail "fuzz corpus: the regression input was not replayed"
  grade_fuzz fuzzc-dropped "$dropped_head" "$r" "fuzz:fuzz-regression-missing" || fail "fuzz corpus (dropped)"
  grade_fuzz fuzzc-crash "$crash_head" "$r" "fuzz:fuzz-crash" || fail "fuzz corpus (crash)"
  grade_fuzz fuzzc-budget "$budget_head" "$fuzz_in" "fuzz:fuzz-short" || fail "fuzz corpus (budget)"
  tool findings '"\(.rule) \(.phase)"' "$work/fuzzc-crash/results/fuzz.json" "fuzz-crash replay" \
    && tool findings .rule "$work/fuzzc-budget/results/fuzz.json" fuzz-budget-declared fuzz-empty-corpus fuzz-short || fail "fuzz corpus: wrong findings"
  echo "  fuzz corpus: crash in phase replay, a declared runs below the policy's demand is fuzz-short"
}

# The steps after the parallel ones need only the cold run as well: they start with the parallel steps, each writes its output to a file, and
# that output is printed in its place after the checks of the parallel steps (#506). Each sets the number of its step, so a FAIL names it.
# ---------------------------------------------------------------------------------------
# T073: the `toolchain` gate fails. No product can make it fail (selftest/canary/plan.jq exempts it
# from canary coverage because of this step). A scratch clone of
# the gate commit expects another llvm tree (`plant`) and grades the clean head --uncached. Nothing shared is written: the clone lives in $work, the
# fetch step only reads the action cache and the verify step is --no-remote-cache.
# ---------------------------------------------------------------------------------------
tail_mismatch() { # tail_mismatch STEP: the toolchain mismatch, as step STEP
  step=$1
mismatch_gate="$work/gate-mismatch"
root_status_before="$(git -C "$root" status --porcelain=v1 --untracked-files=no)"
# The exact commit this script runs from (also on a detached HEAD), copied (no hardlinks) into $work.
{ git init -q -b mismatch "$mismatch_gate" && git -C "$mismatch_gate" fetch -q --no-tags "$root" HEAD &&
  git -C "$mismatch_gate" reset -q --hard FETCH_HEAD; } || fail "toolchain mismatch: copy of the gate commit"
[ "$(git -C "$mismatch_gate" rev-parse HEAD)" = "$(git -C "$root" rev-parse HEAD)" ] || fail "toolchain mismatch: wrong commit"
# plant GATE TREE MEMBER: in this checkout the verifier expects another sha256 for the first file of TREE that ends in MEMBER, as if the action
# cache had answered with a changed tree. (A changed TREE.manifest itself already fails the unpacking.) Prints the file's path.
plant() {
  local dir="$1/toolchains" path
  path="$(sed -n "s|^[0-9a-f]\{64\}  \(.*$3\)\$|\1|p" "$dir/$2.manifest" | sed -n 1p)"
  [ -n "$path" ] && mkdir "$dir/planted" || return 1
  awk -v path="$path" '/^[0-9a-f]{64}  / && substr($0, 67) == path { $0 = (/^0/ ? "1" : "0") substr($0, 2) } { print }' "$dir/$2.manifest" > "$dir/planted/$2.manifest"
  sed -i "s|manifest = t + \".manifest\"|manifest = (\"planted/\" if t == \"$2\" else \"\") + t + \".manifest\"|" "$dir/BUCK"
  git -C "$1" add toolchains && git -C "$1" -c user.name=selftest -c user.email=selftest@invalid commit -q -m "selftest: another $2 tree" && echo "$path"
}
flipped="$(plant "$mismatch_gate" llvm "")" || fail "toolchain mismatch: plant"
started="$(now)"
mismatch=(grade --product-repo "$repo" --base "$base" --head "$last_head" --task "$work/task.toml" --product "$mismatch_gate/$product" --uncached)
# The command itself compiles its programs without the cache for an uncached grade. It refuses the toolchain there, before there is a grade.
"$mismatch_gate/gate/rigor" "${mismatch[@]}" --work "$work/toolchain-refused" --out "$work/toolchain-refused.verdict.json" > "$work/toolchain-refused.log" 2>&1
code=$?
[ "$code" = 2 ] && [ ! -e "$work/toolchain-refused.verdict.json" ] && grep -Fq "the tree is not the one of toolchains/planted/llvm.manifest:" "$work/toolchain-refused.log" \
  && grep -Fxq "changed: $flipped" "$work/toolchain-refused.log" || { tail -n 30 "$work/toolchain-refused.log" >&2; fail "toolchain mismatch: gate/rigor did not refuse it, exit $code"; }
# The driver has its own check. The programs come from the cache for this.
"$mismatch_gate/gate/rigor" verify --help > "$work/toolchain-programs.log" 2>&1
"$mismatch_gate/gate/programs/rigor" "${mismatch[@]}" --work "$work/toolchain-mismatch" --out "$work/toolchain-mismatch.verdict.json" > "$work/toolchain-mismatch.log" 2>&1
code=$?
echo "  exit $code, $(elapsed "$started")s, flipped: $flipped"
say_gates "$work/toolchain-mismatch.verdict.json" \
  && [ "$code" = 1 ] && tool holds '.core | (.gates | list | INDEX(.id) | map_values(.status)) as $gates | need("overall") == "FAIL" and .uncached == true
    and ([$gates | to_entries[] | select(.value == "FAIL") | .key] == ["toolchain"])
    and ([$gates | to_entries[] | select(.value == "NOT_RUN") | .key] | sort) == (["semantic-suppressions", "symbols", "build", "structure", "mode-divergence", "catalog",
      "tests-release", "tests-san", "tests-msan", "tests-tsan", "fuzz", "sim", "oracle", "mutants", "witness-tests", "mutants-witness", "applicability"] | sort)' \
    "$work/toolchain-mismatch.verdict.json" \
  && tool errors '[.rule, .step, .manifest, .first_difference, (.verifier_exit_code | tostring), (.exit_code | type)] | join(" ")' "$work/toolchain-mismatch/results/toolchain.json" \
    "toolchain-mismatch verify toolchains/llvm.manifest $flipped 1 number" \
  || { tail -n 30 "$work/toolchain-mismatch.log" >&2; fail "toolchain mismatch: wrong verdict"; }
echo "  toolchain-mismatch: manifest toolchains/llvm.manifest, first difference $flipped"
grep -Eq "^build +NOT_RUN$" "$work/toolchain-mismatch.log" || fail "toolchain mismatch: the log does not say that the build did not run"
[ -z "$(find_daemons "$work/toolchain-mismatch")" ] || fail "toolchain mismatch: a process is still running"
[ "$(git -C "$root" status --porcelain=v1 --untracked-files=no)" = "$root_status_before" ] || fail "toolchain mismatch: the gate checkout changed"
echo "  the gate checkout is unchanged and no daemon is left"
}

# ---------------------------------------------------------------------------------------
# #361: the product as a named cell. The same canaries, graded with the product's cell named `root`, `product` (the
# default) and `cn_x`, give the same result files and verdicts, and each grade really used its name (its tree's
# `.buckconfig`: the scaffold root cell `project` and the product cell in the directory of its name, #402, where the
# product's files are). `control` runs every gate; `rt-require-spoof` is a #317 canary (a product package spelled
# `//rt:require` stays the product's); `unicode-directive-mode-header` reports labels of the product (build failures of
# one mode, `missing-dep-facts`, `structure-build-failed`); `cell-named-dir` has a top-level directory `product/`, the
# default cell's name, so its findings show that the cell's directory is taken off exactly once whatever the cell is
# named (#402); `file-macro-cell` asserts at compile time that `__FILE__` is the product-relative path, as in the
# product's own root-cell build (#410). Each run is `selftest/canary/pack`, which also judges the expectations. #362: no
# generated package is in the product's directory, and `gate-mutants/BUCK` in the scaffold has the same bytes under
# every name. #410: `selftest/canary/compare` compares every
# result and verdict whole (status, findings and metadata), after it made equal what differs between any two runs, and after the sha256 of
# the tree's generated `.buckconfig`, the one input that names the cell, became `<buckconfig>` here.
# ---------------------------------------------------------------------------------------
cell_canaries=(control rt-require-spoof unicode-directive-mode-header cell-named-dir file-macro-cell)
tail_cells() { # tail_cells STEP: the product cell names, as step STEP
  step=$1
started="$(now)"
packages() { # packages <name of the cell> <tree> <results dir>: the tree has the cell's name, and the product's directory is as the product has it
  local config generated sha
  printf -v config '[cells]\n  project = .\n  %s = %s\n' "$1" "$1"
  cmp -s -n "${#config}" <(printf '%s' "$config") "$2/.buckconfig" || { echo "$2/.buckconfig begins with other cells"; return 1; }
  [ -f "$2/$1/core/core.c" ] || { echo "no product file in its cell: $2"; return 1; }
  # #362: the generated packages lie in the scaffold's grade/<cell>/, never in the product's directory
  for generated in "$2/core" "$2/$1"/{gate-mutants,gate-perf,gate-oracle,gate-structure,PACKAGE}; do
    [ ! -e "$generated" ] && [ ! -L "$generated" ] || { echo "$generated exists"; return 1; }
  done
  # The mutants package's text has the sha256 that is in the result, which `selftest/canary/compare` compares.
  [ -f "$3/mutants.json" ] || return 0
  sha="$(tool say '.metadata.package_sha256 // ""' "$3/mutants.json")" || return 1
  [ -z "$sha" ] || [ "$(sha256sum < "$2/grade/$1/gate-mutants/BUCK")" = "$sha  -" ] || { echo "$2: gate-mutants/BUCK is not what the result says"; return 1; }
}
mkdir -p "$work/cells"
only=()
for canary in "${cell_canaries[@]}"; do only+=(--only "$canary"); done
for cell in root product cn_x; do
  TMPDIR="$work/cells" GATE="$root" selftest/canary/pack --jobs 3 --keep --product-cell "$cell" "${only[@]}" > "$work/cells-$cell.log" 2>&1 \
    || { tail -n 30 "$work/cells-$cell.log" >&2; fail "product cell $cell: the canaries did not grade as expected"; }
  mv "$work/cells"/rigor-canaries.* "$work/cells-$cell" || fail "product cell $cell: not one kept pack"
  grades=0
  for canary in "${cell_canaries[@]}"; do
    for results in "$work/cells-$cell/$canary"/{grade,control}/results; do
      [ -d "$results" ] || continue
      tree="${results%/results}/tree"
      packages "$cell" "$tree" "$results" || fail "product cell $cell: $canary"
      config="$(sha256sum < "$tree/.buckconfig" | cut -c1-64)"
      sed -i "s/$config/<buckconfig>/g" "$results"/*.json "$work/cells-$cell/$canary"/*.json || fail "product cell $cell: $canary"
      grades=$((grades + 1))
    done
  done
  [ "$grades" -ge "${#cell_canaries[@]}" ] || fail "product cell $cell: $grades grades"
done
for cell in product cn_x; do
  compared="$(selftest/canary/compare "$work/cells-root" "$work/cells-$cell")" || fail "product cell names: root and $cell differ: ${compared:0:2000}"
  echo "  root and $cell: $compared"
done
# #418: a product whose own .buckconfig names its root cell `simple` is graded under that name, without --product-cell
TMPDIR="$work/cells" GATE="$root" selftest/canary/pack --jobs 3 --keep --only own-cell-name > "$work/cells-own.log" 2>&1 \
  || { tail -n 30 "$work/cells-own.log" >&2; fail "own cell name: the canary did not grade as expected"; }
mv "$work/cells"/rigor-canaries.* "$work/cells-own" || fail "own cell name: not one kept pack"
grades=0
for results in "$work/cells-own/own-cell-name"/{grade,control}/results; do
  [ -d "$results" ] || continue
  packages simple "${results%/results}/tree" "$results" || fail "own cell name: the tree is not the cell simple's"
  grades=$((grades + 1))
done
[ "$grades" -ge 1 ] || fail "own cell name: no grade"
[ -z "$(find_daemons "$work/cells-root")$(find_daemons "$work/cells-product")$(find_daemons "$work/cells-cn_x")$(find_daemons "$work/cells-own")" ] || fail "product cell names: a process is still running"
echo "  $(elapsed "$started")s"
}

# The mutants gate's reuse of unchanged modules (T121): its own script, its own product repo and work dirs.
tail_mutants_cache() { # tail_mutants_cache STEP: selftest/mutants_cache.sh; a failure is one of step STEP
  step=$1
  bash selftest/mutants_cache.sh > "$work/mutants_cache.log" 2>&1 || { tail -n 30 "$work/mutants_cache.log" >&2; fail "mutants cache"; }
  cat "$work/mutants_cache.log"
}

# The lane entry point (T123, #387): `tools/mutants` builds the grade's own mutant actions, so the grade of the same head
# executes none for the measured module. Its own script, product repo and work dirs, like the step above.
tail_mutants_lane() { # tail_mutants_lane STEP: selftest/mutants_lane.sh; a failure is one of step STEP
  step=$1
  bash selftest/mutants_lane.sh > "$work/mutants_lane.log" 2>&1 || { tail -n 30 "$work/mutants_lane.log" >&2; fail "mutants lane"; }
  cat "$work/mutants_lane.log"
}

names=(warm hostile uncached tier internal witness_na witness_strong witness_equal extra_export fuzz fuzz_corpus
       ta_green ta_release_pass ta_san_pass ta_timeout ta_no_new ta_a018 ta_no_previous)
labels=("clean, same head again in a fresh work dir (warm), signed" "hostile inherited environment" "clean, --uncached" "clean, --tier merge (every module mutated)" "internal-error"
        "pure impl change with a witness bundle (witness gates not applicable)" "test-surface change with a strong witness" "test-surface change with a witness identical to the head (cold, warm)"
        "clean module plus an unlisted exported function (unexpected-export)"
        "a clean c_fuzz target (the fuzz gate runs it), the same head again (no fuzz action)"
        "c_fuzz with a corpus: replayed (PASS), regression input dropped, crash in the replay, a declared runs below the policy's demand"
        "test-author: a stub head with a correct witness" "test-author: a new test passes on the stub in release" "test-author: a new test passes on the stub in san only"
        "test-author: a stub that times out (info stub-timeout)" "test-author: no new ids" "test-author: old tests fail on a stubbed function, the witness passes them (A018)"
        "test-author without expected-tests.previous.json (exit 2)")
tails=(mismatch cells mutants_cache mutants_lane)
tail_steps=($((step + ${#names[@]} + 1)) $((step + ${#names[@]} + 2)) $((step + ${#names[@]} + 2)) $((step + ${#names[@]} + 2)))
tails_started="$(now)"
for i in "${!tails[@]}"; do
  ( "tail_${tails[$i]}" "${tail_steps[$i]}" ) > "$work/tail-${tails[$i]}.out" 2>&1 &
  tail_pids+=($!)
done
pids=()
parallel_started="$(now)"
for n in "${names[@]}"; do
  ( "step_$n" ) > "$work/$n.out" 2>&1 &
  pids+=($!)
done
bad=""
for i in "${!names[@]}"; do
  n="${names[$i]}"
  wait "${pids[$i]}" || bad="$bad $n"
  step=$((step + 1))
  echo "[$step] ${labels[$i]}"
  cat "$work/$n.out"
done
parallel_secs="$(elapsed "$parallel_started")"
[ -z "$bad" ] || fail "failed steps:$bad"
echo "  parallel steps wall ${parallel_secs}s"

# T073: the toolchain gate verified the cached trees in the uncached grade, and only there.
tool say '.metadata.gate_metadata | [(.build, .structure, .["mode-divergence"], .mutants, .symbols) | "\(.executed_actions) and \(.cached_actions)"]
    | "  uncached, executed and cached: build \(.[0]), structure \(.[1]), mode-divergence \(.[2]), mutants \(.[3]), facts \(.[4])"' "$work/uncached.verdict.json" \
  && tool holds '. as [$uncached, $warm] | $uncached.core.uncached == true and $warm.core.uncached == false
    and ($uncached.metadata.gate_metadata | all(.build, .structure, .["mode-divergence"], .mutants, .symbols; (.executed_actions | number) > 0 and .cached_actions == 0))
    and $uncached.metadata.gate_metadata.toolchain.verified == true and $warm.metadata.gate_metadata.toolchain.verified == false
    and ($uncached.core_sha256 | text) != ($warm.core_sha256 | text)' "$work/uncached.verdict.json" "$work/warm.verdict.json" || fail "uncached: wrong counts or flag"
echo "  toolchain: verified in the uncached grade, not verified (cached grade) in the warm one"
# Each judge is an action: the same head again takes all of them from the cache, and an uncached grade runs every one.
for name in warm uncached; do tool ran "$work/$name/tree" judge > "$work/$name.judges" || fail "which judges ran in the grade $name?"; done
tool holds '. as [$warm, $uncached] | ($warm | length) == 24 and ($warm | keys) == ($uncached | keys)
  and ([$warm[][0] | text] | unique) == ["Cache"] and ([$uncached[][0] | text] | unique) == ["Re"]' "$work/warm.judges" "$work/uncached.judges" \
  || fail "a judge ran in the warm grade, or one did not run in the uncached grade"
echo "  judges: 24 from the cache in the warm grade, 24 run in the uncached one"

tool holds '. as [$nightly, $merge] | ["//core:core", "//util:util"] as $both | $nightly.metadata.gate_metadata.mutants as $n | $merge.metadata.gate_metadata.mutants as $m
    | $nightly.core.inputs.tier == "nightly" and $merge.core.inputs.tier == "merge" and ($nightly.core_sha256 | text) != ($merge.core_sha256 | text)
      and ($n.modules | keys) == $both and ($n | has("tier") or has("deferred") | not)
      and ($m.modules | keys) == $both and $m.tier == "merge" and ($m | has("deferred") | not)
      and all($m.modules[]; (.total | number) > 0 and need("survivors") == []) and ($m.targets | keys) == $both
      and all($n, $m; (.executed_actions | number) + (.cached_actions | number) > 0)' "$work/warm.verdict.json" "$work/tier-merge.verdict.json" \
  && tool findings . "$work/tier-merge/results/mutants.json" || fail "tier merge: wrong mutants gate or verdict"
tool say 'map(.metadata.gate_metadata.mutants | .executed_actions + .cached_actions) | "  mutants actions (executed + cached): nightly \(.[0]), merge \(.[1]); nothing deferred (#31)"' "$work/warm.verdict.json" "$work/tier-merge.verdict.json"

for gate in build symbols mutants structure mode-divergence; do
  tool say --arg gate "$gate" 'map(.metadata.gate_metadata[$gate] | "\(.executed_actions | number)/\(.cached_actions | number)") | "  \($gate): executed/cached without --witness \(.[0]), with \(.[1])"' \
    "$work/warm.verdict.json" "$work/witness-na.verdict.json" \
    && tool holds --arg gate "$gate" 'map(.metadata.gate_metadata[$gate] | [.executed_actions, .cached_actions]) | .[0] == .[1]' "$work/warm.verdict.json" "$work/witness-na.verdict.json" \
    || fail "witness-na: the head gates differ from the grading without --witness"
done


show_tail() { # show_tail I: wait for the I-th step after the parallel ones and print its output; its failure ends this script
  if wait "${tail_pids[$1]}"; then
    cat "$work/tail-${tails[$1]}.out"
  else
    cat "$work/tail-${tails[$1]}.out" >&2
    exit 1
  fi
}
step=$((step + 1))
echo "[$step] toolchain mismatch: a scratch gate clone whose verifier expects another llvm tree, --uncached"
show_tail 0
step=$((step + 1))
echo "[$step] product cell names: ${cell_canaries[*]} graded with the product cell named root, product and cn_x; own-cell-name under its own name simple"
show_tail 1
echo "[mutants-cache] repeat grade, one-module change, survivor on a cache hit (selftest/mutants_cache.sh)"
show_tail 2
echo "[mutants-lane] tools/mutants on one module, then the grade of the same head (selftest/mutants_lane.sh)"
show_tail 3
tails_secs="$(elapsed "$tails_started")"

echo "SUMMARY: cold ${cold_secs}s (executed $exec_cold build actions); parallel steps (warm, hostile, uncached, internal, 3 witness, extra-export, fuzz, fuzz corpus, 7 test-author) ${parallel_secs}s; with them, the toolchain mismatch, the cell names and the two mutants scripts ${tails_secs}s"
echo "selftest/grade.sh: all $step steps passed"
