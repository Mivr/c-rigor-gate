#!/usr/bin/env bash
# Publish the worker image of tools/worker-image/Dockerfile as a pre-release of this repository, so that hosted runners and cloud sessions
# can load it. It builds the image (tools/worker-image/build.sh) and refuses any Id
# other than tools/worker-image/image.id.
#
#   tools/worker-image/release.sh     needs docker with buildx, zstd and gh (logged in, write access)
#
# The release tools-worker-image-<first 12 hex of the Id> holds worker-image.tar.zst (docker save of rigor-worker:<12 hex>, compressed), SHA256SUMS (that file)
# and files.txt (every file of the image). It is a pre-release and never the latest release.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
pin="$(tr -d '[:space:]' < "$here/image.id")"
hex="${pin#sha256:}"
name="rigor-worker:${hex:0:12}"
id="$("$here/build.sh" "$name")"
[ "$id" = "$pin" ] || { echo "worker-image release: the build gave $id, not $pin (image.id)" >&2; exit 1; }
git -C "$here" diff --quiet -- files.txt || { echo "worker-image release: files.txt differs from the committed one" >&2; exit 1; }
tag="tools-worker-image-${hex:0:12}"
work="$(mktemp -d "${TMPDIR:-/tmp}/worker-image-release.XXXXXX")"
trap 'rm -rf "$work"' EXIT
docker save "$name" | zstd -q -19 -T0 -o "$work/worker-image.tar.zst"
cp "$here/files.txt" "$work/files.txt"
(cd "$work" && sha256sum worker-image.tar.zst files.txt > SHA256SUMS)
gh release create "$tag" --repo SimpleSoftwareOrg/c-rigor-gate --target main --prerelease --latest=false --title "$tag" \
  --notes "The worker image of remote execution for this gate: Ubuntu 24.04 (pinned base) with the packages that actions need besides the pinned toolchain trees, built by tools/worker-image/build.sh from tools/worker-image/Dockerfile. Image Id (digest of its configuration) $pin, named $name. Packages from the Ubuntu snapshot of 20261210T000000Z; their licences are in the image under /usr/share/doc. files.txt lists every file. Load with: zstd -dc worker-image.tar.zst | docker load" \
  "$work/worker-image.tar.zst" "$work/SHA256SUMS" "$work/files.txt"
