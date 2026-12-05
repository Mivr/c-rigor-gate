#!/bin/bash
# apk_java.sh JAVAC D8 ANDROID_JAR MIN_API PACKAGES OUT SOURCE.java...: the classes.dex of the Java sources of a `c_apk`. JAVAC and D8 are
# command lines, PACKAGES is the list of packages (one argument, with spaces) that the `package` lines of the sources may name.
# The sources are Java 8 against the platform android.jar (`--release 8` would need the JDK's ct.sym, which the pinned tree does not hold).
# Every warning is an error, except `options`, which only says that Java 8 is old. There are no annotation processors, and only the named
# files are compiled: `-implicit:none` and an empty source path.
set -euo pipefail
shopt -s inherit_errexit
export LC_ALL=C
read -r -a javac <<< "$1"
read -r -a d8 <<< "$2"
jar=$3 api=$4 packages=$5 out=$6
shift 6
[ "$#" -gt 0 ] || { echo "apk_java: no sources" >&2; exit 2; }
for source in "$@"; do
  package=$(sed -n '/^[[:space:]]*package[[:space:]]\{1,\}\([A-Za-z0-9_.]*\)[[:space:]]*;.*/{s//\1/p;q}' "$source")
  [ -n "$package" ] || { echo "apk_java: $source has no package line" >&2; exit 1; }
  [[ " $packages " = *" $package "* ]] || { echo "apk_java: $source is in the package $package, which is not in java_packages ($packages)" >&2; exit 1; }
done
work=$(mktemp -d)
trap 'rm -rf -- "${work:?}"' EXIT
mkdir "$work/classes" "$work/dex"
"${javac[@]}" -source 8 -target 8 -bootclasspath "$jar" -Xlint:all,-options -Werror -proc:none -implicit:none -sourcepath "$work/classes" \
  -encoding UTF-8 -d "$work/classes" "$@" < /dev/null >&2
find "$work/classes" -type f -name '*.class' | sort > "$work/list"
mapfile -t files < "$work/list"
[ "${#files[@]}" -gt 0 ] || { echo "apk_java: there is no class to put into the dex" >&2; exit 1; }
"${d8[@]}" --min-api "$api" --lib "$jar" --output "$work/dex" "${files[@]}" < /dev/null >&2
written=$(ls -A "$work/dex")
[ "$written" = classes.dex ] || { echo "apk_java: d8 must write exactly classes.dex, it wrote $written" >&2; exit 1; }
cat "$work/dex/classes.dex" > "$out"
