#!/usr/bin/env bash
# Validate a task branch the cheap way (T044): run exactly the selftests that tools/affected.py selects for the
# branch's changes against main, and print one summary table. Run it in the orchestrator's val worktree, already
# merged with main. It never merges, pushes, fetches, or reads agent output.
#
#   tools/validate.sh [--dry-run] [--full] BRANCH   BRANCH is any revision (the val worktree's HEAD is fine)
#   --full: as if every file changed (every selftest, the whole canary pack); the nightly run on main
#
# Logs: $TMPDIR/validate/<selftest>.log (TMPDIR defaults to /var/tmp). Exit 0 only if every selftest exited 0.
# Needs bash, git, python3 (stdlib). See docs/validation.md.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 2
export TMPDIR="${TMPDIR:-/var/tmp}"

usage() { echo "usage: tools/validate.sh [--dry-run] [--full] BRANCH" >&2; exit 2; }
dry=0
full=0
branch=""
for arg in "$@"; do
  case "$arg" in
    --dry-run) dry=1 ;;
    --full) full=1 ;;
    -*) usage ;;
    *) [ -z "$branch" ] || usage; branch="$arg" ;;
  esac
done
[ -n "$branch" ] || usage

head="$(git rev-parse --verify --quiet "$branch^{commit}")" || { echo "validate.sh: no such revision: $branch" >&2; exit 2; }
if [ "$full" = 1 ]; then
  base="$(git hash-object -t tree /dev/null)"
else
  base="$(git merge-base main "$head")" || { echo "validate.sh: no merge base with main" >&2; exit 2; }
fi
logdir="$TMPDIR/validate"
mkdir -p "$logdir" || exit 2
canary_plan="$logdir/canaries.plan"
canary_select="$logdir/canaries.select"
base_tools="$logdir/base-tools"
ALL_SELFTESTS=(gate grade mutate structure product_checks toolchain ctest fuzz third_party canaries tripwires trajectory_real
  perf profiles require sanmodes sim android)
GUARDED_RE='^(tools/affected[^/]*|tools/validate\.sh|canaries/runner\.py|selftest/canaries\.sh)$'

# The command of each selftest.
command_of() {
  case "$1" in
    gate) echo "selftest/gate.sh" ;;
    canaries) echo "selftest/canaries.sh --jobs 32 --select $canary_select" ;;
    tripwires) echo "selftest/tripwires.sh --jobs 12" ;;
    trajectory_real) echo "gate/tests/trajectory_real.sh" ;;
    grade|mutate|structure|product_checks|toolchain|ctest|fuzz|third_party|perf|profiles|require|sanmodes|sim|android) echo "selftest/$1.sh" ;;
    *) echo "validate.sh: unknown selftest $1" >&2; return 1 ;;
  esac
}

# Lanes run in parallel with each other. Selftests that build in THIS project root share one Buck2 daemon and read
# `buck2 log what-ran` (the last command of the root), so they run one after another in lane "root". grade and
# canaries and tripwires work in their own clones; gate and trajectory_real do not use Buck2.
have() { printf '%s\n' "$selected" | grep -qx "$1"; }

base_tools() {
  local name
  rm -rf "$base_tools" && mkdir -p "$base_tools" || return 1
  for name in affected.py affected.toml affected_canaries.py affected_canaries.toml; do
    git show "$base:tools/$name" > "$base_tools/$name" 2>/dev/null || rm -f "$base_tools/$name"
  done
}

base_has() {
  local name
  for name in "$@"; do [ -s "$base_tools/$name" ] || return 1; done
}

whole_pack_plan() {
  local dir
  for dir in canaries/*/; do
    [ -f "$dir/expect.json" ] && printf 'run\t%s\t%s\n' "$(basename "$dir")" "$1"
  done
  return 0
}

base_selftests() {
  local git_dir
  base_has affected.py affected.toml || return 1
  git_dir="$(git rev-parse --absolute-git-dir)" || return 1
  GIT_DIR="$git_dir" python3 -I "$base_tools/affected.py" "$base" "$head"
}

in_pack_order() {
  local n
  for n in "${ALL_SELFTESTS[@]}"; do printf '%s\n' "$1" | grep -qx "$n" && echo "$n"; done
  return 0
}

guarded_change() {
  git diff --name-only --no-renames "$base" "$head" -- | grep -Eq "$GUARDED_RE"
}

choose_selftests() {
  local chosen
  if chosen="$(base_selftests)" && [ -n "$chosen" ]; then
    selection_source="the merge base's tools/affected.py and tools/affected.toml (${base:0:12})"
  else
    chosen="$(printf '%s\n' "${ALL_SELFTESTS[@]}")"
    selection_source="every selftest: no usable tools/affected.py at the merge base ${base:0:12} (fail closed)"
    [ "$full" = 0 ] || selection_source="every selftest: --full"
  fi
  if guarded_change; then
    chosen="$(printf '%s\n' "$chosen" canaries tripwires)"
    selection_source="$selection_source; canaries and tripwires forced: the change touches the selection itself"
  fi
  selected="$(in_pack_order "$chosen")"
}

plan_canaries() {
  local code
  if ! base_has affected.py affected.toml affected_canaries.py affected_canaries.toml; then
    whole_pack_plan "no selection tool at the merge base ${base:0:12} (whole pack)" > "$canary_plan" || return 1
  else
    python3 -I "$base_tools/affected_canaries.py" --repo "$root" --why "$base" "$head" > "$canary_plan"
    code=$?
    [ "$code" = 0 ] || whole_pack_plan "the merge base's selection tool exited $code (whole pack)" > "$canary_plan" || return 1
  fi
  awk -F'\t' '$1 == "run" { print $2 }' "$canary_plan" > "$canary_select"
}

canary_summary() {
  local ran total
  ran="$(grep -c '^run' "$canary_plan")"
  total="$(wc -l < "$canary_plan")"
  echo "canaries: grading $ran of $total, skipping $((total - ran)); every canary and its reason: $canary_plan"
  awk -F'\t' '$1 == "run" { print $3 }' "$canary_plan" | sort | uniq -c | sort -rn | head -n 12
}

base_tools || { echo "validate.sh: cannot write $base_tools" >&2; exit 2; }
selection_source=""
selected=""
choose_selftests
[ -n "$selected" ] || { echo "validate.sh: no selftest selected" >&2; exit 2; }
if have canaries; then
  plan_canaries || { echo "validate.sh: cannot write the canary plan" >&2; exit 2; }
fi
ROOT_ORDER=(product_checks profiles require ctest perf toolchain android fuzz sim sanmodes structure mutate third_party)
root_lane=()
for n in "${ROOT_ORDER[@]}"; do have "$n" && root_lane+=("$n"); done
other_lanes=()
for n in gate grade canaries tripwires trajectory_real; do have "$n" && other_lanes+=("$n"); done

if [ "$dry" = 1 ]; then
  echo "validate (dry run): branch $branch = ${head:0:12}, base ${base:0:12}$([ "$full" = 1 ] && echo " (empty tree: --full)")"
  echo "selected: $(printf '%s\n' "$selected" | tr '\n' ' ')"
  echo "selftests chosen by: $selection_source"
  echo "logs in: $logdir/<selftest>.log"
  [ "${#root_lane[@]}" -eq 0 ] || echo "lane root (in order): ${root_lane[*]}"
  for n in "${other_lanes[@]}"; do echo "lane $n"; done
  while IFS= read -r n; do echo "  $n: $(command_of "$n")"; done <<<"$selected"
  ! have canaries || canary_summary
  exit 0
fi

rm -f "$logdir"/*.log "$logdir"/*.result

run_one() {
  local name="$1" cmd start code
  cmd="$(command_of "$name")" || return 1
  start=$SECONDS
  $cmd > "$logdir/$name.log" 2>&1
  code=$?
  echo "$code $((SECONDS - start))" > "$logdir/$name.result"
}

pids=()
for n in "${other_lanes[@]}"; do run_one "$n" & pids+=($!); done
if [ "${#root_lane[@]}" -gt 0 ]; then
  ( for n in "${root_lane[@]}"; do run_one "$n"; done ) &
  pids+=($!)
fi
for p in "${pids[@]}"; do wait "$p"; done

status=0
printf '%-16s %5s %7s  %s\n' selftest exit seconds "last line"
while IFS= read -r n; do
  if [ -r "$logdir/$n.result" ]; then
    read -r code secs < "$logdir/$n.result"
  else
    code="?"; secs="?"
  fi
  last="$(grep -v '^[[:space:]]*$' "$logdir/$n.log" 2>/dev/null | tail -n 1 | cut -c1-120)"
  printf '%-16s %5s %7s  %s\n' "$n" "$code" "$secs" "$last"
  [ "$code" = 0 ] || status=1
done <<<"$selected"
echo "selftests chosen by: $selection_source"
! have canaries || canary_summary
[ "$status" = 0 ] && echo "validate: all selected selftests passed" || echo "validate: FAILED (logs in $logdir)"
exit "$status"
