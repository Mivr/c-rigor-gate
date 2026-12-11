#!/bin/sh
# Build rigor-c with a plain compiler, without Buck2 (CI, or a host without the farm):
#   native/tools/cc_build.sh [release|san] [OUT_DIR]
# The flags are those of native/c.bzl; keep the two in step. The modules come from native/modules (docs/modules.md): each module but
# those of kind tests is compiled with its own directory and those of its deps on the include path, as Buck2 does, and becomes the archive
# OUT_DIR/lib/NAME.a. Every program links its entry (main.c, or NAME_main.c for the program NAME) and the archives, users before deps.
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
mkdir -p "$out/obj" "$out/lib"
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
  ar qcsD "$name" $members
  archives="$archives $name"
done < "$out/order"

program() { # program NAME OBJECT...: OBJECT... and every archive
  name="$1"
  shift
  # shellcheck disable=SC2086
  "$cc" $link -o "$out/$name" "$@" $archives -lm
}
test_program() { # test_program NAME SOURCE [FLAG...]: a test of native/tests with every module on the include path
  name="$1" source="$2"
  shift 2
  # shellcheck disable=SC2086
  "$cc" $flags $sealed $link "$@" $all_includes -I"$here/tests" -o "$out/$name" "$source" $helpers $archives -lm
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
if [ "$mode" = release ]; then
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
# native/isolate/test: the program isolate_test, from its cases and the archives (as //native/isolate/test).
cases=""
for source in "$here"/isolate/test/*.c; do
  object="$out/obj/isolate-test-$(basename "$source" .c).o"
  # shellcheck disable=SC2086,SC2046
  "$cc" $flags $sealed $(includes native/isolate) -I"$here/isolate/test" -c "$source" -o "$object"
  cases="$cases $object"
done
# shellcheck disable=SC2086
"$cc" $link -o "$out/isolate_test" $cases $archives
echo "$out/rigor"
