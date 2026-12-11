#!/usr/bin/env bash
# tools/worker-image/build.sh [TAG [DIR]]: build the worker image of DIR/Dockerfile (default: tools/worker-image), reproducibly: the same Dockerfile gives the
# same image Id (all times are SOURCE_DATE_EPOCH, file times rewritten to it, no provenance). Prints the Id: the sha256 of the
# configuration that docker save writes, which is the same in docker's classic and containerd stores (the node of buck2-auto checks images
# the same way). Writes DIR/files.txt: every entry of the image's file system as the tar headers of docker export give it (mode, owner,
# size, the sha256 of a regular file's content, path), sorted by path.
# Needs docker with buildx (BuildKit 0.13 or newer), GNU tar and jq.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
tag="${1:-rigor-worker:local}"
dir="$(cd "${2:-$here}" && pwd)"
export SOURCE_DATE_EPOCH=1765324800
# BuildKit itself is pinned: a builder of its own, in a container of this image, so that the build does not depend on the host's docker
buildkit="moby/buildkit:v0.33.1@sha256:cec9f139f45e93c5c69c60f8b07cfad9f43f4ef6b6a6cd917527fea5ff2e3dea"
builder="rigor-worker-buildkit-${buildkit: -12}"
docker buildx inspect "$builder" > /dev/null 2>&1 \
  || docker buildx create --name "$builder" --driver docker-container --driver-opt "image=$buildkit" > /dev/null
docker buildx build --builder "$builder" --no-cache --provenance=false --sbom=false \
  --build-arg SOURCE_DATE_EPOCH \
  --output "type=docker,name=$tag,rewrite-timestamp=true" \
  "$dir" >&2
scratch="$(mktemp -d "${TMPDIR:-/tmp}/worker-image.XXXXXX")"
trap 'rm -rf "$scratch"; docker rm -f "worker-image-list-$$" > /dev/null 2>&1 || true' EXIT
docker save -o "$scratch/image.tar" "$tag"
config="$(tar -xOf "$scratch/image.tar" manifest.json | jq -r '.[0].Config')"
id="sha256:$(tar -xOf "$scratch/image.tar" "$config" | sha256sum | cut -c1-64)"
docker create --name "worker-image-list-$$" "$tag" /bin/true > /dev/null
docker export -o "$scratch/files.tar" "worker-image-list-$$"
# shellcheck disable=SC2016 # TAR_FILENAME is expanded by the command tar runs
tar -xf "$scratch/files.tar" --to-command='printf "%s %s\n" "$(sha256sum | cut -c1-64)" "$TAR_FILENAME"' > "$scratch/hashes"
tar -tvf "$scratch/files.tar" --numeric-owner | awk '
  NR == FNR { hash[substr($0, 66)] = $1; next }
  { line = $0; perms = $1; owner = $2; size = $3; sub(/^([^ ]+ +){5}/, "", line); name = line; sub(/ -> .*/, "", name)
    if (name == ".dockerenv") next
    print perms, owner, size, (name in hash ? hash[name] : "-"), line }' "$scratch/hashes" - | LC_ALL=C sort -k5 > "$dir/files.txt"
echo "$id"
