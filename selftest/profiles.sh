#!/usr/bin/env bash
# Self-test of `rigor policy-check` (T127): profile floors computed from the facts of a small product
# (selftest/profiles_product, copied to a scratch package). Red: a module that calls read(2) declared `pure`
# (F-adapter), a (const uint8_t *, size_t) API declared `adapter` only (F-parser), a table that still carries the
# obsolete `level` key (#31: there are no levels, so there is no level floor either). Green: the corrected policy, and the
# `--emit-profiles` output pasted back. Every case runs twice and must give byte-identical results.
# Needs bash, jq, tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_pf"
pkg="//selftest/scratch_pf"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
RIGOR=(gate/rigor)

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }

NAMES="rd calc hdr task flag state base top shape user"

rm -rf "$scratch"
cp -r selftest/profiles_product "$scratch"

tool() { bash selftest/tool.sh "$@"; }
# the corrected policy: module -> profile
declare -A GOOD=([rd]=adapter [calc]=pure [hdr]=parser [task]=concurrent [flag]=concurrent [state]=wiring [base]=pure [top]=pure [shape]=pure [user]=pure)
# policy DEST [name=profile|-[@obsolete]]...: the corrected policy with changes. The profile `-` drops the key, and `@VALUE` writes the obsolete
# `level` key into the table (a number when VALUE is digits)
policy() {
  local dest="$1" change name value; shift
  local -A mods=() stale=()
  for name in "${!GOOD[@]}"; do mods[$name]="${GOOD[$name]}"; done
  for change in "$@"; do
    name="${change%%=*}" value="${change#*=}"
    mods[$name]="${value%%@*}"
    [[ "$value" != *@* ]] || stale[$name]="${value#*@}"
  done
  for name in $(printf '%s\n' "${!mods[@]}" | LC_ALL=C sort); do
    echo "[module.\"$pkg:$name\"]"
    value="${stale[$name]:-}"
    [[ "$value" =~ ^[0-9]*$ ]] || value="\"$value\""
    [ -z "$value" ] || echo "level = $value"
    [ "${mods[$name]}" = - ] || echo "profile = [\"${mods[$name]}\"]"
  done > "$dest"
}
# paste EMITTED BASE DEST: BASE with each module's emitted `profile = [...]` line in its table
paste_profiles() {
  awk 'NR == FNR { if (/^\[module\./) label = $0; else if (/^profile = /) profile[label] = $0; next }
    /^\[module\./ { print; if (!($0 in profile)) exit 1; print profile[$0]; next }
    !/^profile = /' "$1" "$2" > "$3"
}
RENDER='.rule + ":" + (.module | sub(".*:"; "")) + ":" + (.floor_rule // "") + ":" + one_of(.symbol, .function, .dependent, .profile)'

# case <name> <want-exit> <policy> [extra policy-check args] -- <expected error>... ; twice, byte-identical
case_run() {
  local name="$1" want="$2" pol="$3"; shift 3
  local extra=() expected=()
  while [ "$#" -gt 0 ] && [ "$1" != "--" ]; do extra+=("$1"); shift; done
  [ "${1:-}" = "--" ] && shift
  expected=("$@")
  local i rc
  for i in 1 2; do
    "${RIGOR[@]}" policy-check --policy "$pol" --facts "$out/facts" --structure "${ST:-$out/st}" \
      "${extra[@]}" --out "$out/$name.$i.json" > "$out/$name.$i.txt" 2> "$out/$name.$i.err"
    rc=$?
    [ "$rc" = "$want" ] || fail "$CUR: $name run $i exited $rc, wanted $want" "$out/$name.$i.txt"
  done
  tool errors "$RENDER" "$out/$name.1.json" "${expected[@]}" || fail "$CUR: $name findings differ" "$out/$name.1.txt"
  cmp "$out/$name.1.json" "$out/$name.2.json" || fail "$CUR: $name is not deterministic"
  cmp -s "$out/$name.1.txt" "$out/$name.2.txt" || fail "$CUR: $name console output is not deterministic"
  echo "  $name -> exit $want ${expected[*]:-}"
}

begin "build the symbol and structure facts of 10 modules on RE"
args=(); for n in $NAMES; do args+=("$pkg:${n}_facts" "$pkg:${n}_s"); done
run "$out/build.log" build "${args[@]}" --show-full-output || fail "$CUR: buck2 build failed" "$out/build.log"
{ tool collect "$out/build.log" "$out/facts" facts && tool collect "$out/build.log" "$out/st" s; } || fail "$CUR: collect"
ls "$out/facts" | wc -l | xargs echo "  fact files:"

begin "green: the corrected policy passes; the floors are what the facts force"
policy "$out/good.toml"
case_run good 0 "$out/good.toml" --require-profiles --
for want in rd=adapter hdr=parser task=concurrent flag=concurrent state=wiring calc=pure base=pure; do
  tool holds --arg module "$pkg:${want%%=*}" --arg floor "${want##*=}" \
    '[.findings[] | select(need("rule") == "profile-floor" and need("module") == $module) | .floor] == [[$floor]]' "$out/good.1.json" || fail "$CUR: floor of ${want%%=*}"
done
echo "  floors: rd adapter, hdr parser, task and flag concurrent, state wiring, calc and base pure"

begin "red (F-adapter): a module that calls read(2) declared pure"
policy "$out/rd_pure.toml" "rd=pure"
case_run rd_pure 1 "$out/rd_pure.toml" -- "profile-below-floor:rd:F-adapter:read"

begin "red (F-parser): a (const uint8_t *, size_t) API declared adapter only"
policy "$out/hdr_adapter.toml" "hdr=adapter"
case_run hdr_adapter 1 "$out/hdr_adapter.toml" -- "profile-below-floor:hdr:F-parser:hdr_parse"

begin "red (F-concurrent, F-wiring): pthread calls, an atomic builtin and static state declared pure"
policy "$out/others.toml" "task=pure" "flag=pure" "state=pure"
case_run others 1 "$out/others.toml" -- "profile-below-floor:task:F-concurrent:pthread_create" \
  "profile-below-floor:task:F-concurrent:pthread_join" "profile-below-floor:flag:F-concurrent:__atomic_load_n" \
  "profile-below-floor:state:F-wiring:g_count"

begin "red (#31): a table that still carries the obsolete level key, as a name or as a number"
policy "$out/base_level.toml" "base=pure@L2" "shape=pure@1"
case_run base_level 1 "$out/base_level.toml" -- "level-key-obsolete:base::" "level-key-obsolete:shape::"

begin "red (fail closed): a module with units but no structure facts; a policy module with no facts"
mkdir -p "$out/st_short"
for f in "$out"/st/*.json; do [ "$(basename "$f")" = calc.json ] || cp "$f" "$out/st_short/"; done
ST="$out/st_short" case_run no_structure 1 "$out/good.toml" -- "structure-missing:calc::"
policy "$out/ghost.toml" "ghost=pure"
case_run no_facts 1 "$out/ghost.toml" -- "facts-missing:ghost::"
if "${RIGOR[@]}" policy-check --policy "$out/good.toml" --facts "$out/facts" > "$out/nost.txt" 2>&1; then
  fail "$CUR: policy-check without --structure passed"
fi
echo "  policy-check without --structure is refused"

begin "red (profile-missing, profile-unknown): info without --require-profiles, an error with it; an unknown name is an error"
policy "$out/missing.toml" "calc=-"
case_run missing 0 "$out/missing.toml" --
case_run missing_req 1 "$out/missing.toml" --require-profiles -- "profile-missing:calc::"
policy "$out/unknown.toml" "calc=bogus"
case_run unknown 1 "$out/unknown.toml" -- "profile-unknown:calc::bogus"

begin "--emit-profiles: the output of a policy with no profiles, pasted back, passes with --require-profiles"
policy "$out/bare.toml" "rd=-" "calc=-" "hdr=-" "task=-" "flag=-" "state=-" "base=-" "top=-" "shape=-" "user=-"
for i in 1 2; do
  "${RIGOR[@]}" policy-check --policy "$out/bare.toml" --facts "$out/facts" --structure "$out/st" \
    --emit-profiles > "$out/emit.$i.txt" 2> "$out/emit.$i.err" || fail "$CUR: emit exited $?" "$out/emit.$i.err"
done
cmp -s "$out/emit.1.txt" "$out/emit.2.txt" || fail "$CUR: emit output is not deterministic"
grep -q 'profile = \["adapter"\]' "$out/emit.1.txt" || fail "$CUR: no adapter line" "$out/emit.1.txt"
sed 's/^/    /' "$out/emit.1.txt"
paste_profiles "$out/emit.1.txt" "$out/bare.toml" "$out/pasted.toml" || fail "$CUR: paste"
case_run pasted 0 "$out/pasted.toml" --require-profiles --

echo "selftest/profiles.sh: all checks passed in $SECONDS s"
