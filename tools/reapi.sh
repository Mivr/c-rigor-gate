#!/usr/bin/env bash
# Minimal REAPI v2 client pieces in bash + curl (h2c gRPC). Protobuf messages are built as hex strings, so NUL bytes
# never pass through a shell variable. Sourced by tools/farm-probe and tools/buck2-auto. Needs: curl (HTTP/2), od, sha256sum.

hex_of() { od -An -v -tx1 | tr -d ' \n'; }
str_hex() { printf '%s' "$1" | hex_of; }
bin_of() { printf '%b' "$(printf '%s' "$1" | sed 's/../\\x&/g')"; }
sha_hex() { bin_of "$1" | sha256sum | cut -c1-64; }

varint_hex() {
  local number="$1" out=""
  while [ "$number" -ge 128 ]; do
    out+="$(printf '%02x' $(( (number & 127) | 128 )))"
    number=$(( number >> 7 ))
  done
  printf '%s%02x' "$out" "$number"
}

field_bytes() { printf '%s%s%s' "$(varint_hex $(( ($1 << 3) | 2 )))" "$(varint_hex $(( ${#2} / 2 )))" "$2"; }
field_varint() { printf '%s%s' "$(varint_hex $(( $1 << 3 )))" "$(varint_hex "$2")"; }

digest_hex() {
  local out
  out="$(field_bytes 1 "$(str_hex "$1")")"
  [ "$2" -gt 0 ] && out+="$(field_varint 2 "$2")"
  printf '%s' "$out"
}

empty_sha=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855

heartbeat_command_hex() { field_bytes 1 "$(str_hex /bin/true)"; }

# The heartbeat action of one UTC minute (epoch seconds / 60). Its digest is what farm-probe looks up in the AC.
heartbeat_action_hex() {
  local command
  command="$(heartbeat_command_hex)"
  printf '%s%s%s%s' \
    "$(field_bytes 1 "$(digest_hex "$(sha_hex "$command")" $(( ${#command} / 2 )))")" \
    "$(field_bytes 2 "$(digest_hex "$empty_sha" 0)")" \
    "$(field_bytes 6 "$(field_varint 1 60)")" \
    "$(field_bytes 9 "$(str_hex "farm-heartbeat-v1 $1")")"
}

grpc_frame_file() { bin_of "$(printf '00%08x%s' $(( ${#1} / 2 )) "$1")" > "$2"; }

# grpc_call ENDPOINT METHOD REQUEST_HEX OUT_PREFIX MAX_SECONDS -> prints the grpc-status (or "conn" when no answer)
grpc_call() {
  local endpoint="$1" method="$2" request="$3" out="$4" seconds="$5" status
  grpc_frame_file "$request" "$out.req"
  curl -sS --http2-prior-knowledge -m "$seconds" -o "$out.body" -D "$out.hdr" \
    -H 'content-type: application/grpc' -H 'te: trailers' --data-binary "@$out.req" \
    "$endpoint/build.bazel.remote.execution.v2.$method" 2> "$out.err" || { echo conn; return 0; }
  status="$(tr -d '\r' < "$out.hdr" | awk -F': ' 'tolower($1) == "grpc-status" { s = $2 } END { print s }')"
  echo "${status:-none}"
}
