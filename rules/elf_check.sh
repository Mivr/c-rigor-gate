#!/bin/bash
# elf_check.sh READELF NM PAGE LIB OUT EXPORT...: copy LIB to OUT when it is an AArch64 shared object whose LOAD segments are aligned to a
# multiple of PAGE, a power of two, and whose dynamic symbol table defines exactly the EXPORTs. READELF is llvm-readelf, whose every warning is a refusal.
# It finds the symbols through the dynamic section, like the loader. NM is llvm-nm, which finds them through the section headers.
set -euo pipefail
export LC_ALL=C
readelf=$1 nm=$2 page=$3 lib=$4 out=$5
shift 5
refuse() { echo "${lib##*/}: $1" >&2; exit 1; }

text=$("$readelf" --wide --file-header --program-headers --dyn-syms "$lib" 2>&1 && echo end) || refuse "llvm-readelf cannot read it: $text"
text=${text%end} # with the line breaks that the table ends in
[[ "$text" != *warning:* ]] || refuse "malformed: $(grep -o 'warning: .*' <<< "$text")"
# its name is the one text of the object that comes before the segments, and it may hold line breaks
[[ "$text" != *'[Requesting program interpreter: '* ]] || refuse "it names a program interpreter, as only a program does"
headers=${text%%$'\n Section to Segment mapping:'*} symbols=${text#*$'\nSymbol table '}
kind=$(sed -n 's/^  \(Class\|Data\|Type\|Machine\):  *//p' <<< "$headers" | paste -s -d ,)
[ "$kind" = "ELF64,2's complement, little endian,DYN (Shared object file),AArch64" ] || refuse "not an AArch64 shared object: $kind"
[[ "$headers" != *' ('[0-9]* ]] || refuse "a number of headers is not in the file header, where the loader takes it from"

segments=$(sed -n 's/^  LOAD  *\(0x[0-9a-f]*\) \(0x[0-9a-f]*\) .* \(0x[0-9a-f]*\)$/\1 \2 \3/p' <<< "$headers")
[ -n "$segments" ] || refuse "no LOAD segment"
while read -r offset address align; do
  ((align >= page && (align & (align - 1)) == 0)) || refuse "LOAD at $offset is aligned to $((align)), not $page"
  ((((offset ^ address) & (align - 1)) == 0)) || refuse "LOAD at $offset disagrees with its address $address modulo $((align))"
done <<< "$segments"

# The table as llvm-readelf prints it: its title with the number of entries, the column titles, then a line for each entry, which ends in
# one space and the name. A name with a line break makes one line too many. A section symbol is printed with the name of its section.
defined=$(printf '%s' "$symbols" | awk '
  NR == 1 { entries = $(NF - 1); next }
  NR == 2 { next }
  !match($0, /^ *[0-9]+: [0-9a-f]+ +[0-9]+ [^ ]+ +[^ ]+ +[^ ]+ +[^ ]+ /) || ($4 == "SECTION" && $7 != "UND") { exit 1 }
  { entries -= 1 }
  $7 != "UND" && RLENGTH < length($0) { print substr($0, RLENGTH + 1) }
  END { if (entries != 0) exit 1 }' | sort) || refuse "the dynamic symbols cannot be read: $symbols"
wanted=$(printf '%s\n' "$@" | sort)
[ "$defined" = "$wanted" ] || refuse "exports [$(paste -s -d ' ' <<< "$defined")], expected [$(paste -s -d ' ' <<< "$wanted")]"
listed=$("$nm" --dynamic --defined-only --just-symbol-name "$lib" 2>&1 | sort) || refuse "llvm-nm cannot read it: $listed"
[ "$listed" = "$wanted" ] || refuse "llvm-nm finds the exports [$(paste -s -d ' ' <<< "$listed")], expected [$(paste -s -d ' ' <<< "$wanted")]"
cat "$lib" > "$out"
