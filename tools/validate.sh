#!/usr/bin/env bash
# Validate a task branch (T044): run every selftest and print one summary table. Run it in the orchestrator's val worktree, already
# merged with main. It never merges, pushes, fetches, or reads agent output.
#
#   tools/validate.sh [--dry-run] [--full] BRANCH   BRANCH is any revision (the val worktree's HEAD is fine)
#   --full: what it always does; the nightly run on main says it
#
# Logs: $TMPDIR/validate/<selftest>.log (TMPDIR defaults to /var/tmp). Exit 0 only if every selftest exited 0.
# Needs bash and git. See docs/validation.md.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 2
export TMPDIR="${TMPDIR:-/var/tmp}"

usage() { echo "usage: tools/validate.sh [--dry-run] [--full] BRANCH" >&2; exit 2; }
dry=0
branch=""
for arg in "$@"; do
  case "$arg" in
    --dry-run) dry=1 ;;
    --full) ;;
    -*) usage ;;
    *) [ -z "$branch" ] || usage; branch="$arg" ;;
  esac
done
[ -n "$branch" ] || usage

head="$(git rev-parse --verify --quiet "$branch^{commit}")" || { echo "validate.sh: no such revision: $branch" >&2; exit 2; }
logdir="$TMPDIR/validate"
mkdir -p "$logdir" || exit 2

# Lanes run in parallel with each other. Selftests that build in THIS project root share one Buck2 daemon and read
# `buck2 log what-ran` (the last command of the root), so they run one after another in lane "root". grade and
# canaries and tripwires work in their own clones; files does not use Buck2.
root_lane=(product_checks profiles require ctest perf toolchain android fuzz sim sanmodes structure mutate third_party catalog event_module)
other_lanes=(files grade canaries tripwires no_py_image)
selected=("${root_lane[@]}" "${other_lanes[@]}")

command_of() {
  case "$1" in
    canaries) echo "selftest/canaries.sh --jobs 32" ;;
    tripwires) echo "selftest/tripwires.sh --jobs 12" ;;
    no_py_image) echo "selftest/no_py_image.sh --or-skip" ;;
    *) echo "selftest/$1.sh" ;;
  esac
}

if [ "$dry" = 1 ]; then
  echo "validate (dry run): branch $branch = ${head:0:12}"
  echo "logs in: $logdir/<selftest>.log"
  echo "lane root (in order): ${root_lane[*]}"
  for n in "${other_lanes[@]}"; do echo "lane $n"; done
  for n in "${selected[@]}"; do echo "  $n: $(command_of "$n")"; done
  exit 0
fi

rm -f "$logdir"/*.log "$logdir"/*.result

run_one() {
  local name="$1" start=$SECONDS code command
  read -ra command <<< "$(command_of "$name")"
  "${command[@]}" > "$logdir/$name.log" 2>&1
  code=$?
  echo "$code $((SECONDS - start))" > "$logdir/$name.result"
}

pids=()
for n in "${other_lanes[@]}"; do run_one "$n" & pids+=($!); done
( for n in "${root_lane[@]}"; do run_one "$n"; done ) &
pids+=($!)
for p in "${pids[@]}"; do wait "$p"; done

status=0
printf '%-16s %5s %7s  %s\n' selftest exit seconds "last line"
for n in "${selected[@]}"; do
  if [ -r "$logdir/$n.result" ]; then
    read -r code secs < "$logdir/$n.result"
  else
    code="?"; secs="?"
  fi
  last="$(grep -v '^[[:space:]]*$' "$logdir/$n.log" 2>/dev/null | tail -n 1 | cut -c1-120)"
  printf '%-16s %5s %7s  %s\n' "$n" "$code" "$secs" "$last"
  [ "$code" = 0 ] || status=1
done
[ "$status" = 0 ] && echo "validate: all selftests passed" || echo "validate: FAILED (logs in $logdir)"
exit "$status"
