#!/usr/bin/env bash
# The structure debt of a product checkout, without Buck2 (docs/debt.md). Run it from the product's root:
#   RIGOR_GATE_DIR=GATE RIGOR_CLANG=CLANG RIGOR_SYSROOT=ROOT bash tools/debt.sh [OPTION]... PACKAGE...
# It reads the BUCK files below each PACKAGE (tools/debt_buck.awk), scans every C source of a c_library, c_binary, c_test or c_fuzz
# with the gate's `rigor-scan structure_scan unit` and the release flags of rules/c.bzl, combines the units of each target, and judges the
# targets with `rigor judge structure`, some modules at a time. Each finding gets a key without its line, so it survives code that moves.
#   --baseline FILE        print only the findings beyond FILE: a key FILE does not have, a key more times than FILE has it, or a larger value
#   --write-baseline FILE  write the keys of this run to FILE
#   --info RULE            count and list the info findings of RULE too (errors are always counted); may be repeated
#   --without RULE         leave out the findings of RULE; may be repeated
#   --policy FILE          the gate's policy.toml of the product (default: an empty policy)
#   --batch N              targets per judge run of the rules of one target (default 40); the rules across targets see every target
#   --jobs N               scans at a time (default 3)
#   --cell NAME            the product's cell name (default: the name of the product's directory)
#   --work DIR             keep the scans in DIR (default: a new directory under TMPDIR, removed at the end)
# Environment: RIGOR_GATE_DIR, a gate checkout whose programs native/tools/cc_build.sh built into RIGOR_PROGRAMS (default
# $RIGOR_GATE_DIR/out/release); RIGOR_CLANG, the gate's pinned clang 19.1.7; RIGOR_SYSROOT, the gate's pinned sysroot; RIGOR_MBEDTLS,
# the root of the pinned mbedTLS sources (only for a product that includes them).
# Output: one line per finding, `RULE<TAB>MODULE<TAB>FILE:LINE<TAB>NAME<TAB>DETAIL`, then a count per rule. Exit 0: no error finding beyond
# the baseline; 1: some (a source that does not scan is the error finding `unit-not-scanned`); 2: the tool could not run.
if [ -z "${BASH_VERSION:-}" ]; then echo "debt.sh: run it with bash: bash tools/debt.sh [OPTION]... PACKAGE..." >&2; exit 2; fi
set -euo pipefail
export LC_ALL=C
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
stop() { echo "debt.sh: $1" >&2; exit 2; }

baseline='' written='' policy='' batch=40 jobs=3 cell='' work='' infos=() withouts=() packages=()
while [ $# -gt 0 ]; do
  case $1 in
    --baseline) baseline=$(realpath -e -- "$2") || stop "no baseline $2"; shift 2 ;;
    --write-baseline) written=$(realpath -m -- "$2"); shift 2 ;;
    --info) infos+=("$2"); shift 2 ;;
    --without) withouts+=("$2"); shift 2 ;;
    --policy) policy=$(realpath -e -- "$2") || stop "no policy $2"; shift 2 ;;
    --batch) batch=$2; shift 2 ;;
    --jobs) jobs=$2; shift 2 ;;
    --cell) cell=$2; shift 2 ;;
    --work) work=$(realpath -m -- "$2"); shift 2 ;;
    -*) stop "unknown option $1" ;;
    *) packages+=("${1%/}"); shift ;;
  esac
done
[ ${#packages[@]} -gt 0 ] || stop "name at least one package"
[[ $batch =~ ^[1-9][0-9]*$ && $jobs =~ ^[1-9][0-9]*$ ]] || stop "--batch and --jobs take a positive number"
root=$(pwd)
cell=${cell:-$(basename "$root")}
gate_dir=$(realpath -e -- "${RIGOR_GATE_DIR:?set RIGOR_GATE_DIR to a gate checkout}")
programs=$(realpath -e -- "${RIGOR_PROGRAMS:-$gate_dir/out/release}")
clang=$(realpath -e -- "${RIGOR_CLANG:?set RIGOR_CLANG to the pinned clang}")
sysroot=$(realpath -e -- "${RIGOR_SYSROOT:?set RIGOR_SYSROOT to the pinned sysroot}")
for program in rigor rigor-scan bin2c; do [ -x "$programs/$program" ] || stop "no $programs/$program: run native/tools/cc_build.sh release in the gate"; done
"$clang" --version | grep -q 'clang version 19\.1\.7' || stop "$clang is not clang 19.1.7"
resources=$("$clang" -print-resource-dir)
keep=$work
if [ -z "$work" ]; then work=$(mktemp -d "${TMPDIR:-/tmp}/debt.XXXXXX"); work=$(realpath -e -- "$work"); fi
cleanup() { if [ -z "$keep" ]; then rm -rf -- "$work"; fi; }
trap cleanup EXIT
tree=$work/tree out=buck-out/v2/gen/$cell
mkdir -p "$tree/buck-out/v2/gen/$cell" "$tree/buck-out/v2/art/root/third_party"
for entry in "$root"/* "$root"/.[!.]*; do
  name=${entry##*/}
  case $name in gate | buck-out | .git | '.[!.]*') ;; *) [ -e "$tree/$name" ] || ln -s "$entry" "$tree/$name" ;; esac
done
ln -sfn "$gate_dir" "$tree/gate"
if [ -n "${RIGOR_MBEDTLS:-}" ]; then ln -sfn "$(realpath -e -- "$RIGOR_MBEDTLS")" "$tree/buck-out/v2/art/root/third_party/mbedtls"; fi

# The flags: the release mode of rules/c.bzl (its sealed lists and the release compile), never -Werror for a scan.
flags_of() { # flags_of LIST: the quoted words of `LIST = [` ... `]` in rules/c.bzl
  awk -v list="$1" '$0 ~ "^" list " = \\[" { inside = 1; next } inside && /^\]$/ { exit } inside' "$gate_dir/rules/c.bzl" |
    grep -o '"[^"]*"' | tr -d '"'
}
mapfile -t sealed < <(flags_of _SEALED_HEAD; flags_of _SEALED_TAIL | grep '^-' | grep -vF '{0}')
mapfile -t banned < <(flags_of _SEALED_TAIL | grep '^__builtin')
[ ${#sealed[@]} -ge 14 ] && [ ${#banned[@]} -ge 1 ] || stop "rules/c.bzl has no sealed flag lists this tool can read"
if ! grep -qxF '_RELEASE_COMPILE = ["-O2"] + _HARDENED_RELEASE' "$gate_dir/rules/c.bzl" ||
  ! grep -qxF '_HARDENED_RELEASE = ["-ftrivial-auto-var-init=zero", _STRICT_FLEX]' "$gate_dir/rules/c.bzl" ||
  ! grep -qxF '_STRICT_FLEX = "-fstrict-flex-arrays=3"' "$gate_dir/rules/c.bzl"; then
  stop "rules/c.bzl has another release compile"
fi
flags=(-O2 -ftrivial-auto-var-init=zero -fstrict-flex-arrays=3 -Wframe-larger-than=512)
for flag in "${sealed[@]}"; do [ "$flag" = -Werror ] || flags+=("$flag"); done
for name in "${banned[@]}"; do flags+=("-D$name(...)=$name(c_rigor_gate_bans_$name)"); done
compiler=("$clang" --target=x86_64-unknown-linux-gnu -nostdinc -fdebug-compilation-dir=. "-resource-dir=$resources" -isystem "$resources/include"
  -isystem "$sysroot/usr/include/x86_64-linux-gnu" -isystem "$sysroot/usr/include" "${flags[@]}" -I"$tree" -I"$tree/gate" -I"$tree/$out/gen"
  -I"$tree/buck-out/v2/art/root/third_party/mbedtls/include" -I"$tree/gate/third_party/mbedtls" -I"$tree/gate/third_party/tls_peer"
  '-DMBEDTLS_CONFIG_FILE="gate_mbedtls_config.h"')

export work tree out cell programs resources sysroot
"$here/debt_targets.sh" "$tree" "$out" "${packages[@]}" > "$work/targets.tsv" || stop "the BUCK files cannot be read"
printf '%s\0' "${compiler[@]}" > "$work/compiler"
"$here/debt_scan.sh" "$jobs" || stop "the scans did not finish"
"$here/debt_judge.sh" "$batch" "$policy" < "$work/targets.tsv" > "$work/findings.jsonl" || stop "the judge did not finish"
"$here/debt_report.sh" "$baseline" "$written" "$(printf '%s\n' "${infos[@]}")" "$(printf '%s\n' "${withouts[@]}")" < "$work/findings.jsonl"
