#!/bin/sh
# Line and branch coverage of rigor-c by its own tests:  native/tools/coverage.sh OUT_DIR
# Builds the programs with clang's source coverage (native/tools/cc_build.sh release, unoptimised, the frame limit off), runs
# native/tools/test.sh on them without the replay sandbox, and writes OUT_DIR/report.txt (per file) and OUT_DIR/directories.tsv
# (per directory of native/). Every process writes its profile to a path built into the programs, so a test that clears the
# environment or changes directory still counts; the profiles of one program merge into a few pool files as they are written.
# The LLVM tools are those of the pinned toolchain's major version (19); LLVM_SUFFIX changes it ("-19").
set -eu
out="$1"
here="$(cd "$(dirname "$0")/.." && pwd)"
suffix="${LLVM_SUFFIX:--19}"
mkdir -p "$out/profiles"
out="$(cd "$out" && pwd)"
rm -f "$out"/profiles/*.profraw
cat > "$out/cc" <<EOF
#!/bin/sh
exec clang$suffix "\$@" -O0 -Wno-frame-larger-than -fprofile-instr-generate='$out/profiles/%4m.profraw' -fcoverage-mapping
EOF
chmod +x "$out/cc"
CC="$out/cc" "$here/tools/cc_build.sh" release "$out/build"
code=0
REPLAY_SANDBOX=none "$here/tools/test.sh" "$out/build" > "$out/test.log" 2>&1 || code=$?
echo "coverage.sh: native/tools/test.sh exit $code (log: $out/test.log)"
"llvm-profdata$suffix" merge -sparse -o "$out/all.profdata" "$out"/profiles/*.profraw
programs=""
for program in "$out"/build/*; do
  if [ ! -f "$program" ] || [ ! -x "$program" ]; then continue; fi
  programs="${programs:+$programs -object }$program"
done
# shellcheck disable=SC2086 # one -object word pair per program
"llvm-cov$suffix" report -instr-profile="$out/all.profdata" $programs "$here" > "$out/report.txt"
# shellcheck disable=SC2086
"llvm-cov$suffix" export -summary-only -instr-profile="$out/all.profdata" $programs "$here" > "$out/summary.json"
jq -r --arg root "$here/" '[.data[0].files[] | select(.filename | startswith($root))
    | {directory: (.filename | ltrimstr($root) | split("/")[0]), lines: .summary.lines, branches: .summary.branches}]
  | group_by(.directory)[] | {directory: .[0].directory, lines: (map(.lines.count) | add), lines_covered: (map(.lines.covered) | add),
      branches: (map(.branches.count) | add), branches_covered: (map(.branches.covered) | add)}
  | [.directory, .lines, .lines_covered, (if .lines > 0 then .lines_covered * 1000 / .lines | floor / 10 else 0 end),
     .branches, .branches_covered, (if .branches > 0 then .branches_covered * 1000 / .branches | floor / 10 else 0 end)]
  | @tsv' "$out/summary.json" > "$out/directories.tsv"
printf 'directory\tlines\tcovered\t%%\tbranches\tcovered\t%%\n'
cat "$out/directories.tsv"
exit "$code"
