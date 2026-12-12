#!/usr/bin/env bash
# Self-test of c_sim (T2G1, P330 §1): the runner, the world interface, seed identity and crash handling on the fixture
# product selftest/sim (a toy locker with one relay line and deliberate bugs), plus the invariant engines of sim/inv (T2G3, T2G4, T2G5:
# their tests in both modes and their mutants), and the coverage and soak of T2G6: what the seeds show, the soak of the fixture
# whose pool retires slots after 3 uses (red on I12, I13 and I11 on the days the arithmetic gives) and the judge over both, and the oracle
# replay of T2G7 (the fixture replayer over the fixture bundle: zero divergence, a changed byte and a buggy replayer caught).
# Needs bash, jq and tools/buck2. Scratch lives under selftest/scratch_sim and $TMPDIR.
# Usage: selftest/sim.sh [--part 1|2]. Part 1 is steps 1 to 12 (the runner, the invariant engines with the mutants of ui, the clean
# world, seeds, salt, soak and judge), part 2 step 3 for the other four mutant targets and steps 13 to the end (the failure kinds, kind
# matching, buckfiles, oracle, warm rebuild); with no part, every step.
# Parts keep each run under 15 min on a GitHub-hosted runner. Each step prints its start time.
set -uo pipefail
part=all
case "${1:-}" in
  "") ;;
  --part) part="${2:-}" ;;
  *) part=unknown ;;
esac
case "$part" in all | 1 | 2) ;; *) echo "usage: selftest/sim.sh [--part 1|2]" >&2; exit 2 ;; esac

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
RIGOR=(gate/rigor)
REL=toolchains//:linux_release
SAN=toolchains//:linux_san
scratch="selftest/scratch_sim"
P="//selftest/scratch_sim"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1 (at ${SECONDS}s)"; CUR="$1"; }
tool() { bash selftest/tool.sh "$@"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
# build_out <var> <platform> <target> [config...]: builds [sub]target, sets $var to its output file
build_out() {
  local var="$1" plat="$2" target="$3" log="$out/$step.$RANDOM.log" p; shift 3
  run "$log" build --target-platforms "$plat" "$@" "$target" --show-output || fail "$CUR: build $target failed" "$log"
  p="$(awk '/buck-out/ {print $2}' "$log" | tail -1)"
  [ -f "$p" ] || fail "$CUR: no output file for $target: '$p'" "$log"
  printf -v "$var" '%s' "$p"
}
# stat_of <file> <key>: a top-level key of the canonical stats JSON
stat_of() { tool say --arg key "$2" 'need($key)' "$1"; }
# rules_of <stats>: the sorted set of failure rules
rules_of() { tool say '[need("failures") | list[] | need("rule")] | unique | join(" ")' "$1"; }
# world_sha <file>...: sha256 over the sorted content hashes of the files (as the run action computes it)
world_sha() { for f in "$@"; do sha256sum < "$f" | cut -d' ' -f1; done | LC_ALL=C sort | sha256sum | cut -d' ' -f1; }

rm -rf "$scratch"; mkdir -p "$scratch"
cp -R selftest/sim/. "$scratch/"
mkdir -p "$scratch/nobuild"
cp "$scratch/clean/BUCK" "$scratch/nobuild/BUCK"
{ cat "$scratch/clean/world.c"; echo '#error "this world does not build"'; } > "$scratch/nobuild/world.c"

# mutation_step MODULE...: every c_mutants target of sim/inv named has zero survivors and uses no approval. The whole run checks all
# five; part 1 checks ui, part 2 the other four, so that each part stays under 15 min.
mutation_step() {
  local module keys
  begin "the invariant engines are mutation-tested ($*): every c_mutants target named has zero survivors and uses no approval"
  rm -rf "$out/mut" && mkdir -p "$out/mut"
  : > "$out/mut.toml"
  for module in "$@"; do
    build_out mrep "$REL" "//sim/inv:${module}_mutants"
    cp "$mrep" "$out/mut/$module.json"
    printf '[module."//sim/inv:%s_mutants"]\n' "$module" >> "$out/mut.toml"
  done
  keys="$(printf '"//sim/inv:%s_mutants", ' "$@")" keys="[${keys%, }]"
  "${RIGOR[@]}" mutants --results "$out/mut" --policy "$out/mut.toml" --out "$out/mut_result.json" > "$out/mut.txt" 2>&1 || fail "$CUR: rigor mutants rejects the sim/inv modules" "$out/mut.txt"
  tool findings . "$out/mut_result.json" && tool holds 'need("status") == "PASS" and (need("metadata") | need("approvals_used") == [] and (.modules
    | keys == '"$keys"'
      and all(need("survivors") == [] and (.verdicts | need("survived") == 0 and need("unrun") == 0) and (.total | number) > 50)))' "$out/mut_result.json" \
    || fail "$CUR: the mutant verdict is not a clean PASS: $(head -c 400 "$out/mut_result.json")"
  tool say '"  " + ([.metadata.modules | to_entries[] | "\(.key | split(":")[1]): \(.value.total) mutants"] | join(", "))' "$out/mut_result.json"
}

if [ "$part" != 2 ]; then
  begin "the runner's unit tests (SHA-256, seed derivation, trace hash, splitmix64, workload) pass in release and san"
  for plat in "$REL" "$SAN"; do
    run "$out/unit.log" test --target-platforms "$plat" //sim:sim_unit_test || fail "$CUR: //sim:sim_unit_test failed in $plat" "$out/unit.log"
  done

  begin "the invariant engines (sim/inv: wire I3-I6b, events I1 I2 I9 I10 I15, audit scanner, views I7 I8 with the schema parser, the fixture kiosks with their seeded bugs) pass in release and san"
  for plat in "$REL" "$SAN"; do
    run "$out/inv.log" test --target-platforms "$plat" //sim/inv/... || fail "$CUR: //sim/inv/... failed in $plat" "$out/inv.log"
    grep -Eq "Pass [0-9]+" "$out/inv.log" && ! grep -Eq "Fail [1-9]|Build failure [1-9]|Fatal [1-9]|Timeout [1-9]" "$out/inv.log" || fail "$CUR: the test summary in $plat is not a clean pass" "$out/inv.log"
  done

  if [ "$part" = 1 ]; then mutation_step ui; else mutation_step audit events frame ui wire; fi

  begin "the lockers view schema file is the text its test parses (the engine knows no product: the schema is the product's data)"
  sed -n '/LOCKERS_SCHEMA\[\] =$/,/;$/p' sim/inv/tests/ui_lockers_test.c | sed '1d; s/^ *"\(.*\)\\n";\{0,1\}$/\1/; s/\\"/"/g; s/\\\\/\\/g' > "$out/lockers.schema"
  cmp "$out/lockers.schema" selftest/sim/lockers-view.schema || fail "$CUR: selftest/sim/lockers-view.schema differs from LOCKERS_SCHEMA of sim/inv/tests/ui_lockers_test.c"

  begin "clean world: 200 seeds PASS in release and san (2 shards), every seed run twice, 200 distinct trace hashes"
  for plat in "$REL" "$SAN"; do
    run "$out/clean.log" test --target-platforms "$plat" "$P/clean:sim" || fail "$CUR: the clean world failed in $plat" "$out/clean.log"
    build_out st "$plat" "$P/clean:sim[stats]"; build_out vd "$plat" "$P/clean:sim[verdict]"; build_out hs "$plat" "$P/clean:sim[hashes]"
    [ "$(cat "$vd")" = pass ] || fail "$CUR: verdict is '$(cat "$vd")'"
    [ "$(stat_of "$st" seeds_run)" = 200 ] && [ "$(stat_of "$st" count)" = 200 ] && [ "$(stat_of "$st" distinct_hashes)" = 200 ] \
      && [ "$(stat_of "$st" failures)" = '[]' ] && [ "$(stat_of "$st" shards)" = 2 ] || fail "$CUR: stats: $(cat "$st")"
    [ "$(wc -l < "$hs")" = 200 ] || fail "$CUR: hashes file has $(wc -l < "$hs") lines"
    case "$plat" in "$REL") cp "$hs" "$out/clean.rel.hashes"; cp "$st" "$out/clean.rel.stats";; *) cp "$hs" "$out/clean.san.hashes";; esac
  done
  echo "  $(cat "$out/clean.rel.stats")" | cut -c1-200

  begin "seeds are the derivation of P330 1.3: SHA-256(\"rigor-sim-v1\" || salt || world || le64(i)); release and san hashes are equal"
  world="$(world_sha "$scratch/clean/world.c")"
  while read -r index seed _; do
    printf -v count '%016x' "$index"
    bytes="$world$(fold -w 2 <<< "$count" | tac | tr -d '\n')"
    want="$({ printf 'rigor-sim-v1'; printf '%b' "$(sed 's/../\\x&/g' <<< "$bytes")"; } | sha256sum | cut -c1-16)"
    [ "$seed" = "$want" ] || fail "$CUR: the seed $index is '$seed', the reference derivation gives $want"
  done < "$out/clean.rel.hashes"
  [ "$(cut -d' ' -f1 "$out/clean.rel.hashes")" = "$(seq 0 199)" ] || fail "$CUR: the index column is not 0 to 199"
  cmp -s "$out/clean.rel.hashes" "$out/clean.san.hashes" || fail "$CUR: release and san hashes differ: $(diff "$out/clean.rel.hashes" "$out/clean.san.hashes" | head -3)"
  build_out merge "$REL" //native:sim_merge
  "$merge" compare "$out/clean.rel.hashes" "$out/clean.san.hashes" || fail "$CUR: the mode comparison reports a finding for the clean world"

  begin "a salt (-c rigor.sim_salt) changes every seed and the salt hash, not the verdict"
  build_out hs_salt "$REL" "$P/clean:sim[hashes]" -c rigor.sim_salt=0102
  build_out st_salt "$REL" "$P/clean:sim[stats]" -c rigor.sim_salt=0102
  [ "$(cut -d' ' -f2 "$hs_salt" | sort | comm -12 - <(cut -d' ' -f2 "$out/clean.rel.hashes" | sort) | wc -l)" = 0 ] || fail "$CUR: a seed survived the salt"
  tool holds '(.[0].salt_sha256 | text) != (.[1].salt_sha256 | text)' "$st_salt" "$out/clean.rel.stats" || fail "$CUR: salt hash unchanged"
  [ "$(stat_of "$st_salt" distinct_hashes)" = 200 ] || fail "$CUR: salted run is not 200 distinct"

  begin "what the seeds showed (I11 to I14 checked, every fault fired and observed, the screens, the counters) is in the stats of the clean world, release and san"
  for plat in "$REL" "$SAN"; do
    build_out st "$plat" "$P/clean:sim[stats]"
    # I11 is never checked: a day of 10 minutes has no sync upload.
    tool holds 'need("invariants") == {I11: {checked: 0, violated: 0}, I12: {checked: 200, violated: 0}, I13: {checked: 200, violated: 0}, I14: {checked: 200, violated: 0}}
      and (need("faults") | keys == ["clock_jump", "disk_full", "relay_silent"] and all((.fired | number) > 0 and (.observed | number) > 0))
      and need("screens") == ["choose", "opened", "welcome"]
      and (need("counters") | need("no_free_blob") == 0 and (.save_failed | number) > 0)' "$st" || fail "$CUR: coverage of the clean world in $plat: $(head -c 600 "$st")"
  done

  begin "soak: the pool-retires-at-3 fixture goes red on I12, I13 and I11 on the days the arithmetic gives; the clean fixture stays green; release and san"
  constant() { # constant <file> <sed expression that prints the one number>
    local value; value="$(sed -nE "$2" "$1")"
    [[ "$value" =~ ^[0-9]+$ ]] || fail "$CUR: $1 does not have one number for $2"
    echo "$value"
  }
  slots="$(constant selftest/sim/toy/toy.h 's/^#define TOY_POOL_SLOTS ([0-9]+)U.*/\1/p')" || exit 1
  interval="$(constant selftest/sim/toy/toy.h 's/^#define TOY_SYNC_INTERVAL_MS ([0-9]+)ULL.*/\1/p')" || exit 1
  retire="$(constant selftest/sim/poolbug/world.c 's/.*static const toy_hooks_t hooks = \{virtual_clock, no_bug, ([0-9]+)\}.*/\1/p')" || exit 1
  day=86400000
  last_good=$((slots * retire * interval))              # when the last snapshot is taken: each slot retires at its `retire`-th use
  # Day d is the checkpoint at the END of day d (virtual time d days), after every upload at or before it.
  exp12=$(((last_good + day - 1) / day))                # the last slot is retired when that upload gives its blob back
  exp13=$(((last_good + interval + day - 1) / day))     # the first upload that finds no blob
  exp11=$(((last_good + 2 * interval) / day + 1))       # snapshot age > 2 intervals (the book changes every few minutes)
  [ "$exp12" = 3 ] && [ "$exp13" = 4 ] && [ "$exp11" = 5 ] || fail "$CUR: the arithmetic gives I11=$exp11 I12=$exp12 I13=$exp13, not the 5 3 4 of docs/sim.md: the fixture constants changed"
  for plat in "$REL" "$SAN"; do
    build_out sk_bug "$plat" "$P/poolbug:sim[soak]" -c rigor.sim_soak_days=50
    build_out sk_ok "$plat" "$P/clean:sim[soak]" -c rigor.sim_soak_days=50
    tool holds --argjson d11 "$exp11" --argjson d12 "$exp12" --argjson d13 "$exp13" '. as [$bug, $ok]
      | $bug.schema == "sim-soak/1" and $bug.days == 50 and $bug.uploads == 100
        and ([$bug.failures | list[] | {assertion, day}] | sort_by(.assertion) == [{assertion: "I11", day: $d11}, {assertion: "I12", day: $d12}, {assertion: "I13", day: $d13}])
        and ([$bug.failures[].day] | . == sort)
        and $bug.checked == {I11: 50, I12: 50, I13: 50}
        and $ok.failures == [] and $ok.days == 50 and $ok.uploads == 100 and $ok.checked == $bug.checked
        and ($ok.seed | text) != ($bug.seed | text) and ($bug.seed | length) == 16' "$sk_bug" "$sk_ok" || fail "$CUR: soak results in $plat: $(head -c 700 "$sk_bug")"
    if [ "$plat" = "$REL" ]; then cp "$sk_bug" "$out/soak.bug.rel.json"; else cmp -s "$sk_bug" "$out/soak.bug.rel.json" || fail "$CUR: the soak differs between release and san"; fi
  done

  begin "the soak is built only when asked: without -c rigor.sim_soak_days (the merge tier) building it is an error, never an empty soak; the runner refuses a soak with seed options"
  if run "$out/nosoak.log" build --target-platforms "$REL" "$P/clean:sim[soak]"; then fail "$CUR: a soak was built without days" "$out/nosoak.log"; fi
  grep -q "no soak configured" "$out/nosoak.log" || fail "$CUR: no message about the missing soak days" "$out/nosoak.log"
  run "$out/nosoak.log" build --target-platforms "$REL" "$P/clean:sim" || fail "$CUR: the test target needs no soak" "$out/nosoak.log"
  if run "$out/badsoak.log" build --target-platforms "$REL" "$P/clean:sim[soak]" -c rigor.sim_soak_days=5000; then fail "$CUR: 5000 days accepted" "$out/badsoak.log"; fi
  build_out soak_bin "$REL" "$P/clean:sim__bin"
  for bad in "--soak-days 3 --count 2 --soak-out $out/x" "--soak-days 3" "--soak-days 3 --soak-out $out/x --stats $out/y" "--soak-out $out/x --stats $out/y --hashes $out/h --verdict $out/v --count 1 --run-ms 250" "--soak-days 5000 --soak-out $out/x"; do
    # shellcheck disable=SC2086
    "$soak_bin" --world-sha256 "$(printf '%064d' 0)" --step-limit 1000 --real-limit-s 5 $bad > "$out/badsoak.txt" 2>&1; [ "$?" = 2 ] || fail "$CUR: the runner accepted: $bad"
  done
  [ ! -e "$out/x" ] || fail "$CUR: a refused soak wrote its output"

  begin "a soak whose world dies is a finding at the day it died, never a skip: a crashing world writes sim-crash, a runaway one sim-timeout"
  build_out crash_bin "$REL" "$P/crash:sim__bin"
  # the crash fixture dies on seeds with seed % 4 == 3: try worlds until the soak's seed is one (the soak itself must still finish)
  for n in 0 1 2 3 4 5 6 7 8 9; do
    (ulimit -c 0; "$crash_bin" --world-sha256 "$(printf '%064d' "$n")" --soak-days 30 --step-limit 100000000 --real-limit-s 20 --soak-out "$out/crash.soak") > "$out/crash.txt" 2>&1 || fail "$CUR: runner exit $?" "$out/crash.txt"
    grep -q '"assertion":"sim-crash"' "$out/crash.soak" && break
  done
  build_out run_bin "$REL" "$P/runaway:sim__bin"
  "$run_bin" --world-sha256 "$(printf '%064d' 0)" --soak-days 30 --step-limit 5000000 --real-limit-s 20 --soak-out "$out/run.soak" > "$out/run.txt" 2>&1 || fail "$CUR: runner exit $?" "$out/run.txt"
  tool holds 'all((.days | number) < 30 and (.failures | list | length) > 0)
    and (.[0].failures[-1] | .assertion == "sim-crash" and .day == 0)
    and (.[1] as $runaway | $runaway.failures[-1] | .assertion == "sim-timeout" and .day == $runaway.days + 1)' "$out/crash.soak" "$out/run.soak" || fail "$CUR: soak of a dying world"

  begin "the judge over the real outputs: the buggy pool is red with the soak assertions and their days, the clean world is green, a short soak is soak-too-short, the merge tier wants none"
  build_out s_clean "$REL" "$P/clean:sim[stats]"; build_out h_clean_rel "$REL" "$P/clean:sim[hashes]"; build_out h_clean_san "$SAN" "$P/clean:sim[hashes]"
  build_out s_bug "$REL" "$P/poolbug:sim[stats]"; build_out h_bug_rel "$REL" "$P/poolbug:sim[hashes]"; build_out h_bug_san "$SAN" "$P/poolbug:sim[hashes]"
  build_out v_clean "$REL" "$P/clean:sim[verdict]"; build_out v_bug "$REL" "$P/poolbug:sim[verdict]"
  # the days are a config of the build, not of the output path: copy each soak before the next build overwrites it
  build_out soak_clean "$SAN" "$P/clean:sim[soak]" -c rigor.sim_soak_days=50; cp "$soak_clean" "$out/soak.clean.50.json"; soak_clean="$out/soak.clean.50.json"
  build_out soak_bug "$SAN" "$P/poolbug:sim[soak]" -c rigor.sim_soak_days=50; cp "$soak_bug" "$out/soak.bug.50.json"; soak_bug="$out/soak.bug.50.json"
  build_out soak_bug3 "$SAN" "$P/poolbug:sim[soak]" -c rigor.sim_soak_days=3; cp "$soak_bug3" "$out/soak.bug.3.json"; soak_bug3="$out/soak.bug.3.json"
  build_out jf_c "$REL" "$P/clean:sim_facts"; build_out jf_b "$REL" "$P/poolbug:sim_facts"
  mkdir -p "$out/jf_clean" "$out/jf_poolbug"; cp "$jf_c" "$out/jf_clean/clean.json"; cp "$jf_b" "$out/jf_poolbug/poolbug.json"
  spec='invariants = ["I12", "I13", "I14"]
faults = ["clock_jump", "disk_full", "relay_silent"]
screens = ["welcome", "choose", "opened"]
zero_counters = ["no_free_blob"]
'
  bugspec='invariants = ["I12", "I13", "I14"]
zero_counters = ["no_free_blob"]
'   # 20 second days: no screen or fault effect to ask for
  # judge <name> <exit code> <world> <merge seeds> <nightly soak days> <tier> <spec> <soak or ->: `rigor sim` of the world's outputs exits with the code
  judge() {
    local name="$1" want="$2" world="$3" seeds="$4" days="$5" tier="$6" spec="$7" soak="$8" dir="$out/res_$1" code
    mkdir "$dir" || fail "$CUR: $name is judged twice"
    case "$world" in
      clean) cp "$s_clean" "$dir/t000.stats.json" && cp "$h_clean_rel" "$dir/t000.release.hashes" && cp "$h_clean_san" "$dir/t000.hashes" && cp "$v_clean" "$dir/t000.verdict" ;;
      poolbug) cp "$s_bug" "$dir/t000.stats.json" && cp "$h_bug_rel" "$dir/t000.release.hashes" && cp "$h_bug_san" "$dir/t000.hashes" && cp "$v_bug" "$dir/t000.verdict" ;;
      *) false ;;
    esac || fail "$CUR: no outputs of $world"
    echo "sim: report" > "$dir/t000.report"
    [ "$soak" = - ] || cp "$soak" "$dir/t000.soak.json" || fail "$CUR: no soak $soak"
    jq -n --arg label "$P/$world:sim" '{($label): "t000"}' > "$dir/index.json"
    printf '%s' "$spec" > "$out/$name.sim.toml"
    printf '%s\n' '[sim]' '[sim.seeds]' "merge = $seeds" "nightly = $seeds" '[sim.soak_days]' 'merge = 0' "nightly = $days" \
      '[soak.capacity.snapshot_pool]' 'event = "snapshot upload"' 'bound = 6' 'rate_per_day = 2' > "$out/$name.policy.toml"
    "${RIGOR[@]}" sim --results "$dir" --policy "$out/$name.policy.toml" --facts "$out/jf_$world" --spec "$out/$name.sim.toml" --tier "$tier" \
      --out "$out/$name.verdict.json" > "$out/$name.txt" 2>&1; code=$?
    [ "$code" = "$want" ] || fail "$CUR: $name: rigor sim exits with $code, not $want" "$out/$name.txt"
  }
  judged() { # judged <name> <finding>...: the findings of `judge`, each as its rule and what it names
    tool errors '[.rule, .assertion // .invariant // empty, .day // empty] | map(tostring) | join(" ")' "$out/$1.verdict.json" "${@:2}" || fail "$CUR: the findings of $1"
  }
  judge clean 0 clean 200 50 nightly "$spec" "$soak_clean"; judged clean
  judge clean_merge 0 clean 200 50 merge "$spec" -; judged clean_merge   # the merge tier asks for no soak
  judge clean_nosoak 1 clean 200 50 nightly "$spec" -; judged clean_nosoak soak-too-short
  judge bug 1 poolbug 20 50 nightly "$bugspec" "$soak_bug"; judged bug "soak-assertion I11 $exp11" "soak-assertion I12 $exp12" "soak-assertion I13 $exp13"
  # the sizing rule: 2 * 6 uploads at 2 per day need 6 days, whatever the tier asks; 3 days are too short
  judge short 1 poolbug 20 2 nightly "$bugspec" "$soak_bug3"
  tool holds '[.findings | list[] | select(need("rule") == "soak-too-short") | [.required_days, .days]] == [[6, 3]]' "$out/short.verdict.json" || fail "$CUR: the findings of short"
  # a spec that lists I11 (a 10 minute day never uploads): the seeds never reached it
  judge i11 1 clean 200 50 nightly "${spec/'"I12"'/'"I11", "I12"'}" "$soak_clean"; judged i11 "sim-vacuous I11"
  judge mixed 2 clean 200 50 nightly "$spec" "$soak_bug"   # a soak of another world is refused as malformed input
fi
if [ "$part" = 1 ]; then
  echo "elapsed ${SECONDS}s"
  echo "sim selftest: part 1, steps 1 to $step passed"
  exit 0
fi
if [ "$part" = 2 ]; then step=2; mutation_step audit events frame wire; fi
step=12

begin "release-vs-san identity: a world whose behaviour depends on the build mode is sim-nondeterministic on seeds 0 to 9"
run "$out/mode.log" test --target-platforms "$REL" "$P/modediff:sim" || fail "$CUR: modediff must pass inside one mode" "$out/mode.log"
run "$out/mode.log" test --target-platforms "$SAN" "$P/modediff:sim" || fail "$CUR: modediff must pass inside one mode (san)" "$out/mode.log"
build_out mr "$REL" "$P/modediff:sim[hashes]"; cp "$mr" "$out/mode.rel"
build_out ms "$SAN" "$P/modediff:sim[hashes]"
[ -n "${merge:-}" ] || build_out merge "$REL" //native:sim_merge
found="$("$merge" compare "$out/mode.rel" "$ms")"; rc=$?
[ "$rc" = 1 ] && [ "$(printf '%s\n' "$found" | wc -l)" = 10 ] && printf '%s\n' "$found" | grep -q '"rule":"sim-nondeterministic"' || fail "$CUR: rc=$rc findings: $found"

begin "a nondeterministic world (a real clock behind a port) is sim-nondeterministic, with the first differing record"
if run "$out/nd.log" test --target-platforms "$REL" "$P/nondet:sim"; then fail "$CUR: the nondeterministic world passed" "$out/nd.log"; fi
build_out nd_st "$REL" "$P/nondet:sim[stats]"; build_out nd_vd "$REL" "$P/nondet:sim[verdict]"
[ "$(cat "$nd_vd")" = "fail sim-nondeterministic" ] || fail "$CUR: verdict '$(cat "$nd_vd")'"
[ "$(rules_of "$nd_st")" = sim-nondeterministic ] && grep -Eq '"detail":[0-9]+,"index"' "$nd_st" || fail "$CUR: stats: $(cat "$nd_st")"

begin "a crashing world (a null write on one seed in four) FAILS in release and in san; the other seeds still ran"
for plat in "$REL" "$SAN"; do
  if run "$out/crash.log" test --target-platforms "$plat" "$P/crash:sim"; then fail "$CUR: the crashing world passed in $plat" "$out/crash.log"; fi
  build_out cr_st "$plat" "$P/crash:sim[stats]"; build_out cr_vd "$plat" "$P/crash:sim[verdict]"
  [ "$(cat "$cr_vd")" = "fail sim-crash" ] && [ "$(rules_of "$cr_st")" = sim-crash ] || fail "$CUR: $plat verdict '$(cat "$cr_vd")' rules '$(rules_of "$cr_st")'"
  [ "$(stat_of "$cr_st" seeds_run)" = 20 ] || fail "$CUR: a crash stopped the run: seeds_run $(stat_of "$cr_st" seeds_run)"
  n="$(tool say '.failures | list | length' "$cr_st")" || fail "$CUR: no failures in the stats"
  [ "$n" -ge 1 ] && [ "$n" -lt 20 ] || fail "$CUR: $n of 20 seeds failed"
done
build_out cr_rep "$SAN" "$P/crash:sim[report]"
grep -q "sim-crash" "$cr_rep" || fail "$CUR: the report does not name the rule" "$cr_rep"

begin "a runaway world (steps without time) is sim-timeout through the step limit"
if run "$out/run.log" test --target-platforms "$REL" "$P/runaway:sim"; then fail "$CUR: the runaway world passed" "$out/run.log"; fi
build_out rw_st "$REL" "$P/runaway:sim[stats]"; build_out rw_vd "$REL" "$P/runaway:sim[verdict]"
[ "$(cat "$rw_vd")" = "fail sim-timeout" ] && [ "$(rules_of "$rw_st")" = sim-timeout ] && [ "$(stat_of "$rw_st" seeds_run)" = 20 ] || fail "$CUR: verdict '$(cat "$rw_vd")': $(cat "$rw_st")"

begin "a hanging world is sim-timeout through the real-time limit of the runner; zero seeds is sim-no-seeds, never a pass"
build_out hang_bin "$REL" "$P/hang:sim__bin"
mkdir -p "$out/hang"
"$hang_bin" --world-sha256 "$(printf '%064d' 0)" --first 0 --count 2 --run-ms 20000 --step-limit 50000000 --real-limit-s 1 \
  --stats "$out/hang/stats" --hashes "$out/hang/hashes" --verdict "$out/hang/verdict" > "$out/hang/stdout" 2>&1 || fail "$CUR: runner exit $?" "$out/hang/stdout"
[ "$(cat "$out/hang/verdict")" = "fail sim-timeout" ] && [ "$(rules_of "$out/hang/stats")" = sim-timeout ] && [ "$(stat_of "$out/hang/stats" seeds_run)" = 2 ] || fail "$CUR: hang: $(cat "$out/hang/verdict") $(cat "$out/hang/stats")"
build_out clean_bin "$REL" "$P/clean:sim__bin"
mkdir -p "$out/zero"
"$clean_bin" --world-sha256 "$(printf '%064d' 0)" --first 0 --count 0 --run-ms 20000 --step-limit 50000000 --real-limit-s 5 \
  --stats "$out/zero/stats" --hashes "$out/zero/hashes" --verdict "$out/zero/verdict" > "$out/zero/stdout" 2>&1 || fail "$CUR: runner exit $?" "$out/zero/stdout"
[ "$(cat "$out/zero/verdict")" = "fail sim-no-seeds" ] || fail "$CUR: zero seeds gave '$(cat "$out/zero/verdict")'"
"$clean_bin" --count 1 > "$out/zero/usage" 2>&1; [ "$?" = 2 ] || fail "$CUR: a usage error must exit 2"

begin "a world that does not build is a failed build and a failed test, never a skip"
if run "$out/nb.log" build --target-platforms "$REL" "$P/nobuild:sim"; then fail "$CUR: the world built" "$out/nb.log"; fi
grep -q "this world does not build" "$out/nb.log" || fail "$CUR: no compile error in the log" "$out/nb.log"
if run "$out/nb.log" test --target-platforms "$REL" "$P/nobuild:sim"; then fail "$CUR: the test passed" "$out/nb.log"; fi

begin "kind matching: a c_sim world is a PRODUCT module for the other gates (kind c_sim); a denied symbol in its sources fails the symbols gate"
facts_of() { build_out "$1" "$REL" "$2"; }
facts_of f_clean "$P/clean:sim_facts"; facts_of f_den "$P/denied:sim_facts"; facts_of f_toy "$P/toy:toy_facts"; facts_of f_world //sim:world_facts
build_out libc "$REL" toolchains//:libc_symbols
tool holds 'need("kind") == "c_sim"' "$f_clean" || fail "$CUR: the facts kind is not c_sim"
mkdir -p "$out/fa" "$out/fb"
cp "$f_clean" "$out/fa/clean.json"; cp "$f_den" "$out/fb/denied.json"
for d in fa fb; do cp "$f_toy" "$out/$d/toy.json"; cp "$f_world" "$out/$d/world.json"; done
policy() { # policy <file> <world module>
  { sed '/\[module\./,$d; s|trusted = \["gate//ctest:ctest"\]|trusted = []|' products/selftest/policy.toml; cat <<EOF; } > "$1"

[module."//selftest/scratch_sim/toy:toy"]
impl = ["selftest/sim/toy/toy.c"]
allow = ["toy_variant"]
allow_mutable_data = true
exports = ["world_init", "world_run_until", "world_now_ms", "world_apply", "world_fault", "world_crash_restart", "world_stats", "world_state_hash"]

[module."//sim:world"]
allow = []
exports = []

[module."$2"]
allow = []
allow_mutable_data = true
exports = ["toy_variant"]
EOF
}
policy "$out/pa.toml" "$P/clean:sim"; policy "$out/pb.toml" "$P/denied:sim"
"${RIGOR[@]}" facts --gate symbols --facts "$out/fa" --policy "$out/pa.toml" --libc "$libc" --out "$out/sym_a.json" > "$out/sym_a.txt" 2>&1 || fail "$CUR: the clean world fails the symbols gate" "$out/sym_a.txt"
"${RIGOR[@]}" facts --gate symbols --facts "$out/fb" --policy "$out/pb.toml" --libc "$libc" --out "$out/sym_b.json" > "$out/sym_b.txt" 2>&1 && fail "$CUR: a denied symbol in a c_sim world passed the symbols gate" "$out/sym_b.txt"
grep -q '"rule":"denied-symbol"' "$out/sym_b.json" && grep -q '"symbol":"getenv"' "$out/sym_b.json" && grep -q "selftest/scratch_sim/denied:sim" "$out/sym_b.json" || fail "$CUR: wrong finding" "$out/sym_b.txt"
# Without a policy entry the world is an unjudged product module: the gate refuses it (fail closed).
printf '[global]\ndeny = ["getenv"]\n' > "$out/pc.toml"
"${RIGOR[@]}" facts --gate symbols --facts "$out/fb" --policy "$out/pc.toml" --libc "$libc" --out "$out/sym_c.json" > "$out/sym_c.txt" 2>&1 && fail "$CUR: a c_sim world with no policy entry passed" "$out/sym_c.txt"
grep -q '"rule":"module-not-in-policy"' "$out/sym_c.json" || fail "$CUR: no module-not-in-policy for the world" "$out/sym_c.txt"
"${RIGOR[@]}" facts --gate semantic-suppressions --facts "$out/fa" --policy "$out/pa.toml" --out "$out/sem_a.json" > "$out/sem_a.txt" 2>&1 || fail "$CUR: the clean world fails the semantic gate" "$out/sem_a.txt"

begin "buckfiles: a product BUCK that depends on a c_sim target or one it derives is refused (the real fixture BUCK files)"
mkdir -p "$out/bf/w" "$out/bf/user"
cp "$scratch/clean/BUCK" "$out/bf/w/BUCK"
"${RIGOR[@]}" buckfiles --root "$out/bf" --out "$out/bf.json" > "$out/bf.txt" 2>&1 || fail "$CUR: the c_sim BUCK itself is refused" "$out/bf.txt"
for dep in "//w:sim" "//w:sim__bin" "//w:sim__shard0" "//w:sim__soak" "//w:sim_facts"; do
  printf 'load("@gate//rules:c.bzl", "c_library")\nc_library(name = "u", srcs = ["u.c"], deps = ["%s"])\n' "$dep" > "$out/bf/user/BUCK"
  "${RIGOR[@]}" buckfiles --root "$out/bf" --out "$out/bf.json" > "$out/bf.txt" 2>&1 && fail "$CUR: a dep on $dep was accepted" "$out/bf.txt"
  grep -q '"why":"sim-target"' "$out/bf.json" || fail "$CUR: no sim-target finding for $dep" "$out/bf.txt"
done

begin "oracle (T2G7): the fixture replayer replays the fixture bundle with zero divergence; one changed byte, a buggy replayer and a tampered bundle are caught"
mkdir -p "$scratch/oracle_bug"
cp "$scratch/oracle/BUCK" "$scratch/oracle_bug/BUCK"
sed '$!N; s/^\(        pad->entered = \)0;\n\(    } else if (has_op(line, "submit")\)/\1pad->entered > 1 ? 0 : pad->entered;\n\2/; P; D' \
  "$scratch/oracle/replay.c" > "$scratch/oracle_bug/replay.c"
[ "$(diff "$scratch/oracle/replay.c" "$scratch/oracle_bug/replay.c" | grep -c '^>')" = 1 ] || fail "$CUR: cannot make the buggy replayer"
bash "$scratch/oracle/gen_traces.sh" "$out/ob" || fail "$CUR: the trace generator failed"
diff -r "$out/ob" "$scratch/oracle/bundle" > "$out/ob.diff" || fail "$CUR: the committed bundle is not what gen_traces.sh writes" "$out/ob.diff"
replay_all() { # replay_all <binary> <results dir>
  mkdir -p "$2"
  for f in "$out/ob/files/"*.trace; do "$1" < "$f" > "$2/$(basename "$f")" || fail "$CUR: the replayer failed on $f"; done
}
build_out rp "$SAN" "$P/oracle:replay"
replay_all "$rp" "$out/or_ok"
"${RIGOR[@]}" oracle --bundle "$out/ob" --results "$out/or_ok" --out "$out/oracle_ok.json" > "$out/oracle_ok.txt" 2>&1 || fail "$CUR: the fixture does not replay clean" "$out/oracle_ok.txt"
tool errors . "$out/oracle_ok.json" && tool holds '.metadata | .traces == 4 and .replayed == 4' "$out/oracle_ok.json" || fail "$CUR: the clean oracle result is not an empty PASS over 4 traces"
# One byte of one view: `2000` -> `3000` on line 15 of scripted-01, so the finding is (step 5, line 15, byte of that digit).
cp -R "$out/or_ok" "$out/or_flip"
offset="$(awk 'NR == 15 { print index($0, "2000") - 1 }' "$out/or_flip/scripted-01.trace")"
sed -i '15s/2000/3000/' "$out/or_flip/scripted-01.trace"
[ "$offset" -ge 0 ] && [ "$(cmp -l "$out/or_ok/scripted-01.trace" "$out/or_flip/scripted-01.trace" | wc -l)" = 1 ] || fail "$CUR: cannot flip a byte"
"${RIGOR[@]}" oracle --bundle "$out/ob" --results "$out/or_flip" --out "$out/oracle_flip.json" > "$out/oracle_flip.txt" 2>&1 && fail "$CUR: a changed byte was not caught" "$out/oracle_flip.txt"
tool holds --argjson byte "$offset" 'need("findings") == [{rule: "oracle-divergence", severity: "error", trace: "scripted-01", step: 5, line: 15, byte: $byte, what: "vw"}]' \
  "$out/oracle_flip.json" || fail "$CUR: wrong finding for the changed byte"
build_out rpb "$SAN" "$P/oracle_bug:replay"
replay_all "$rpb" "$out/or_bug"
"${RIGOR[@]}" oracle --bundle "$out/ob" --results "$out/or_bug" --out "$out/oracle_bug.json" > "$out/oracle_bug.txt" 2>&1 && fail "$CUR: the buggy replayer was not caught" "$out/oracle_bug.txt"
tool holds 'need("findings") | list | all(.rule == "oracle-divergence") and any(.trace == "scripted-02" and .line == 9)' "$out/oracle_bug.json" || fail "$CUR: wrong findings for the buggy replayer"
cp -R "$out/ob" "$out/ob_bad"
printf 'x' >> "$out/ob_bad/files/scripted-01.trace"
"${RIGOR[@]}" oracle --bundle "$out/ob_bad" --results "$out/or_ok" --out "$out/oracle_bad.json" > "$out/oracle_bad.txt" 2>&1; code=$?
[ "$code" = 2 ] || fail "$CUR: a tampered bundle gave exit $code, not 2" "$out/oracle_bad.txt"

begin "a warm rebuild of the clean target executes 0 actions"
run "$out/warm.log" build --target-platforms "$REL" "$P/clean:sim" || fail "$CUR" "$out/warm.log"
run "$out/warm.log" build --target-platforms "$REL" "$P/clean:sim" || fail "$CUR" "$out/warm.log"
n="$("${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -vc '^Showing\|^$')"
[ "$n" = 0 ] || fail "$CUR: $n actions executed on the warm build"

echo "elapsed ${SECONDS}s"
if [ "$part" = 2 ]; then echo "sim selftest: part 2, steps 13 to $step passed"; else echo "sim selftest: all $step steps passed"; fi
