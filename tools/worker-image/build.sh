#!/usr/bin/env bash
# tools/worker-image/build.sh [TAG [DIR]]: build the worker image of DIR/Dockerfile (default: tools/worker-image), reproducibly: the same Dockerfile gives the
# same image Id (all times are SOURCE_DATE_EPOCH, file times rewritten to it, no provenance). Prints the Id, the digest of the image's
# configuration: docker's classic store shows it as .Id, the containerd store as the annotation config.digest of .Descriptor (there .Id
# is the manifest's digest, which a docker save and load into the classic store does not keep). Writes
# DIR/files.txt, the listing of every file of the image (path, mode, size, sha256 of regular files), sorted.
# Needs docker with buildx (BuildKit 0.13 or newer) and tar.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
tag="${1:-rigor-worker:local}"
dir="$(cd "${2:-$here}" && pwd)"
export SOURCE_DATE_EPOCH=1765324800
docker buildx build --builder default --no-cache --provenance=false --sbom=false \
  --build-arg SOURCE_DATE_EPOCH \
  --output "type=docker,name=$tag,rewrite-timestamp=true" \
  "$dir" >&2
id="$(docker image inspect -f '{{with .Descriptor}}{{index .annotations "config.digest"}}{{end}}' "$tag")"
[ -n "$id" ] || id="$(docker image inspect -f '{{.Id}}' "$tag")"
scratch="$(mktemp -d "${TMPDIR:-/tmp}/worker-image.XXXXXX")"
trap 'rm -rf "$scratch"; docker rm -f "worker-image-list-$$" > /dev/null 2>&1 || true' EXIT
docker create --name "worker-image-list-$$" "$tag" /bin/true > /dev/null
docker export "worker-image-list-$$" | tar -x -C "$scratch" --no-same-owner --no-same-permissions 2> /dev/null || true
(cd "$scratch" && find . -mindepth 1 \( -name .dockerenv -prune \) -o -printf '%y %#m %s %p\n' | LC_ALL=C sort -k4 | while read -r type mode size path; do
  if [ "$type" = f ]; then echo "$type $mode $size $(sha256sum < "$path" | cut -c1-64) ${path#./}"; else echo "$type $mode $size - ${path#./}"; fi
done) > "$dir/files.txt"
echo "$id"
