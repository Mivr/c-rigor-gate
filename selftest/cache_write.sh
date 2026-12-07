#!/usr/bin/env bash
# Self-test that the action cache the gate reads takes no writes from a client (#366, docs/grade.md "--uncached"). Run by
# selftest/product_checks.sh. Needs bash and curl with HTTP/2.
#
# selftest/cache_write.sh [ENDPOINT]: ENDPOINT defaults to `action_cache_address` in [buck2_re_client] of the gate's .buckconfig.
# It asks the endpoint to store an action result with an empty request: no action digest, so nothing can be stored either way.
# A cache that refuses a client's writes answers grpc-status 7 (PERMISSION_DENIED) before it reads the request; one that would take
# them answers another status (the digest is missing). Anything but 7 fails, and so does a curl that cannot speak HTTP/2:
# "cannot check" is never a pass.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out="$(mktemp -d)"
trap 'rm -rf -- "$out"' EXIT

fail() { echo "FAIL: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 20 "$2" >&2; }; exit 1; }

configured() {
  awk -F= '/^[ \t]*\[/ { on = $0 ~ /^[ \t]*\[buck2_re_client\][ \t]*$/; next }
    on && $1 ~ /^[ \t]*action_cache_address[ \t]*$/ { sub(/^[^=]*=[ \t]*/, ""); sub(/[ \t]+$/, ""); print; exit }' "$root/.buckconfig"
}

endpoint="${1:-$(configured)}"
[ -n "$endpoint" ] || fail "cannot check: the .buckconfig names no action_cache_address"
case "$endpoint" in
  grpc://*) url="http://${endpoint#grpc://}" ;;
  grpcs://*) url="https://${endpoint#grpcs://}" ;;
  http://* | https://*) url="$endpoint" ;;
  *) fail "cannot check: not a gRPC address: $endpoint" ;;
esac

command -v curl > /dev/null || fail "cannot check: no curl"
curl --version > "$out/version" 2>&1 || fail "cannot check: curl --version failed" "$out/version"
grep -qw 'HTTP2' "$out/version" || fail "cannot check: this curl has no HTTP/2" "$out/version"

printf '\0\0\0\0\0' > "$out/request"
curl --silent --show-error --http2-prior-knowledge --max-time 60 --request POST \
  --header 'content-type: application/grpc' --header 'te: trailers' \
  --data-binary @"$out/request" --dump-header "$out/headers" --output "$out/body" \
  "$url/build.bazel.remote.execution.v2.ActionCache/UpdateActionResult" > "$out/curl.log" 2>&1 ||
  fail "cannot check: the endpoint did not answer" "$out/curl.log"

[ -s "$out/headers" ] || fail "cannot check: the endpoint sent no headers" "$out/curl.log"
status="$(tr -d '\r' < "$out/headers" | awk -F': ' 'tolower($1) == "grpc-status" { print $2 }' | tail -n 1)"
[ -n "$status" ] || fail "cannot check: the answer has no grpc-status" "$out/headers"
[ "$status" = 7 ] || fail "the action cache took a client's write request: grpc-status $status, not 7 (PERMISSION_DENIED)" "$out/headers"
echo "a client's write to the action cache is refused (grpc-status 7)"
