#!/usr/bin/env bash
# Self-test of gate/check-classes.toml (#36, #280, #722): the table that says, for each gate of gate/order.txt, what kind of evidence it gives and which
# catalog classes it claims, in full or within a stated scope. Green: the committed table loads with the order (through `rigor verdict` over no results),
# every class id it names, scoped or not, is a row of docs/problem-classes/catalog.csv, and a scoped claim loads and is carried on its check. Red: a gate
# of the order without a check, a check of kind test that claims `proved`, a class id that the catalog does not have, a check that no gate of the order has,
# and a scoped claim with an empty scope, with another label than its kind allows, or on a class that the same check claims unscoped.
# Needs bash, awk, grep, jq, gate/rigor.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root" || exit 2
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 20 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; }

load() { # load TABLE LOG: rigor verdict over no results with gate/order.txt and TABLE; its exit code
  mkdir -p "$out/results"
  rm -f "$out/verdict.json"
  gate/rigor verdict --order gate/order.txt --check-classes "$1" --results "$out/results" --out "$out/verdict.json" > "$2" 2>&1
}

stale_checks() { # stale_checks TABLE: the checks of TABLE that are no gate of gate/order.txt
  LC_ALL=C sort -u gate/order.txt > "$out/gates"
  sed -nE 's/^\[check\."?([^]"]*)"?\]$/\1/p' "$1" | LC_ALL=C sort -u | LC_ALL=C comm -23 - "$out/gates"
}

unknown_ids() { # unknown_ids TABLE: the class ids of TABLE that are not rows of the catalog
  grep -oE '^[A-Z]+,("[^"]*"|[^,]*),[A-Z]+-[0-9]{2,3},' docs/problem-classes/catalog.csv | grep -oE '[A-Z]+-[0-9]{2,3}' | LC_ALL=C sort -u > "$out/catalog"
  grep -oE '"[A-Z]+-[0-9]{2,3}" *=' "$1" | grep -oE '[A-Z]+-[0-9]{2,3}' | LC_ALL=C sort -u | LC_ALL=C comm -23 - "$out/catalog"
}

begin "the committed table loads with the order: every gate has its check (exit 1: nothing ran, so FAIL)"
load gate/check-classes.toml "$out/green.log"
code=$?
[ "$code" = 1 ] || fail "rigor verdict exit $code, want 1" "$out/green.log"
jq -e --rawfile order gate/order.txt '[.core.checks[].key] == ($order | split("\n") | map(select(length > 0)))' "$out/verdict.json" > /dev/null ||
  fail "the checks of the verdict are not the gates of the order"

begin "every check of the table is a gate of the order, so the table carries no stale entry"
stale=$(stale_checks gate/check-classes.toml)
[ -z "$stale" ] || fail "checks of no gate in gate/order.txt: $stale"

begin "every class id of the table is a row of the catalog"
missing=$(unknown_ids gate/check-classes.toml)
[ -z "$missing" ] || fail "not in docs/problem-classes/catalog.csv: $missing"

begin "red: a gate of the order without a check"
gate=$(head -n 1 gate/order.txt)
awk -v gate="[check.$gate]" '$0 == gate { skip = 1; next } /^\[/ { skip = 0 } !skip' \
  gate/check-classes.toml > "$out/missing.toml"
load "$out/missing.toml" "$out/missing.log"
code=$?
if [ "$code" != 2 ] || ! grep -q "no check for the gate $gate" "$out/missing.log"; then fail "a gate without a check: exit $code" "$out/missing.log"; fi

begin "red: a check that no gate of the order has"
{ cat gate/check-classes.toml; printf '\n[check.retired]\nkind = "test"\napplies = "every grade"\nnothing = []\nclasses = {}\n'; } > "$out/stale.toml"
[ "$(stale_checks "$out/stale.toml")" = retired ] || fail "the check retired was not found stale"

begin "red: a check of kind test that claims proved"
awk '/^kind = "test"/ { test = 1 } test && /^classes = \{ *"/ { sub(/= "tested"/, "= \"proved\""); test = 0 } { print }' gate/check-classes.toml > "$out/proved.toml"
if cmp -s gate/check-classes.toml "$out/proved.toml"; then fail "the table has no check of kind test with a class, so this tests nothing"; fi
load "$out/proved.toml" "$out/proved.log"
code=$?
if [ "$code" != 2 ] || ! grep -q "its kind allows only the label tested" "$out/proved.log"; then fail "a test that claims proved: exit $code" "$out/proved.log"; fi

begin "red: a class id that the catalog does not have"
sed '0,/^classes = { *"/s/^classes = { *"/classes = { "ZZZ-99" = "removed", "/' gate/check-classes.toml > "$out/unknown.toml"
[ "$(unknown_ids "$out/unknown.toml")" = ZZZ-99 ] || fail "ZZZ-99 was not found missing from the catalog"

scoped() { # scoped CLAIMS OUT: the committed table with `scoped = CLAIMS` added to the check of the first gate of the order
  awk -v gate="[check.$(head -n 1 gate/order.txt)]" -v line="scoped = $1" '$0 == gate { inside = 1 } inside && /^classes = / { print; print line; inside = 0; next } { print }' \
    gate/check-classes.toml > "$2"
}

refused() { # refused CLAIMS NAME MESSAGE: a table with these scoped claims is exit 2 with MESSAGE
  scoped "$1" "$out/$2.toml"
  load "$out/$2.toml" "$out/$2.log"
  code=$?
  if [ "$code" != 2 ] || ! grep -qF "$3" "$out/$2.log"; then fail "$2: exit $code, want 2 and: $3" "$out/$2.log"; fi
}

begin "a scoped claim loads; the verdict carries it on its check, and a check that did not run does not raise it"
gate=$(head -n 1 gate/order.txt)
scoped '{ "PORT-03" = { label = "removed", scope = "event records in listed catalogs" } }' "$out/scoped.toml"
if cmp -s gate/check-classes.toml "$out/scoped.toml"; then fail "the scoped claim was not added, so this tests nothing"; fi
load "$out/scoped.toml" "$out/scoped.log"
code=$?
[ "$code" = 1 ] || fail "rigor verdict exit $code, want 1" "$out/scoped.log"
jq -e --arg gate "$gate" '(.core.checks[] | select(.key == $gate) | .scoped["PORT-03"].scope) == "event records in listed catalogs" and
  .core.classes["PORT-03"] == {"checks": [$gate], "label": "not-checked"}' "$out/verdict.json" > /dev/null ||
  fail "the verdict does not carry the scoped claim as expected"

begin "red: a scoped claim with an empty scope"
refused '{ "PORT-03" = { label = "removed", scope = "" } }' empty-scope "a scoped claim needs a scope text: PORT-03"

begin "red: a check that claims the same class scoped and unscoped"
claimed=$(awk -v gate="[check.$gate]" '$0 == gate { inside = 1 } inside && /^classes = / { print; exit }' gate/check-classes.toml | grep -oE '[A-Z]+-[0-9]{2,3}' | head -n 1)
[ -n "$claimed" ] || fail "the check $gate claims no class, so this tests nothing"
refused "{ \"$claimed\" = { label = \"removed\", scope = \"a part\" } }" both "claims a class both scoped and unscoped: $claimed"

begin "red: a scoped claim with another label than its kind allows"
refused '{ "PORT-03" = { label = "tested", scope = "event records" } }' scoped-label "the label of a scoped claim is the one its kind allows: PORT-03"

begin "red: a scoped class id that the catalog does not have"
scoped '{ "ZZZ-98" = { label = "removed", scope = "event records" } }' "$out/scoped-unknown.toml"
[ "$(unknown_ids "$out/scoped-unknown.toml")" = ZZZ-98 ] || fail "the scoped ZZZ-98 was not found missing from the catalog"

echo "selftest/check_classes.sh: all checks passed"
