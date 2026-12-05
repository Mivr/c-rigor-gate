"""The nightly part of a `c_fuzz` run (#449 change 8): a dictionary, value profile and a kept corpus pinned by hash.

Only a grade with `-c rigor.fuzz_tier=nightly` gets any of it: at merge the macro passes none of the attributes below, the
run script and its command line are those of a merge run, and the action stays the same. See docs/fuzz.md, "Nightly".
"""

load("@gate//rules:structure.bzl", "CSources")

# The string, character and integer constants of the module's own sources as a libFuzzer dictionary: one `"..."` entry per
# line, bytes outside printable ASCII as `\xNN`, 2 to 64 bytes. Comments and `#include` lines are skipped. An integer above
# 255 also gives its 2-byte or 4-byte form in both byte orders. The fuzz trial of 2026-12-02 made its dictionary the same way.
_DICT_AWK = r"""
BEGIN { for (k = 1; k < 256; k++) ord[sprintf("%c", k)] = k; named["n"] = 10; named["t"] = 9; named["r"] = 13
  named["a"] = 7; named["b"] = 8; named["f"] = 12; named["v"] = 11; named["e"] = 27; quote = sprintf("%c", 34); apostrophe = sprintf("%c", 39); backslash = sprintf("%c", 92) }
function byte(value) { if (value >= 32 && value <= 126 && value != 34 && value != 92) return sprintf("%c", value)
  return sprintf("\\x%02x", value) }
function digit(ch) { return index("0123456789abcdef", tolower(ch)) - 1 }
function emit(text, count) { if (count >= 2 && count <= 64) print quote text quote }
function literal(body,   at, ch, out, count, value, width) {
  out = ""; count = 0; at = 1
  while (at <= length(body)) {
    ch = substr(body, at, 1); at++
    if (ch != backslash) { out = out byte(ord[ch]); count++; continue }
    ch = substr(body, at, 1); at++
    if (ch in named) value = named[ch]
    else if (ch == "x") { value = 0; while (digit(substr(body, at, 1)) >= 0 && substr(body, at, 1) != "") { value = (value * 16 + digit(substr(body, at, 1))) % 256; at++ } }
    else if (ch ~ /[0-7]/) { value = ch + 0; for (width = 1; width < 3 && substr(body, at, 1) ~ /[0-7]/; width++) { value = (value * 8 + substr(body, at, 1)) % 256; at++ } }
    else value = ord[ch]
    out = out byte(value); count++
  }
  emit(out, count)
}
function bytes(value, width, big,   out, at, part) {
  out = ""
  for (at = 0; at < width; at++) { part = int(value / 256 ^ (big ? width - 1 - at : at)) % 256; out = out byte(part) }
  emit(out, width)
}
function number(text,   value, at) {
  value = 0
  if (text ~ /^0[xX]/) { for (at = 3; at <= length(text); at++) value = value * 16 + digit(substr(text, at, 1)) }
  else { value = text + 0; emit(text, length(text)) }
  if (value > 255 && value < 65536) { bytes(value, 2, 0); bytes(value, 2, 1) }
  else if (value >= 65536 && value < 4294967296) { bytes(value, 4, 0); bytes(value, 4, 1) }
}
{
  line = $0; at = 1
  if (!comment && line ~ /^[ \t]*#[ \t]*include/) next
  while (at <= length(line)) {
    ch = substr(line, at, 1)
    if (comment) { if (substr(line, at, 2) == "*/") { comment = 0; at += 2 } else at++; continue }
    if (substr(line, at, 2) == "/*") { comment = 1; at += 2; continue }
    if (substr(line, at, 2) == "//") break
    if (ch == quote || ch == apostrophe) {
      end = at + 1; body = ""
      while (end <= length(line) && substr(line, end, 1) != ch) { width = substr(line, end, 1) == backslash ? 2 : 1; body = body substr(line, end, width); end += width }
      literal(body); at = end + 1; continue
    }
    if (ch ~ /[A-Za-z_]/) { while (substr(line, at, 1) ~ /[A-Za-z0-9_]/ && at <= length(line)) at++; continue }
    if (ch ~ /[0-9]/) {
      end = at; while (substr(line, end, 1) ~ /[0-9A-Fa-fxX]/ && end <= length(line)) end++
      number(substr(line, at, end - at)); at = end; continue
    }
    at++
  }
}
"""

def nightly_attrs(name, deps, nightly):
    """What the macro passes to the rule: nothing at merge; at nightly the flag, the modules' sources and the kept corpus."""
    if not nightly:
        return {}
    return {
        "dict_sources": [dep + "_csrc" for dep in deps if dep.startswith(("//", ":"))],
        "kept": native.glob([name + ".kept/*"]),
        "nightly": True,
    }

def nightly_dict(ctx: AnalysisContext) -> Artifact:
    """The dictionary of the modules the harness calls (`dict.txt`), sorted and without duplicates."""
    sources = []
    for dep in ctx.attrs.dict_sources:
        sources += dep[CSources].srcs + dep[CSources].headers
    out = ctx.actions.declare_output("dict.txt")
    program = ctx.actions.write("dict.awk", _DICT_AWK)
    script = ctx.actions.write("dict.sh", [
        "set -u",
        'program="$1"; out="$2"; shift 2',
        ': > "$out.raw"',
        'for f in "$@"; do LC_ALL=C awk -f "$program" "$f" >> "$out.raw" || exit 1; done',
        'LC_ALL=C sort -u "$out.raw" > "$out" || exit 1',
        'rm -f "$out.raw"',
    ], is_executable = True)
    ctx.actions.run(cmd_args(["/bin/sh", script, program, out.as_output()], sources), category = "fuzz_dict")
    return out

# Lines of the run script, nightly only. Before the budget: the kept corpus must be named by its sha256 (the pin: a file
# whose bytes changed is refused, and the action fails) and joins the seed inputs. The budget adds the dictionary, value
# profile and an output directory for new units, read once (`-reload=0`, so the run still repeats).
NIGHTLY_SEEDS = [
    'nkept=0',
    # The list has no newline after its last line.
    'while IFS= read -r f || [ -n "$f" ]; do',
    '  [ -n "$f" ] || continue',
    '  h="$(sha256sum "$f")" || exit 1',
    '  [ "${h%% *}" = "$(basename "$f")" ] || { echo "fuzz: kept corpus file $f is not named by its sha256 (${h%% *})" >&2; exit 1; }',
    '  mkdir -p "$work/seed"; cp "$f" "$work/seed/${h%% *}"; nkept=$((nkept + 1))',
    'done < "$FUZZ_KEPT"',
    'ndict="$(grep -c "" "$FUZZ_DICT")"; ndict=$((ndict + 0))',
    'mkdir -p "$work/new"; set --',
    '[ -d "$work/seed" ] && { ls "$work/seed" | LC_ALL=C sort | sed "s|^|$work/seed/|" | paste -sd, - > "$work/seeds"; set -- -seed_inputs=@"$work/seeds"; }',
    'set -- "$@" -use_value_profile=1 -reload=0',
    '[ "$ndict" -gt 0 ] && set -- "$@" -dict="$FUZZ_DICT"',
    'set -- "$@" "$work/new"',
]

# After the verdict: a passing run reduces seeds, kept corpus and new units (`-merge=1`, with value profile) into the next
# kept corpus, one file per unit named by its sha256. A failing run leaves it empty.
NIGHTLY_KEEP = [
    'mkdir -p "$FUZZ_KEPT_OUT" "$work/reduced" "$work/seed"; nreduced=0',
    'if [ "$v" = pass ]; then',
    '  setarch -R "$bin" -merge=1 -use_value_profile=1 -artifact_prefix="$work/" "$work/reduced" "$work/seed" "$work/new" >>"$work/merge.txt" 2>&1 || : > "$work/merge.failed"',
    '  [ -f "$work/merge.failed" ] || for f in "$work/reduced"/*; do',
    '    [ -f "$f" ] || continue; h="$(sha256sum "$f")" || exit 1; cp "$f" "$FUZZ_KEPT_OUT/${h%% *}"; nreduced=$((nreduced + 1))',
    '  done',
    'fi',
]

NIGHTLY_REPORT = [
    '  echo "nightly: dictionary of $ndict entries, value profile, $nkept kept corpus file(s); next kept corpus: $nreduced file(s)"',
    '  [ -f "$work/merge.failed" ] && echo "nightly: the reduction failed; no kept corpus"',
]
