#!/usr/bin/env bash
# Self-test of `rigor structure` (T011): the `c_structure` facts on RE, and the recursion and size/complexity
# gate. The throwaway product is selftest/structure_product (copied to a scratch package). Every red case is a
# module of its own, so its finding is the only one; the green module sits at every limit and passes.
# Needs bash, python3 (stdlib), tools/buck2. STRUCTURE_COLD=1 stamps the sources with a fresh nonce so that
# nothing can come from the RE cache (the cold action count of the report).
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
scratch="selftest/scratch_st"
pkg="//selftest/scratch_st"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT
RIGOR=(gate/rigor)
PY=(python3 -I -B)

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
# executed <log>: remote + local commands buck2 reports (cache hits are not counted)
executed() { awk '/Commands:/ { for (i = 1; i <= NF; i++) { if ($i == "remote:") r = $(i+1); if ($i == "local:") l = $(i+1) } gsub(/[^0-9]/, "", r); gsub(/[^0-9]/, "", l); print r + l; found = 1 } END { if (!found) print 0 }' "$1" | tail -1; }

rm -rf "$scratch"
cp -r selftest/structure_product "$scratch"
if [ -n "${STRUCTURE_COLD:-}" ]; then
  nonce="$(date +%s%N)-$$"
  for f in "$scratch"/*.c; do sed -i "\$ s|\$| /* nonce $nonce */|" "$f"; done
fi

GREEN="clean"
RED="selfrec mutual macrorec cleanuprec asmrec aliasrec len51 params7 nest5 fpcycle callbackcycle gotos linehide packed longline macrofn file501 splitbody castcycle voidcastcycle tpcallback"
TYPED="ports tpgreen"
OTHER="xa xb ptrcast ptrcast_ok narrowcast narrowenum narrowok narrowconv unionbad unionloose uniontag sidemulti sidecond sideok namebad namefuture namecoll nameok intbad intok charbad charok"
# Modules whose real build is refused before any fact exists.
IMPOSSIBLE="included stmtexprrec stmtnest unprotocycle narrowrename"

targets() { local n; for n in "$@"; do printf '%s ' "$pkg:${n}_s"; done; }

build_all() {
  local log="$1" name path
  # shellcheck disable=SC2046
  run "$log" build $(targets $GREEN $TYPED $RED $OTHER) --show-full-output || return 1
  rm -rf "$out/facts"; mkdir -p "$out/facts"
  for name in $GREEN $TYPED $RED $OTHER; do
    path="$(awk -v t="$pkg:${name}_s" 'index($1, t) {print $2}' "$log" | tail -1)"
    [ -f "$path" ] || { echo "no facts for $name: '$path'" >&2; return 1; }
    cp "$path" "$out/facts/$name.json"
  done
}
# gate <name>... : run `rigor structure` on the facts of the named modules, all at the level in $LEVEL (L3)
gate() {
  rm -rf "$out/case"; mkdir -p "$out/case"
  : > "$out/policy.toml"
  # CAST_MODULE=<name>: the one module the policy lets cast pointers (T040); the cases about other rules need it
  # where their source casts a pointer, so that each of them still gives exactly its own finding
  [ -n "${CAST_MODULE:-}" ] && printf '[global]\ncast_module = "%s:%s"\n' "$pkg" "$CAST_MODULE" >> "$out/policy.toml"
  # ALLOW_UNIONS=<name>: the one module the policy lists under allow_unions (T041)
  [ -n "${ALLOW_UNIONS:-}" ] && printf '[global]\nallow_unions = ["%s:%s"]\n' "$pkg" "$ALLOW_UNIONS" >> "$out/policy.toml"
  local n
  for n in "$@"; do
    cp "$out/facts/$n.json" "$out/case/$n.json"
    printf '[module."%s:%s"]\n' "$pkg" "$n" >> "$out/policy.toml"
    [ -n "${LEVEL:-}" ] && printf 'level = "%s"\n' "$LEVEL" >> "$out/policy.toml"
  done
  "${RIGOR[@]}" structure --facts "$out/case" --policy "$out/policy.toml" --out "$out/result.json" > "$out/gate.log" 2>&1
  GATE_CODE=$?
}
json() { "${PY[@]}" -c 'import json,sys; r=json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$out/result.json" "$1"; }
rules() { json 'sorted({f["rule"] for f in r["findings"]})'; }
nfind() { json 'len(r["findings"])'; }

# --------------------------------------------------------------------------------------
begin "build the structure facts of 37 modules on RE (cold if STRUCTURE_COLD=1)"
t0=$SECONDS
build_all "$out/build1.log" || fail "$CUR: buck2 build failed" "$out/build1.log"
COLD="$(executed "$out/build1.log")"
echo "    built in $((SECONDS - t0)) s, executed $COLD actions"

begin "GREEN: the module that sits at every limit passes with no finding"
LEVEL=L3 gate clean
[ "$GATE_CODE" = 0 ] || fail "$CUR: expected exit 0, got $GATE_CODE" "$out/gate.log"
[ "$(nfind)" = 0 ] || fail "$CUR: findings on the clean module" "$out/gate.log"
"${PY[@]}" - "$out/facts/clean.json" <<'PY' || fail "$CUR: the clean module is not at its limits"
import json, sys
funcs = {f["name"]: f for u in json.load(open(sys.argv[1]))["units"] for f in u["functions"]}
assert funcs["exact50"]["body_lines"] == 50, funcs["exact50"]
assert funcs["six_params"]["params"] == 6 and funcs["nest4"]["nesting"] == 4, funcs
assert funcs["apply"]["indirect"] and not funcs["twice"]["indirect"], funcs["apply"]
assert funcs["use_apply"]["refs"], "the address of twice() must be listed"
print("    exact50 = 50 lines, six_params = 6, nest4 = 4, apply() has an indirect call site, twice() is address-taken")
PY
echo "    $(json 'r["metadata"]["indirect_sites"]') / address taken: $(json 'r["metadata"]["address_taken"]')"

check_red() { # name rule value-or-empty
  local name="$1" rule="$2" value="${3:-}"
  LEVEL=L3 gate "$name"
  [ "$GATE_CODE" = 1 ] || fail "$CUR: $name passed (exit $GATE_CODE)" "$out/gate.log"
  [ "$(rules)" = "['$rule']" ] || fail "$CUR: $name gave $(rules), expected only $rule" "$out/gate.log"
  [ "$(nfind)" = 1 ] || fail "$CUR: $name gave $(nfind) findings" "$out/gate.log"
  if [ -n "$value" ]; then
    [ "$(json 'r["findings"][0]["value"]')" = "$value" ] || fail "$CUR: $name measured $(json 'r["findings"][0]["value"]'), expected $value"
    echo "    $name -> $rule: measured $value, limit $(json 'r["findings"][0]["limit"]')"
  else
    echo "    $name -> $rule"
  fi
}

begin "RED (B1): recursion is found, alone, however it is spelled"
check_red selfrec recursion
check_red mutual recursion
LEVEL=L3 gate mutual
[ "$(json 'sorted({c.split(" (")[1].split(":")[0] for c in r["findings"][0]["cycle"]})')" = "['selftest/scratch_st/ping.c', 'selftest/scratch_st/pong.c']" ] \
  || fail "$CUR: the cycle does not name both files"
echo "    mutual: cycle across two files: $(json 'r["findings"][0]["cycle"]')"
check_red macrorec recursion
check_red cleanuprec recursion
check_red asmrec recursion
check_red aliasrec recursion

begin "RED (B1): a cycle across two modules"
LEVEL=L3 gate xa xb
[ "$GATE_CODE" = 1 ] && [ "$(rules)" = "['recursion']" ] && [ "$(nfind)" = 1 ] || fail "$CUR: expected one recursion finding" "$out/gate.log"
echo "    $(json 'r["findings"][0]["cycle"]')"
LEVEL=L3 gate xa
[ "$GATE_CODE" = 0 ] || fail "$CUR: xa alone has no cycle, the callee is not in the product" "$out/gate.log"
echo "    xa alone: no cycle (a callee the product does not define is a leaf)"

begin "RED (B1): indirect calls: a pointer cycle, and a callback handed to code outside the product"
check_red fpcycle indirect-cycle-possible
CAST_MODULE=callbackcycle check_red callbackcycle indirect-cycle-possible
echo "    callbackcycle sites: $(json 'r["findings"][0]["sites"]')"

begin "T063: calls through a value are resolved by function type; a conversion of a function pointer unties the types"
LEVEL=L3 gate ports
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: two ops tables of different types must pass (the untyped rule found a cycle here)" "$out/gate.log"
echo "    ports: lazy_read (int(int)) reaches sys_write, which calls through long(long,long): no cycle, no finding"
# castcycle and voidcastcycle: exactly one error, the cycle, plus the info that says why the types were not trusted
check_typed_red() {
  local name="$1"
  LEVEL=L3 gate "$name"
  [ "$GATE_CODE" = 1 ] || fail "$CUR: $name passed (exit $GATE_CODE)" "$out/gate.log"
  [ "$(json 'sorted({f["rule"] for f in r["findings"] if f["severity"] == "error"})')" = "['indirect-cycle-possible']" ] \
    || fail "$CUR: $name gave $(rules), expected the cycle" "$out/gate.log"
  [ "$(json 'sum(1 for f in r["findings"] if f["severity"] == "error")')" = 1 ] || fail "$CUR: $name gave several errors" "$out/gate.log"
  [ "$(json 'sorted({f["rule"] for f in r["findings"] if f["severity"] == "info"})')" = "['indirect-untyped-fallback']" ] \
    || fail "$CUR: $name: the untyped fallback must be reported as info" "$out/gate.log"
  echo "    $name -> indirect-cycle-possible via $(json 'r["findings"][0]["path"]'); fallback: $(json '[f["reason"] for f in r["findings"] if f["rule"] == "indirect-untyped-fallback"]')"
}
CAST_MODULE=castcycle check_typed_red castcycle
CAST_MODULE=voidcastcycle check_typed_red voidcastcycle
"${PY[@]}" - "$out/facts/castcycle.json" <<'PY' || fail "$CUR: the cast facts are missing"
import json, sys
funcs = {f["name"]: f for u in json.load(open(sys.argv[1]))["units"] for f in u["functions"]}
assert funcs["run"]["indirect"][0]["type"] == "int ( int )", funcs["run"]["indirect"]
assert funcs["hidden"]["type"] == "long ( long )" and funcs["hidden"]["conversions"], funcs["hidden"]
print("    castcycle facts: run() calls int(int), hidden() is long(long) and is cast to it")
PY

begin "T106: a callback handed to a gate-owned vendored library can only call into that library through what it was handed"
LEVEL=L3 gate tpgreen
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: tpgreen (mbedTLS shape: registered callbacks that do not call the library, registrar behind an ops table) must pass" "$out/gate.log"
echo "    tpgreen: no finding; library callbacks $(json 'r["metadata"]["library_callbacks"]')"
CAST_MODULE=tpcallback check_red tpcallback indirect-cycle-possible
[ "$(json 'r["findings"][0]["sites"]')" = "['selftest/scratch_st/tpcallback.c:8 callback:mbedtls_ssl_write (library mbedtls)']" ] \
  || fail "$CUR: tpcallback site is $(json 'r["findings"][0]["sites"]')" "$out/gate.log"
echo "    tpcallback sites: $(json 'r["findings"][0]["sites"]')"

begin "T040: pointer casts are red outside the one declared module, green inside it; implicit void * and casts to void * or bytes pass"
check_red ptrcast pointer-cast
[ "$(json 'r["findings"][0]["cast"]')" = "byte-to-object" ] || fail "$CUR: ptrcast is $(json 'r["findings"][0]["cast"]'), expected byte-to-object" "$out/gate.log"
echo "    ptrcast -> pointer-cast byte-to-object: $(json 'r["findings"][0]["source"]') -> $(json 'r["findings"][0]["target"]')"
CAST_MODULE=ptrcast LEVEL=L3 gate ptrcast
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: the cast module may cast" "$out/gate.log"
LEVEL=L3 gate ptrcast_ok
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: ptrcast_ok (implicit void *, casts to void * and char *) must pass" "$out/gate.log"
CAST_MODULE=ptrcast LEVEL=L3 gate ptrcast ptrcast_ok
[ "$GATE_CODE" = 0 ] || fail "$CUR: the cast module may cast next to another module" "$out/gate.log"
"${PY[@]}" - "$out/facts/ptrcast_ok.json" "$out/facts/castcycle.json" <<'PY' || fail "$CUR: the pointer cast facts are not as documented"
import json, sys
ok, cyc = (json.load(open(p)) for p in sys.argv[1:])
assert all(f["pointer_casts"] == [] for u in ok["units"] for f in u["functions"]), "ptrcast_ok records a cast"
kinds = sorted(c["kind"] for u in cyc["units"] for f in u["functions"] for c in f["pointer_casts"])
assert kinds == ["integer-to-pointer", "pointer-to-integer"], kinds
print("    ptrcast_ok records no cast; castcycle records pointer-to-integer and integer-to-pointer")
PY

begin "T069: a narrowing or int-to-enum cast in product text is red; the gate's checked helper (rt/conv.h) and a fitting constant pass"
check_red narrowcast unchecked-narrowing-cast
[ "$(json 'r["findings"][0]["cast"]')" = "narrowing" ] || fail "$CUR: narrowcast is $(json 'r["findings"][0]["cast"]'), expected narrowing" "$out/gate.log"
check_red narrowenum unchecked-narrowing-cast
[ "$(json 'r["findings"][0]["cast"]')" = "to-enum" ] || fail "$CUR: narrowenum is $(json 'r["findings"][0]["cast"]'), expected to-enum" "$out/gate.log"
LEVEL=L3 gate narrowok
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: narrowok (fitting constant, widening casts) must pass" "$out/gate.log"
LEVEL=L3 gate narrowconv
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: narrowconv (conv_size_to_u16 of gate//rt:conv) must pass" "$out/gate.log"
"${PY[@]}" - "$out/facts/narrowconv.json" <<'PY' || fail "$CUR: the facts of narrowconv are not what the rule needs"
import json, sys
funcs = {f["name"]: f for u in json.load(open(sys.argv[1]))["units"] for f in u["functions"]}
assert "conv_size_to_u16" in funcs and funcs["conv_size_to_u16"]["file"].endswith("rt/conv.h"), sorted(funcs)
assert not any(f["int_casts"] for f in funcs.values()), [(n, f["int_casts"]) for n, f in funcs.items() if f["int_casts"]]
print("    narrowconv reads rt/conv.h from the gate's tree: its helpers are reported, their casts are the gate's")
PY
echo "    narrowcast -> narrowing, narrowenum -> to-enum; narrowok and narrowconv pass"

begin "T041: a union is red in a module the policy does not list, and only a tagged union is green in a listed one"
check_red unionbad union-not-allowed
check_red uniontag union-not-allowed
ALLOW_UNIONS=unionloose LEVEL=L3 gate unionloose
[ "$GATE_CODE" != 0 ] && [ "$(rules)" = "['untagged-union']" ] || fail "$CUR: a bare union in a listed module must be untagged-union, got $(rules)" "$out/gate.log"
ALLOW_UNIONS=uniontag LEVEL=L3 gate uniontag
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: uniontag (enum tag, then the union) must pass in a listed module" "$out/gate.log"
echo "    unionbad, uniontag unlisted -> union-not-allowed; unionloose listed -> untagged-union; uniontag listed -> pass"

begin "T043: more than one side effect per full expression, or one in a condition, is red; one per statement is green"
check_red sidemulti multiple-side-effects
check_red sidecond side-effect-in-condition
LEVEL=L3 gate sideok
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: sideok (one side effect per statement, a for third clause, declarators) must pass" "$out/gate.log"
"${PY[@]}" - "$out/facts/sideok.json" "$out/facts/sidemulti.json" <<'PY' || fail "$CUR: the side effect facts are not as documented"
import json, sys
ok, bad = (json.load(open(p)) for p in sys.argv[1:])
assert all(f["side_effects"] == [] for u in ok["units"] for f in u["functions"]), "sideok records a side effect"
kinds = [s["kind"] for u in bad["units"] for f in u["functions"] for s in f["side_effects"]]
assert kinds == ["multiple"], kinds
print("    sideok records none; sidemulti records one multiple")
PY
echo "    sidemulti -> multiple-side-effects; sidecond -> side-effect-in-condition; sideok -> pass"

begin "T044: reserved names and external names that collide are red; ordinary names, even with underscores inside, are green"
check_red namebad reserved-identifier
check_red namefuture reserved-identifier
LEVEL=L3 gate namecoll
[ "$GATE_CODE" = 1 ] && [ "$(rules)" = "['identifier-collision']" ] && [ "$(nfind)" = 2 ] || fail "$CUR: namecoll must give two identifier-collision findings, got $(rules) x $(nfind)" "$out/gate.log"
LEVEL=L3 gate nameok
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: nameok (underscore-lowercase locals and members, names that differ in more than case) must pass" "$out/gate.log"
"${PY[@]}" - "$out/facts/nameok.json" "$out/facts/namebad.json" <<'PY' || fail "$CUR: the declared name facts are not as documented"
import json, sys
ok, bad = (json.load(open(p)) for p in sys.argv[1:])
names = {(n["name"], n["kind"], n["scope"], n["linkage"]) for u in ok["units"] for n in u["names"]}
assert all(isinstance(n["defined"], bool) for u in ok["units"] for n in u["names"])
assert ("_first", "member", "member", "none") in names and ("_w", "object", "block", "none") in names, names
assert ("name_twice", "function", "file", "internal") in names and ("name_sum_tags", "function", "file", "external") in names, names
assert ("_Count", "object", "file", "internal") in {(n["name"], n["kind"], n["scope"], n["linkage"]) for u in bad["units"] for n in u["names"]}
print("    nameok and namebad record their names with scope and linkage")
PY
echo "    namebad, namefuture -> reserved-identifier; namecoll -> identifier-collision (both names); nameok -> pass"

begin "T047: plain int, long, short and unsigned in members, file-scope objects and exported signatures are red; fixed-width types are green"
LEVEL=L3 gate intbad
[ "$GATE_CODE" = 1 ] && [ "$(rules)" = "['plain-integer-type']" ] && [ "$(nfind)" = 4 ] || fail "$CUR: intbad must give four plain-integer-type findings (the member, the object, the short parameter in the prototype and in the definition), got $(rules) x $(nfind)" "$out/gate.log"
LEVEL=L3 gate intok
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: intok (fixed-width types, size_t, bool, char, enum, pointers; plain int only in a local) must pass" "$out/gate.log"
echo "    intbad -> plain-integer-type (long member, unsigned object, short parameter twice); intok -> pass"
begin "T048: plain char as an operand of arithmetic, comparison, shift or index, or widened, is red; bytes as unsigned char are green"
check_red charbad plain-char-arithmetic
LEVEL=L3 gate charok
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: charok (unsigned bytes, char equality with ASCII, char as a call argument) must pass" "$out/gate.log"
"${PY[@]}" - "$out/facts/charok.json" "$out/facts/charbad.json" <<'PY' || fail "$CUR: the plain char facts are not as documented"
import json, sys
ok, bad = (json.load(open(p)) for p in sys.argv[1:])
assert all(f["plain_chars"] == [] for u in ok["units"] for f in u["functions"]), "charok records a plain char use"
contexts = [c["context"] for u in bad["units"] for f in u["functions"] for c in f["plain_chars"]]
assert contexts == ["comparison"], contexts
print("    charok records none; charbad records one comparison")
PY
echo "    charbad -> plain-char-arithmetic; charok -> pass"

begin "RED (B2): the limits, one case each, the boundary exact (50 passes in the green module, 51 fails)"
check_red len51 function-length 51
check_red linehide function-length 51
check_red file501 file-length 501
check_red params7 parameter-count 7
check_red nest5 nesting-depth 5
check_red gotos cyclomatic-complexity 17
check_red packed statement-count 61
check_red longline line-length 253
check_red macrofn macro-defined-function
check_red splitbody split-function-body

begin "levels: L2 allows 51 lines, L1 has no limit but recursion, L2 reports a possible pointer cycle as info"
LEVEL=L2 gate len51
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: len51 at L2 should pass" "$out/gate.log"
LEVEL=L1 gate len51 file501 params7
[ "$GATE_CODE" = 0 ] && [ "$(nfind)" = 0 ] || fail "$CUR: no limit at L1" "$out/gate.log"
LEVEL=L1 gate selfrec
[ "$GATE_CODE" = 1 ] && [ "$(rules)" = "['recursion']" ] || fail "$CUR: recursion must fail at L1" "$out/gate.log"
LEVEL=L2 gate fpcycle
[ "$GATE_CODE" = 0 ] && [ "$(rules)" = "['indirect-cycle-possible']" ] && [ "$(json 'r["findings"][0]["severity"]')" = info ] || fail "$CUR: fpcycle at L2 is an info" "$out/gate.log"
LEVEL= gate clean
[ "$GATE_CODE" = 0 ] && grep -q "treated as L3" "$out/gate.log" || fail "$CUR: no level means L3, with a note" "$out/gate.log"
echo "    ok (a policy entry without level: $(grep note "$out/gate.log"))"

begin "fail closed: a module without facts, facts without a module, a dependency without facts, a partial file"
cp "$out/facts/clean.json" "$out/case/clean.json"
printf '[module."%s:clean"]\nlevel = "L3"\n[module."%s:ghost"]\nlevel = "L3"\n' "$pkg" "$pkg" > "$out/policy.toml"
"${RIGOR[@]}" structure --facts "$out/case" --policy "$out/policy.toml" --out "$out/result.json" > "$out/gate.log" 2>&1
[ $? = 1 ] && [ "$(rules)" = "['policy-module-without-facts']" ] || fail "$CUR: a policy module without facts must fail" "$out/gate.log"
printf '[module."%s:other"]\nlevel = "L3"\n' "$pkg" > "$out/policy.toml"
"${RIGOR[@]}" structure --facts "$out/case" --policy "$out/policy.toml" --out "$out/result.json" > "$out/gate.log" 2>&1
[ $? = 1 ] && [ "$(rules)" = "['module-not-in-policy', 'policy-module-without-facts']" ] || fail "$CUR: facts without a policy module must fail" "$out/gate.log"
LEVEL=L3 gate xb
[ "$GATE_CODE" = 1 ] && [ "$(rules)" = "['missing-dep-facts']" ] || fail "$CUR: xb without the facts of its dependency xa must fail" "$out/gate.log"
"${PY[@]}" - "$out/facts/selfrec.json" "$out/case/partial.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d["units"] = []
json.dump(d, open(sys.argv[2], "w"))
PY
rm -f "$out/case/clean.json"
printf '[module."%s:selfrec"]\nlevel = "L3"\n' "$pkg" > "$out/policy.toml"
"${RIGOR[@]}" structure --facts "$out/case" --policy "$out/policy.toml" --out "$out/result.json" > "$out/gate.log" 2>&1
[ $? = 2 ] || fail "$CUR: a facts file whose source has no unit must be exit 2" "$out/gate.log"
[ ! -e "$out/result.json" ] || [ "$(json 'r["status"]')" = FAIL ] || fail "$CUR: a stale result reads as PASS"
echo "    ok: findings for the first three, exit 2 for the partial file"

begin "IMPOSSIBLE: what the real build refuses never reaches the gate (#include of a .c, statement expressions, a macro renaming a type of rt/conv.h)"
run "$out/inc.log" build "$pkg:included_s" && fail "$CUR: a source that includes another .c built" "$out/inc.log"
grep -q "'inc2.c' file not found" "$out/inc.log" || fail "$CUR: expected 'file not found'" "$out/inc.log"
echo "    included: 'inc2.c' file not found (only the source being compiled and declared headers are inputs)"
run "$out/unproto.log" build "$pkg:unprotocycle_s" && fail "$CUR: a call through an unprototyped pointer built" "$out/unproto.log"
grep -q "Wstrict-prototypes" "$out/unproto.log" || fail "$CUR: expected -Wstrict-prototypes for unprotocycle" "$out/unproto.log"
echo "    unprotocycle: refused by -Werror (-Wstrict-prototypes)"
for n in stmtexprrec stmtnest; do
  run "$out/$n.log" build "$pkg:${n}_s" && fail "$CUR: $n built" "$out/$n.log"
  grep -q "Wgnu-statement-expression" "$out/$n.log" || fail "$CUR: expected -Wgnu-statement-expression for $n" "$out/$n.log"
  echo "    $n: refused by -Wpedantic -Werror (-Wgnu-statement-expression)"
done
run "$out/rename.log" build "$pkg:narrowrename_s" && fail "$CUR: a product macro renaming a type of rt/conv.h built" "$out/rename.log"
grep -q "rt/conv.h: a macro renames a name the checked conversions use" "$out/rename.log" \
  || fail "$CUR: expected rt/conv.h's #error for narrowrename" "$out/rename.log"
echo "    narrowrename: refused by rt/conv.h (#error: a product macro renames a type its helpers use, T069)"

begin "a wrapper unit (a source that only includes its implementation header) is scanned through the real rule"
run "$out/wrap.log" build "$pkg/wrapper:wrap_s" --show-full-output || fail "$CUR: buck2 build failed" "$out/wrap.log"
wpath="$(awk -v t="$pkg/wrapper:wrap_s" 'index($1, t) {print $2}' "$out/wrap.log" | tail -1)"
[ -f "$wpath" ] || fail "$CUR: no facts for the wrapper: '$wpath'" "$out/wrap.log"
"${PY[@]}" - "$wpath" <<'PY' || fail "$CUR: the wrapper's functions are not reported under the header"
import json, sys
unit = json.load(open(sys.argv[1]))["units"][0]
assert unit["src"].endswith("wrapper/wrap.c"), unit["src"]
names = {f["name"]: f for f in unit["functions"]}
assert sorted(names) == ["wrap_sum", "wrap_twice"], sorted(names)
assert all(f["file"].endswith("wrapimpl.h") for f in names.values()), names
assert any(x["path"].endswith("wrap.c") and x["lines"] == 2 for x in unit["files"]), unit["files"]
print("    wrap.c (2 lines) is listed; wrap_sum and wrap_twice are reported under wrapimpl.h")
PY

begin "WARM: an unchanged tree executes no action"
build_all "$out/build2.log" || fail "$CUR: buck2 build failed" "$out/build2.log"
WARM="$(executed "$out/build2.log")"
[ "$WARM" = 0 ] || fail "$CUR: $WARM actions executed on an unchanged tree" "$out/build2.log"
echo "    0 actions executed"

begin "an edit that changes one source re-runs that module's actions only"
sed -i "\$ s|\$| /* edited $(date +%s%N)-$$ */|" "$scratch/selfrec.c"
build_all "$out/build3.log" || fail "$CUR: buck2 build failed" "$out/build3.log"
n="$(executed "$out/build3.log")"
echo "    executed $n actions (the unit of that source; the join too when the unit facts changed)"
[ "$n" -ge 1 ] && [ "$n" -le 3 ] || fail "$CUR: expected a handful of actions" "$out/build3.log"

begin "WARM again"
build_all "$out/build4.log" || fail "$CUR: buck2 build failed" "$out/build4.log"
[ "$(executed "$out/build4.log")" = 0 ] || fail "$CUR: actions executed on an unchanged tree" "$out/build4.log"
echo "    0 actions executed"

echo "elapsed ${SECONDS}s"
echo "selftest/structure.sh: all checks passed in $SECONDS s (cold build: $COLD actions, warm: $WARM)"
