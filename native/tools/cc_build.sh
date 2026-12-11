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
  release) flags="-O2 -ftrivial-auto-var-init=zero -fstrict-flex-arrays=3"; link=""; vendored="-O2" ;;
  san) flags="-O1 -g -fsanitize=address,undefined,leak -fno-sanitize-recover=all -fno-omit-frame-pointer"
       link="-fsanitize=address,undefined,leak"; vendored="$flags" ;;
  *) echo "cc_build.sh: mode must be release or san" >&2; exit 2 ;;
esac
mkdir -p "$out/obj"
# The SHA-256 of the pinned mbedTLS (the library mbedtls_sha256 of third_party/mbedtls/BUCK): its two files, with the flags of
# rules/third_party.bzl and the gate's configuration of it.
vendor="$(bash "$here/tools/third_party.sh" mbedtls "$out/third_party/mbedtls")"
config="$here/../third_party/mbedtls"
for source in sha256 platform_util; do
  # shellcheck disable=SC2086
  "$cc" $vendored -std=c17 -w -isystem "$vendor/include" -I"$config" "-DMBEDTLS_CONFIG_FILE=<gate_sha256_config.h>" \
    -c "$vendor/library/$source.c" -o "$out/obj/mbedtls-$source.o"
done
# PCRE2 (third_party/pcre2/BUCK): its _SRCS and defines, with the flags of rules/third_party.bzl; the gate's programs read pcre2.h.
pcre2="$(bash "$here/tools/third_party.sh" pcre2 "$out/third_party/pcre2")"
pcre2_build="$here/../third_party/pcre2/BUCK"
pcre2_defines="$(sed -n '/^    defines = \[/,/\],$/p' "$pcre2_build" | grep -oE '"-D[^"]+"' | tr -d '"' | tr '\n' ' ')"
pcre2_objects=""
sed -n '/^_SRCS = \[$/,/^\]$/s/^    "\(.*\)",$/\1/p' "$pcre2_build" > "$out/pcre2-sources"
while read -r source; do
  object="$out/obj/pcre2-$(basename "$source" .c).o"
  # shellcheck disable=SC2086
  "$cc" $vendored -std=c17 -w $pcre2_defines -I"$pcre2/src" -c "$pcre2/$source" -o "$object"
  pcre2_objects="$pcre2_objects $object"
done < "$out/pcre2-sources"
[ -n "$pcre2_objects" ] || { echo "cc_build.sh: no source of PCRE2 in $pcre2_build" >&2; exit 1; }
# compile PREFIX SOURCE...: one object per source, at most JOBS compilers at a time (default 6).
compile() {
  prefix="$1"
  shift
  export cc flags sealed here out prefix vendor config pcre2
  # shellcheck disable=SC2016 # the script of sh has its own variables
  printf '%s\n' "$@" | xargs -P "${JOBS:-6}" -I '{}' sh -c \
    '"$cc" $flags $sealed -isystem "$vendor/include" -I"$config" "-DMBEDTLS_CONFIG_FILE=<gate_sha256_config.h>" \
      -isystem "$pcre2/src" -DPCRE2_CODE_UNIT_WIDTH=8 -DPCRE2_STATIC -I"$here/src" -I"$here/scan" -I"$here/command" -I"$here/grade" -I"$here/generate" -I"$here/mutate" -c "$1" -o "$out/obj/$prefix$(basename "$1" .c).o"' sh '{}' ||
    { echo "cc_build.sh: compilation failed" >&2; exit 1; }
}
compile "" "$here"/src/*.c
objects=""
for source in "$here"/src/*.c; do
  objects="$objects $out/obj/$(basename "$source" .c).o"
done
objects="$objects $out/obj/mbedtls-sha256.o $out/obj/mbedtls-platform_util.o$pcre2_objects"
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
