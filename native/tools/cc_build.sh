#!/bin/sh
# Build rigor-c with a plain compiler, without Buck2 (CI, or a host without the farm):
#   native/tools/cc_build.sh [release|san] [OUT_DIR]
# The modules come from native/modules (docs/modules.md): each module but
# those of kind tests is compiled with its own directory and those of its deps on the include path, as Buck2 does, and becomes the archive
# OUT_DIR/lib/NAME.a. Every program links its entry (main.c, or NAME_main.c for the program NAME) and the archives, users before deps.
# The flags are read from native/c.bzl, the file the Buck2 build uses, so the two cannot drift (#559).
#   native/tools/cc_build.sh flags|link [release|san]    print the compile or the link flags it would use, and nothing else
# A release build also has the trace shims (OUT_DIR/opens.so, failing.so and sweep) unless CC_BUILD_TRACE=0. OUT_DIR/mode says what it built,
#   MODE TRACE   (release 1, release 0 or san 0), and native/tools/test.sh reads it.
# AR (default ar) makes the archives; llvm-ar of the pinned toolchain does as well.
# Without CC it uses the clang of the pinned toolchain (toolchains/BUCK) when that major version is installed, else cc:
# another compiler or major version gives other warnings (clang 19 refuses a file without a final newline, 22 does not).
set -eu
here="$(cd "$(dirname "$0")/.." && pwd)"
rules="$here/c.bzl"
# Each block of native/c.bzl that it reads must have exactly the form below, line by line, or it refuses to build (exit 2):
#   SEALED_HEAD = [  /  "FLAG",  /  ]        _SAN = "FLAG"        _COMPILE_BY_MODE = {  /  "MODE": [ITEM, ...],  /  }
# where ITEM is "FLAG" or _SAN; the same for _LINK_BY_MODE. A comment, a blank line or a `] + [...]` is another form.
refuse() { echo "cc_build.sh: $1 of $rules does not have the form that cc_build.sh reads" >&2; exit 2; }
# sealed_flags: the flags of SEALED_HEAD, one line
sealed_flags() {
  awk '$0 == "SEALED_HEAD = [" { on = 1; next }
    on && $0 == "]" { done = 1; exit }
    on && /^    "[^" #]+",$/ { gsub(/^    "|",$/, ""); printf "%s ", $0; next }
    on { exit }
    END { exit done ? 0 : 2 }' "$rules"
}
# sanitizer_flag: the value of _SAN
sanitizer_flag() {
  awk '/^_SAN[ =]/ { count++; if ($0 !~ /^_SAN = "[^" #]+"$/) count = 2; value = $0 }
    END { if (count != 1) exit 2; gsub(/^_SAN = "|"$/, "", value); print value }' "$rules"
}
# mode_flags BLOCK MODE: the flags of MODE in the dictionary BLOCK, with _SAN written out, one line
mode_flags() {
  awk -v block="$1" -v mode="$2" -v san="$sanitizers" '$0 == block " = {" { on = 1; next }
    on && $0 == "}" { done = 1; exit }
    on && /^    "[^" #]+": \[(("[^" #]+"|_SAN)(, ("[^" #]+"|_SAN))*)\],$/ {
      line = $0; sub(/^    "/, "", line); key = substr(line, 1, index(line, "\"") - 1)
      sub(/^[^[]*\[/, "", line); sub(/\],$/, "", line); gsub(/"/, "", line); gsub(/, /, " ", line); gsub(/_SAN/, san, line)
      if (key == mode) { found++; print line }
      next }
    on { exit }
    END { exit done && found == 1 ? 0 : 2 }' "$rules"
}
sealed="$(sealed_flags)" || refuse SEALED_HEAD
sanitizers="$(sanitizer_flag)" || refuse _SAN
release_flags="$(mode_flags _COMPILE_BY_MODE DEFAULT)" || refuse _COMPILE_BY_MODE
san_flags="$(mode_flags _COMPILE_BY_MODE toolchains//:san)" || refuse _COMPILE_BY_MODE
release_link="$(mode_flags _LINK_BY_MODE DEFAULT)" || refuse _LINK_BY_MODE
san_link="$(mode_flags _LINK_BY_MODE toolchains//:san)" || refuse _LINK_BY_MODE
case " $sealed" in *" -Werror "*) ;; *) refuse "SEALED_HEAD (it has no -Werror)" ;; esac
if [ "${1:-}" = flags ] || [ "${1:-}" = link ]; then
  # shellcheck disable=SC2086 # one line of words
  case "$1 ${2:-release}" in
    "flags release") echo $release_flags $sealed ;;
    "flags san") echo $san_flags $sealed ;;
    "link release") echo $release_link ;;
    "link san") echo $san_link ;;
    *) exit 2 ;;
  esac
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
  release) flags="$release_flags"; link="$release_link" ;;
  san) flags="$san_flags"; link="$san_link" ;;
  *) echo "cc_build.sh: mode must be release or san" >&2; exit 2 ;;
esac
trace=0
[ "$mode" = san ] || trace="${CC_BUILD_TRACE:-1}"
case "$trace" in 0 | 1) ;; *) echo "cc_build.sh: CC_BUILD_TRACE must be 0 or 1" >&2; exit 2 ;; esac
mkdir -p "$out/obj" "$out/lib"
rm -f -- "$out/mode" "$out/opens.so" "$out/failing.so" "$out/sweep"
root="$(cd "$here/.." && pwd)"
modules_file="${MODULES:-$here/modules}"

# The modules to compile, users before deps (tsort of the dep edges), and the include path of each.
awk '$1 == "module" { module = $2 } $1 == "kind" { built = $2 != "tests"; if (built) print module, module } $1 == "dep" && built { print module, $2 }' "$modules_file" |
  tsort > "$out/order"
tag() { echo "${1#native/}" | tr / -; }
includes() { # includes MODULE: -I of the module and of its direct deps
  awk -v module="$1" -v root="$root" '$1 == "module" { current = $2; if (current == module) print "-I" root "/" current }
    $1 == "dep" && current == module { print "-I" root "/" $2 }' "$modules_file" | tr '\n' ' ' | sed 's/ $//'
}
all_includes=$(sed "s|^|-I$root/|" "$out/order" | tr '\n' ' ')

# One line per source, OBJECT SOURCE FLAG..., compiled at most JOBS at a time (default 6).
: > "$out/compile"
while IFS= read -r module; do
  for source in "$root/$module"/*.c; do
    [ -e "$source" ] || continue
    echo "$out/obj/$(tag "$module")-$(basename "$source" .c).o $source $(includes "$module")" >> "$out/compile"
  done
done < "$out/order"
export cc flags sealed
# shellcheck disable=SC2016 # the script of sh has its own variables
xargs -P "${JOBS:-6}" -L 1 sh -c 'object=$1 source=$2; shift 2; "$cc" $flags $sealed "$@" -c "$source" -o "$object"' sh < "$out/compile" ||
  { echo "cc_build.sh: compilation failed" >&2; exit 1; }

archives=""
while IFS= read -r module; do
  name="$out/lib/$(tag "$module").a"
  rm -f "$name"
  members=""
  for source in "$root/$module"/*.c; do
    case "$source" in */main.c | *_main.c | "") continue ;; esac
    [ -e "$source" ] || continue
    members="$members $out/obj/$(tag "$module")-$(basename "$source" .c).o"
  done
  [ -z "$members" ] && continue
  # shellcheck disable=SC2086
  "${AR:-ar}" qcsD "$name" $members
  archives="$archives $name"
done < "$out/order"

program() { # program NAME OBJECT...: OBJECT... and every archive
  name="$1"
  shift
  # shellcheck disable=SC2086
  "$cc" -o "$out/$name" "$@" $archives $link
}
test_program() { # test_program NAME SOURCE [FLAG...]: a test of native/tests with every module on the include path
  name="$1" source="$2"
  shift 2
  # shellcheck disable=SC2086
  "$cc" $flags $sealed "$@" $all_includes -I"$here/tests" -o "$out/$name" "$source" $helpers $archives $link
}

program rigor "$out/obj/rigor-main.o"
# rigor-quick: the same program with the short limits of native/tests/grade/tree_limits_quick.c, for the fault tests of a command that hangs.
# Its tree_limits comes before the archives, so the one of native/grade is not taken.
# shellcheck disable=SC2086
"$cc" $flags $sealed -I"$here/grade" -c "$here/tests/grade/tree_limits_quick.c" -o "$out/obj/test-tree_limits_quick.o"
program rigor-quick "$out/obj/rigor-main.o" "$out/obj/test-tree_limits_quick.o"
program rigor-scan "$out/obj/scan-main.o"
for entry in "$out"/obj/*_main.o; do
  [ -e "$entry" ] || continue
  name="$(basename "$entry" _main.o)"
  program "${name#*-}" "$entry"
done

helpers=""
for helper in "$here"/tests/*.c; do
  case "$helper" in *_test.c) continue ;; esac
  [ -e "$helper" ] || continue
  # shellcheck disable=SC2086
  "$cc" $flags $sealed $all_includes -I"$here/tests" -c "$helper" -o "$out/obj/test-$(basename "$helper" .c).o"
  helpers="$helpers $out/obj/test-$(basename "$helper" .c).o"
done
test_program command-probe "$here/tests/command/probe.c"
test_program scan-probe "$here/tests/scan/probe.c"
test_program seccomp-run "$here/tests/grade/seccomp_run.c"
if [ "$trace" = 1 ]; then
  # shellcheck disable=SC2086
  "$cc" $flags $sealed -D_GNU_SOURCE -fPIC -shared -o "$out/opens.so" "$here/tests/trace/opens.c" -ldl
  # shellcheck disable=SC2086
  "$cc" $flags $sealed -D_GNU_SOURCE -fPIC -shared -o "$out/failing.so" "$here/tests/trace/failing.c" -ldl
  test_program sweep "$here/tests/trace/sweep.c" -D_GNU_SOURCE
fi
for test_source in "$here"/tests/*_test.c; do
  [ -e "$test_source" ] || continue
  test_program "$(basename "$test_source" .c)" "$test_source"
done
test_program scopes_cases "$here/scopes_test/scopes_test.c"
test_program events_cases "$here/events_test/events_test.c"
test_program catalog_cases "$here/scan/catalog_tests/catalog_test.c"
# native/isolate/test: the program isolate_test, from its cases and the archives (as //native/isolate/test).
cases=""
for source in "$here"/isolate/test/*.c; do
  object="$out/obj/isolate-test-$(basename "$source" .c).o"
  # shellcheck disable=SC2086,SC2046
  "$cc" $flags $sealed $(includes native/isolate) -I"$here/isolate/test" -c "$source" -o "$object"
  cases="$cases $object"
done
# shellcheck disable=SC2086
"$cc" -o "$out/isolate_test" $cases $archives $link
echo "$mode $trace" > "$out/mode"
echo "$out/rigor"
