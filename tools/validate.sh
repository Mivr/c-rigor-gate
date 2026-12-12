#!/usr/bin/env bash
# Validate a task branch (T044): run every selftest and print one summary table. Run it in the orchestrator's val worktree, already
# merged with main. It never merges, pushes, fetches, or reads agent output.
#
#   tools/validate.sh [--dry-run] [--full] [--root-lanes 1|2] [--only NAME,...] BRANCH   BRANCH is any revision (the val worktree's HEAD is fine)
#   --full: what it always does; the nightly run on main says it
#   --root-lanes 2 (the default): the selftests of second_root run beside the rest of the root lane, in a worktree of BRANCH with its own Buck2
#   daemon; --root-lanes 1 runs the whole root lane in this one
#   --only NAME,...: only these selftests, each in its lane as always (a hosted runner runs a shard of them; .github/workflows/selftests.yml)
#   VALIDATE_CANARY_JOBS (32) and VALIDATE_TRIPWIRE_JOBS (12): the grades that canaries and tripwires run at once
#   VALIDATE_SIM_PART (unset): 1 or 2 runs only that part of selftest/sim.sh (sim.sh --part), as a hosted shard does
#   VALIDATE_NATIVE_JOBS (4): the recorded-case streams that native_tests replays at once
#
# Logs: $TMPDIR/validate/<selftest>.log (TMPDIR defaults to /var/tmp). Exit 0 only if every selftest exited 0.
# Needs bash and git. See docs/validation.md.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 2
export TMPDIR="${TMPDIR:-/var/tmp}"

usage() { echo "usage: tools/validate.sh [--dry-run] [--full] [--root-lanes 1|2] [--only NAME,...] BRANCH" >&2; exit 2; }
dry=0
branch=""
root_lanes=2
only=""
while [ $# -gt 0 ]; do
  case "$1" in
    --dry-run) dry=1 ;;
    --full) ;;
    --root-lanes) shift; case "${1:-}" in 1|2) root_lanes=$1 ;; *) usage ;; esac ;;
    --only) shift; only="${1:-}"; [ -n "$only" ] || usage ;;
    -*) usage ;;
    *) [ -z "$branch" ] || usage; branch="$1" ;;
  esac
  shift
done
[ -n "$branch" ] || usage

head="$(git rev-parse --verify --quiet "$branch^{commit}")" || { echo "validate.sh: no such revision: $branch" >&2; exit 2; }
logdir="$TMPDIR/validate"
mkdir -p "$logdir" || exit 2

# Lanes run in parallel with each other. Selftests that build in THIS project root share one Buck2 daemon and read
# `buck2 log what-ran` (the last command of the root), so they run one after another in lane "root". grade and
# canaries and tripwires work in their own clones; files does not use Buck2.
root_lane=(product_checks profiles require ctest perf toolchain android fuzz sim sanmodes structure mutate third_party check_classes debt)
# With --root-lanes 2 these leave the root lane and run, in the same order, from a second worktree of the branch: another project
# root, so another Buck2 daemon and another `buck2 log what-ran`. Each list takes about half of the root lane's time on the farm.
second_root=(toolchain android fuzz sim sanmodes structure mutate)
other_lanes=(files grade canaries tripwires no_py_image native_tests)
selected=("${root_lane[@]}" "${other_lanes[@]}")
first_root=("${root_lane[@]}")
if [ "$root_lanes" = 2 ]; then
  first_root=()
  for n in "${root_lane[@]}"; do [[ " ${second_root[*]} " = *" $n "* ]] || first_root+=("$n"); done
fi
if [ -n "$only" ]; then
  for n in ${only//,/ }; do [[ " ${selected[*]} " = *" $n "* ]] || { echo "validate.sh: no selftest $n" >&2; exit 2; }; done
  kept() { local n; for n; do [[ ",$only," = *",$n,"* ]] && printf "%s " "$n"; done; }
  read -ra selected <<< "$(kept "${selected[@]}")"
  read -ra first_root <<< "$(kept "${first_root[@]}")"
  read -ra second_root <<< "$(kept "${second_root[@]}")"
  read -ra other_lanes <<< "$(kept "${other_lanes[@]}")"
  [ "${#second_root[@]}" -gt 0 ] || root_lanes=1
fi
root2="$logdir/root2"

command_of() {
  case "$1" in
    canaries) echo "selftest/canaries.sh --jobs ${VALIDATE_CANARY_JOBS:-32}" ;;
    tripwires) echo "selftest/tripwires.sh --jobs ${VALIDATE_TRIPWIRE_JOBS:-12}" ;;
    no_py_image) echo "selftest/no_py_image.sh --or-skip" ;;
    sim) echo "selftest/sim.sh${VALIDATE_SIM_PART:+ --part $VALIDATE_SIM_PART}" ;;
    native_tests) echo "selftest/native_tests.sh --jobs ${VALIDATE_NATIVE_JOBS:-4} $head" ;;
    *) echo "selftest/$1.sh" ;;
  esac
}

if [ "$dry" = 1 ]; then
  echo "validate (dry run): branch $branch = ${head:0:12}"
  echo "logs in: $logdir/<selftest>.log"
  echo "lane root (in order): ${first_root[*]}"
  [ "$root_lanes" = 1 ] || echo "lane root2 (in order, in a worktree at $root2): ${second_root[*]}"
  for n in "${other_lanes[@]}"; do echo "lane $n"; done
  for n in "${selected[@]}"; do echo "  $n: $(command_of "$n")"; done
  exit 0
fi

rm -f "$logdir"/*.log "$logdir"/*.result

run_one() { # run_one NAME [DIR]: the selftest NAME, from the project root DIR (this one by default)
  local name="$1" start=$SECONDS code command
  read -ra command <<< "$(command_of "$name")"
  (cd "${2:-$root}" && exec "${command[@]}") > "$logdir/$name.log" 2>&1 < /dev/null
  code=$?
  echo "$code $((SECONDS - start))" > "$logdir/$name.result"
}
run_lane() { # run_lane DIR NAME...: the selftests NAME one after the other, from the project root DIR
  local dir=$1 n
  shift
  for n; do run_one "$n" "$dir"; done
}
start_lane() { # start_lane DIR NAME...: run_lane as a job, so in a process group of its own, which stop() ends with all that runs in it
  set -m
  run_lane "$@" &
  pids+=($!)
  set +m
}

drop_root2() { # the second worktree and its Buck2 daemon go, however this script ends
  [ "$root_lanes" = 2 ] && [ -d "$root2" ] || return 0
  (cd "$root2" && tools/buck2 kill) > /dev/null 2>&1
  git worktree remove --force "$root2" > /dev/null 2>&1
  rm -rf "$root2"
  git worktree prune
}
# shellcheck disable=SC2317 # stop runs from the traps below
stop() { # stop SIGNAL_NUMBER: end every lane's process group (the lane, its selftest and their children), and exit as killed by that signal
  local p
  trap - INT TERM
  for p in "${pids[@]}"; do kill -- "-$p" 2> /dev/null; done
  exit $((128 + $1))
}
pids=()
trap drop_root2 EXIT
trap "stop 2" INT
trap "stop 15" TERM
for n in "${other_lanes[@]}"; do start_lane "$root" "$n"; done
start_lane "$root" "${first_root[@]}"
if [ "$root_lanes" = 2 ]; then
  rm -rf "$root2" && git worktree prune
  if git worktree add -q --detach "$root2" "$head" > "$logdir/root2.setup" 2>&1; then
    start_lane "$root2" "${second_root[@]}"
  else
    for n in "${second_root[@]}"; do cp "$logdir/root2.setup" "$logdir/$n.log"; echo "2 0" > "$logdir/$n.result"; done
  fi
fi
for p in "${pids[@]}"; do wait "$p"; done
drop_root2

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
