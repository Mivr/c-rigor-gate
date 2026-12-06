#!/bin/sh
# Build rigor-c with a plain compiler, without Buck2 (CI, or a host without the farm):
#   native/tools/cc_build.sh [release|san] [OUT_DIR]
# The flags are those of native/c.bzl; keep the two in step.
set -eu
mode="${1:-release}"
out="${2:-out/$mode}"
cc="${CC:-cc}"
here="$(cd "$(dirname "$0")/.." && pwd)"
sealed="-std=c17 -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow -Wcast-qual -Wcast-align
 -Wcast-function-type -Wvla -Wexpansion-to-defined -Wframe-larger-than=512 -Wformat=2 -Wnull-dereference
 -Wimplicit-fallthrough"
case "$mode" in
  release) flags="-O2 -ftrivial-auto-var-init=zero -fstrict-flex-arrays=3"; link="" ;;
  san) flags="-O1 -g -fsanitize=address,undefined,leak -fno-sanitize-recover=all -fno-omit-frame-pointer"
       link="-fsanitize=address,undefined,leak" ;;
  *) echo "cc_build.sh: mode must be release or san" >&2; exit 2 ;;
esac
mkdir -p "$out/obj"
# compile PREFIX SOURCE...: one object per source, at most JOBS compilers at a time (default 6).
compile() {
  prefix="$1"
  shift
  export cc flags sealed here out prefix
  # shellcheck disable=SC2016 # the script of sh has its own variables
  printf '%s\n' "$@" | xargs -P "${JOBS:-6}" -I '{}' sh -c \
    '"$cc" $flags $sealed -I"$here/src" -I"$here/scan" -I"$here/command" -I"$here/grade" -I"$here/generate" -I"$here/mutate" -I"$here/isolate" -I"$here/fuzz" -c "$1" -o "$out/obj/$prefix$(basename "$1" .c).o"' sh '{}' ||
    { echo "cc_build.sh: compilation failed" >&2; exit 1; }
}
compile "" "$here"/src/*.c
objects=""
for source in "$here"/src/*.c; do
  objects="$objects $out/obj/$(basename "$source" .c).o"
done
compile "scan-" "$here"/scan/*.c
scan_objects=""
for source in "$here"/scan/*.c; do
  scan_objects="$scan_objects $out/obj/scan-$(basename "$source" .c).o"
done
compile "command-" "$here"/command/*.c
command_objects=""
for source in "$here"/command/*.c; do
  command_objects="$command_objects $out/obj/command-$(basename "$source" .c).o"
done
library_objects="$(echo "$objects" | tr ' ' '\n' | grep -v '/main\.o$' | tr '\n' ' ')"
scan_library_objects="$(echo "$scan_objects" | tr ' ' '\n' | grep -v '/scan-main\.o$' | tr '\n' ' ')"
compile "grade-" "$here"/grade/*.c
grade_objects=""
for source in "$here"/grade/*.c; do
  grade_objects="$grade_objects $out/obj/grade-$(basename "$source" .c).o"
done
# shellcheck disable=SC2086
"$cc" $link -o "$out/rigor" $objects $grade_objects $command_objects $scan_library_objects -lm
# rigor-quick: the same program with the short limits of native/tests/grade/tree_limits_quick.c, for the fault tests of a command that hangs
# shellcheck disable=SC2086
"$cc" $flags $sealed -I"$here/grade" -c "$here/tests/grade/tree_limits_quick.c" -o "$out/obj/test-tree_limits_quick.o"
quick_objects="$(echo "$grade_objects" | tr ' ' '\n' | grep -v '/grade-tree_limits\.o$' | tr '\n' ' ')"
# shellcheck disable=SC2086
"$cc" $link -o "$out/rigor-quick" $objects $quick_objects "$out/obj/test-tree_limits_quick.o" $command_objects $scan_library_objects -lm
# shellcheck disable=SC2086
"$cc" $flags $sealed $link -I"$here/src" -I"$here/command" -o "$out/command-probe" "$here/tests/command/probe.c" $command_objects $scan_library_objects \
  $library_objects -lm
tool_objects=""
tool_mains=""
for directory in generate mutate; do
  sources=""
  for source in "$here/$directory"/*.c; do
    [ -e "$source" ] || continue
    sources="$sources $source"
    object="$out/obj/$directory-$(basename "$source" .c).o"
    case "$source" in *_main.c) tool_mains="$tool_mains $object" ;; *) tool_objects="$tool_objects $object" ;; esac
  done
  # shellcheck disable=SC2086
  [ -z "$sources" ] || compile "$directory-" $sources
done
for main_object in $tool_mains; do
  name="$(basename "$main_object" _main.o)"
  # shellcheck disable=SC2086
  "$cc" $link -o "$out/${name#*-}" "$main_object" $tool_objects $scan_library_objects $library_objects -lm
done
compile "isolate-" "$here"/isolate/*.c "$here"/isolate/test/*.c
# shellcheck disable=SC2086
"$cc" $link -o "$out/isolate_test" "$out"/obj/isolate-*.o
compile "fuzz-" "$here"/fuzz/*.c
compile "fuzztest-" "$here"/fuzz/test/*.c
fixture_cc="${FIXTURE_CC:-clang}"
"$fixture_cc" -g -O1 -fsanitize-coverage=inline-8bit-counters,pc-table -pthread -o "$out/growth_fixture" "$here"/fuzz/test/fixture/*.c
symbolizer="$(command -v llvm-symbolizer || ls -d /usr/lib/llvm-*/bin/llvm-symbolizer | sort -V | tail -1)"
ln -sf "$symbolizer" "$out/llvm-symbolizer"
isolate_library=""
for source in "$here"/isolate/*.c; do
  isolate_library="$isolate_library $out/obj/isolate-$(basename "$source" .c).o"
done
# shellcheck disable=SC2086
"$cc" $link -o "$out/fuzz_supervise" "$out"/obj/fuzz-*.o $isolate_library $library_objects -lm
fuzz_library=""
for source in "$here"/fuzz/*.c; do
  case "$source" in *_main.c) ;; *) fuzz_library="$fuzz_library $out/obj/fuzz-$(basename "$source" .c).o" ;; esac
done
# shellcheck disable=SC2086
"$cc" $link -o "$out/fuzz_test" "$out"/obj/fuzztest-*.o $fuzz_library $isolate_library $library_objects -lm
# shellcheck disable=SC2086
"$cc" $sealed -O0 -fno-inline -o "$out/entries_fixture" "$here/fuzz/fixture/entries_fixture.c"
# shellcheck disable=SC2086
"$cc" $link -o "$out/rigor-scan" $scan_objects $library_objects -lm
# shellcheck disable=SC2086
"$cc" $flags $sealed $link -I"$here/src" -I"$here/scan" -o "$out/scan-probe" "$here/tests/scan/probe.c" $scan_library_objects $library_objects -lm
if [ "$mode" = release ]; then
  # shellcheck disable=SC2086
  "$cc" $flags $sealed -D_GNU_SOURCE -fPIC -shared -o "$out/opens.so" "$here/tests/trace/opens.c" -ldl
  # shellcheck disable=SC2086
  "$cc" $flags $sealed -D_GNU_SOURCE -fPIC -shared -o "$out/failing.so" "$here/tests/trace/failing.c" -ldl
  # shellcheck disable=SC2086
  "$cc" $flags $sealed -D_GNU_SOURCE -I"$here/src" -o "$out/sweep" "$here/tests/trace/sweep.c" $library_objects -lm
fi
helpers=""
for helper in "$here"/tests/*.c; do
  case "$helper" in *_test.c) continue ;; esac
  [ -e "$helper" ] || continue
  # shellcheck disable=SC2086
  "$cc" $flags $sealed -I"$here/src" -I"$here/tests" -c "$helper" -o "$out/obj/test-$(basename "$helper" .c).o"
  helpers="$helpers $out/obj/test-$(basename "$helper" .c).o"
done
for test_source in "$here"/tests/*_test.c; do
  [ -e "$test_source" ] || continue
  name="$(basename "$test_source" .c)"
  # shellcheck disable=SC2086
  "$cc" $flags $sealed $link -I"$here/src" -I"$here/scan" -I"$here/grade" -I"$here/tests" -o "$out/$name" "$test_source" $helpers "$out/obj/grade-archive.o" $scan_library_objects $library_objects -lm
done
# shellcheck disable=SC2086
"$cc" $flags $sealed $link -I"$here/src" -o "$out/scopes_cases" "$here/scopes_test/scopes_test.c" $library_objects -lm
echo "$out/rigor"
