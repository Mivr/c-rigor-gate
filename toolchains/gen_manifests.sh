#!/bin/bash
# Regenerate toolchains/*.manifest from a REAL unpack of the pinned archives.
#
#   toolchains/gen_manifests.sh            (from the repository root; needs the RE farm)
#
# Each manifest is written by an action (`toolchains//:NAME[manifest]`) that unpacks the sha256-pinned download on a worker and lists the
# tree itself, with --no-remote-cache, so nothing planted in the action cache can reach it. Run it from a daemon that has not built these
# targets yet. Running it twice must leave `git diff` empty.
# Review any change to a manifest line by line: it is the root of trust of every toolchain.
set -euo pipefail
cd "$(dirname "$0")/.."
trees=(llvm sysroot ndk android_build_tools android_platform jdk libxml2 icu)
list=$(mktemp)
trap 'rm -f -- "$list"' EXIT
targets=("${trees[@]/#/toolchains//:}")
tools/buck2 build --no-remote-cache --materializations all "${targets[@]/%/[manifest]}" --show-output > "$list"
for name in "${trees[@]}"; do
  path=$(awk -v label="toolchains//:${name}[manifest]" '$1 == label { print $2 }' "$list")
  cp -- "$path" "toolchains/$name.manifest"
  echo "$name: $(wc -l < "toolchains/$name.manifest") lines"
done
