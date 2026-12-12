#!/usr/bin/env bash
# Publish the pinned Buck2 client (tools/buck2.version) as a pre-release of this repository, so that hosted runners and cloud sessions
# can fetch it with tools/buck2-install. The build (id 6e0c046) was made from the fork Mivr/buck2 (rigor/main f885bb2: facebook/buck2 with
# changes) with the Cargo.lock of facebook/buck2 6f14a6e2 (compression-codecs 0.4.43), and is on no other site.
#
#   tools/buck2-release.sh BINARY     BINARY must have the sha256 of tools/buck2.version; needs gh (logged in, write access) and zstd
#
# The release tools-buck2-<first 8 hex of the pin> holds buck2-x86_64-linux.zst, SHA256SUMS (the zst file and the unpacked binary) and
# Buck2's two licence texts. It is a pre-release and never the latest release.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[ $# -eq 1 ] || { echo "usage: tools/buck2-release.sh BINARY" >&2; exit 2; }
pin="$(tr -d '[:space:]' < "$root/tools/buck2.version")"
[ "$(sha256sum "$1" | cut -d' ' -f1)" = "$pin" ] || { echo "buck2-release: $1 does not have the sha256 $pin" >&2; exit 1; }
tag="tools-buck2-${pin:0:8}"
work="$(mktemp -d "${TMPDIR:-/tmp}/buck2-release.XXXXXX")"
trap 'rm -rf "$work"' EXIT
zstd -q -19 -T0 -o "$work/buck2-x86_64-linux.zst" "$1"
cp "$1" "$work/buck2-x86_64-linux"
for licence in LICENSE-MIT LICENSE-APACHE; do
  gh api -H 'Accept: application/vnd.github.raw' "repos/facebook/buck2/contents/$licence" > "$work/$licence"
done
(cd "$work" && sha256sum buck2-x86_64-linux.zst buck2-x86_64-linux > SHA256SUMS)
rm "$work/buck2-x86_64-linux"
gh release create "$tag" --repo SimpleSoftwareOrg/c-rigor-gate --target main --prerelease --latest=false --title "$tag" \
  --notes "Modified build of facebook/buck2 (build id 6e0c046) used by tools/buck2; verified by sha256 $pin; MIT OR Apache-2.0" \
  "$work/buck2-x86_64-linux.zst" "$work/SHA256SUMS" "$work/LICENSE-MIT" "$work/LICENSE-APACHE"
