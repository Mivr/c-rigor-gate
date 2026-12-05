# The rules of native/tools/style about the text of C files. String and character literals are taken out first.
function problem(what) { printf "%s:%d: %s\n", FILENAME, FNR, what }
function braces(word) { # after a condition, `else` and `do` comes a block
  if (after != "" && word != "{" && !(after == "else" && word == "if") && !(after == "while" && word == ";")) problem("a body of " after " without braces")
  after = ""
  if (depth > 0 || control != "") {
    depth += (word == "(") - (word == ")")
    if (depth == 0) { after = control; control = "" }
  }
  if (word ~ /^(if|for|while|switch)$/) control = word
  if (word ~ /^(else|do)$/) after = word
}
function opening(word) { # the body of a function opens on a line of its own, at the left
  if (word == "{" && before == ")" && level == 0 && whole != "{") problem("a function that does not open with `{` alone on a line")
  level += (word == "{") - (word == "}")
  before = word
}
function short(word) { return word ~ /^[A-Za-z_][A-Za-z0-9_]?$/ && word !~ /^(i|j|if|do)$/ }
function directive() {
  if (/^#(ifndef|define) / && short($2)) problem("a short name: " $2)
  if (/^#include [<"]/ || /^#ifndef / && FNR == 1 || /^#endif$/ || $0 == "#define _POSIX_C_SOURCE 200809L") return
  if ($0 == "#define " guard || /^#if defined\(__x86_64__\)$|^#else$/ && FILENAME ~ /(^|\/)sha256_blocks\.c$/) return
  problem("a directive that is no #include and no include guard")
}
{ sub(/\r$/, "") }
FNR == 1 { guard = /^#ifndef / ? $2 : "<none>"; after = control = before = ""; depth = level = 0 }
FNR == 501 { problem("more than 500 lines") }
length($0) > 160 { problem("a line of " length($0) " characters") }
/\?\?[=\/'()!<>-]/ { problem("a trigraph") }
{ gsub(/"([^"\\]|\\.)*"|'([^'\\]|\\.)*'/, "\"\"") }
/<%|%>|<:|:>|%:/ { problem("a digraph") }
/\/\/|\/\*/ { problem("a comment") }
/\\[ \t\f\v\r]*$/ { problem("a line that goes on in the next one") }
/_Pragma/ { problem("a pragma") }
/^[ \t]*#/ { directive(); next }
{
  whole = $0
  while (match($0, /[A-Za-z0-9_]+|[^ \t]/)) {
    word = substr($0, RSTART, RLENGTH)
    $0 = substr($0, RSTART + RLENGTH)
    if (short(word) && !(before == "." && earlier ~ /^[0-9]+$/)) problem("a short name: " word)
    braces(word)
    earlier = before
    opening(word)
  }
}
