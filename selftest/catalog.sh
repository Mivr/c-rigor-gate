#!/usr/bin/env bash
# Self-test of c_catalog_unit (rules/catalog_lock.bzl): the scan of a catalog reads the units of its target and of the libraries it
# depends on, in the release and san modes, and the check files compile in both; a unit the target does not depend on is never read;
# a source the target does not compile is refused. Needs bash, jq and tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
PLAT=toolchains//:linux_
scratch="selftest/scratch_catalog"
pkg="//selftest/scratch_catalog"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | sed 's/\x1b\[[0-9;]*m//g' > "$log"; return "${PIPESTATUS[0]}"; }
built() { # built MODE NAME: the scan and the confirm result of the catalog NAME in MODE, as $out/MODE-NAME.scan and .confirm
  local part log=$out/$1-$2.log
  for part in scan confirm; do
    run "$log" build --target-platforms "$PLAT$1" "$pkg:$2[$part]" --out "$out/$1-$2.$part" || fail "$CUR: $2 in $1 did not build" "$log"
  done
  [ -s "$out/$1-$2.scan" ] && [ -s "$out/$1-$2.confirm" ] || fail "$CUR: $2 in $1 has no outputs" "$log"
}

rm -rf "$scratch"
mkdir -p "$scratch"
cp selftest/catalog_product/*.c selftest/catalog_product/*.h "$scratch/"
cp selftest/catalog_product/BUCK.in "$scratch/BUCK"

begin "a catalog whose library catalog is in a library it depends on: scanned whole, confirmed in release and san"
for mode in release san; do
  built "$mode" shop.orders
  jq -e '.findings == [] and .length == 1 and (.head | type) == "string" and [.entries[].name] == ["orders.placed"]' \
    "$out/$mode-shop.orders.scan" > /dev/null || fail "$CUR: the $mode scan: $(cat "$out/$mode-shop.orders.scan")"
  jq -e '. == {"schema": 1, "compiled": true, "message": null}' "$out/$mode-shop.orders.confirm" > /dev/null ||
    fail "$CUR: the $mode compile: $(cat "$out/$mode-shop.orders.confirm")"
done
cmp -s "$out/release-shop.orders.scan" "$out/san-shop.orders.scan" || fail "$CUR: the scans of the two modes differ"

begin "an entry of a library the target does not depend on is not found"
built release shop.lonely
jq -e '.head == null and any(.findings[]; .rule == "symbol-not-found")' "$out/release-shop.lonely.scan" > /dev/null ||
  fail "$CUR: the scan read a unit the target does not link: $(cat "$out/release-shop.lonely.scan")"

begin "a source the target does not compile is refused"
log="$out/wrong.log"
if run "$log" build --target-platforms "${PLAT}release" "$pkg:shop.wrong"; then fail "$CUR: shop.wrong built" "$log"; fi
grep -qF "does not compile selftest/scratch_catalog/base.c" "$log" || fail "$CUR: refused for another reason" "$log"

echo "ALL CHECKS PASSED ($step)"
