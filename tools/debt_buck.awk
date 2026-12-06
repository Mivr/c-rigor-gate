# The targets of one BUCK file, for tools/debt.sh, without Buck2: awk -v package=PKG -f tools/debt_buck.awk PKG/BUCK
# It reads the form the gate's macros take (docs/debt.md): `load(...)`, `NAME = VALUE` and `macro(key = VALUE, ...)`, where a VALUE is a string,
# a list of values, `glob([...])`, a NAME bound before, or values joined by `+`. Anything else stops it (exit 2).
# One line per call: KIND TAB NAME TAB key=item,item,... TAB ... An item `glob:PATTERN` is a pattern for debt.sh to expand.
BEGIN { failed = 0; position = 1; count = 0 }
{ text = text $0 "\n" }
END {
  tokenize(text)
  while (!failed && position <= count) statement()
  exit failed ? 2 : 0
}
function stop(why) { if (!failed) printf "debt_buck.awk: %s/BUCK: %s\n", package, why > "/dev/stderr"; failed = 1; position = count + 1 }
function tokenize(source,    rest, piece) {
  rest = source
  while (length(rest) > 0) {
    if (match(rest, /^[ \t\r\n]+/) || match(rest, /^#[^\n]*/)) { rest = substr(rest, RLENGTH + 1); continue }
    if (match(rest, /^"[^"\\\n]*"/)) { piece = substr(rest, 2, RLENGTH - 2); token[++count] = "s"; word[count] = piece }
    else if (match(rest, /^[A-Za-z_][A-Za-z0-9_]*/)) { token[++count] = "n"; word[count] = substr(rest, 1, RLENGTH) }
    else if (match(rest, /^[0-9]+/)) { token[++count] = "s"; word[count] = substr(rest, 1, RLENGTH) }
    else if (match(rest, /^[][(),=+]/)) { token[++count] = substr(rest, 1, 1); word[count] = token[count] }
    else { stop("a character the reader does not know: " substr(rest, 1, 1)); return }
    rest = substr(rest, RLENGTH + 1)
  }
}
function expect(kind) { if (token[position] != kind) stop("expected " kind ", found " word[position]); position++ }
function statement(    name) {
  if (token[position] != "n") { stop("a statement starts with " word[position]); return }
  name = word[position++]
  if (token[position] == "=") { position++; bound[name] = value(); return }
  expect("(")
  if (name == "load") { while (!failed && token[position] != ")") position++; expect(")"); return }
  call(name)
}
function call(kind,    key, line, name, held) {
  line = ""; name = ""
  while (!failed && token[position] != ")") {
    if (token[position] != "n") { stop(kind ": a call takes keyword arguments only"); return }
    key = word[position++]
    expect("=")
    held = value()
    if (key == "name") name = held
    line = line "\t" key "=" held
    if (token[position] == ",") position++
  }
  expect(")")
  if (name == "" || index(name, ",")) stop(kind ": no name, or more than one")
  print kind "\t" name line
}
function value(    joined, part) {
  joined = term()
  while (!failed && token[position] == "+") { position++; part = term(); joined = joined == "" ? part : part == "" ? joined : joined "," part }
  return joined
}
function term(    held, name) {
  if (token[position] == "s") { held = word[position++]; if (index(held, ",") || index(held, "\t")) stop("a comma or a tab in a string"); return held }
  if (token[position] == "[") return list()
  if (token[position] != "n") { stop("a value starts with " word[position]); return "" }
  name = word[position++]
  if (name == "glob") return glob()
  if (name == "True" || name == "False" || name == "None") return name
  if (!(name in bound)) stop("the name " name " is not bound before")
  return bound[name]
}
function list(    joined, part) {
  expect("[")
  joined = ""
  while (!failed && token[position] != "]") {
    part = value()
    joined = joined == "" ? part : part == "" ? joined : joined "," part
    if (token[position] == ",") position++
  }
  expect("]")
  return joined
}
function glob(    patterns, count_of, i, held, joined) {
  expect("(")
  patterns = list()
  if (token[position] != ")") stop("glob takes one list and nothing else")
  expect(")")
  count_of = split(patterns, held, ",")
  joined = ""
  for (i = 1; i <= count_of; i++) joined = joined (i > 1 ? "," : "") "glob:" held[i]
  return joined
}
