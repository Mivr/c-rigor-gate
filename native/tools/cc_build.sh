#!/bin/sh
# Build rigor-c with a plain compiler, without Buck2 (CI, or a host without the farm):
#   native/tools/cc_build.sh [release|san] [OUT_DIR]
# The flags are read from native/c.bzl, the file the Buck2 build uses, so the two cannot drift (#559).
#   native/tools/cc_build.sh flags [release|san]    print the compile flags it would use, and nothing else
# Without CC it uses the clang of the pinned toolchain (toolchains/BUCK) when that major version is installed, else cc:
# another compiler or major version gives other warnings (clang 19 refuses a file without a final newline, 22 does not).
set -eu
here="$(cd "$(dirname "$0")/.." && pwd)"
rules="$here/c.bzl"
# strings LINE: the quoted strings of a line, one per line
strings() { printf '%s\n' "$1" | grep -o '"[^"]*"' | tr -d '"'; }
sealed="$(strings "$(awk '/^SEALED_HEAD = \[/ { on = 1; next } on && /^\]/ { exit } on' "$rules")" | tr '\n' ' ')"
sanitizers="$(strings "$(grep '^_SAN = ' "$rules")")"
# mode KEY: the compile flags of KEY in _COMPILE_BY_MODE, with _SAN written out
mode_flags() { strings "$(grep -o "\"$1\": \\[[^]]*\\]" "$rules" | head -n 1 | sed "s/^\"[^\"]*\": //; s/_SAN/\"$sanitizers\"/")" | tr '\n' ' '; }
release_flags="$(mode_flags DEFAULT)"
san_flags="$(mode_flags toolchains//:san)"
case " $sealed" in *" -Werror "*) ;; *) echo "cc_build.sh: no -Werror in SEALED_HEAD of $rules; its format changed" >&2; exit 2 ;; esac
case "$release_flags $sanitizers $san_flags" in *-O2*-fsanitize=*-O1*) ;; *) echo "cc_build.sh: the modes of $rules could not be read" >&2; exit 2 ;; esac
if [ "${1:-}" = flags ]; then
  # shellcheck disable=SC2086 # one line of words
  case "${2:-release}" in release) echo $release_flags $sealed ;; san) echo $san_flags $sealed ;; *) exit 2 ;; esac
  exit 0
fi
mode="${1:-release}"
out="${2:-out/$mode}"
pinned="$(grep -o '"bin/clang-[0-9]*"' "$here/../toolchains/BUCK" | head -n 1 | tr -d '"' | sed 's|^bin/||')"
if [ -n "${CC:-}" ]; then
  cc="$CC"
elif command -v "$pinned" > /dev/null 2>&1; then
  cc="$pinned"
else
  cc=cc
  echo "cc_build.sh: $pinned (the pinned toolchain's) is not installed, so cc builds; some warnings differ from the farm's" >&2
fi
case "$mode" in
  release) flags="$release_flags"; link="" ;;
  san) flags="$san_flags"; link="$sanitizers" ;;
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
    '"$cc" $flags $sealed -I"$here/src" -I"$here/scan" -I"$here/command" -I"$here/grade" -I"$here/generate" -I"$here/mutate" -c "$1" -o "$out/obj/$prefix$(basename "$1" .c).o"' sh '{}' ||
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
