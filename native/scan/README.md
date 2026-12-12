# rigor-scan

## The node kinds

`native/scan/ast_kinds.h` declares `enum node_kind`, one kind for each clang spelling the scan reads, and `native/scan/ast_kinds.c` holds
`node_spellings[]`, the spelling of each kind. `KIND_OTHER` comes first and stands for every spelling that has no kind of its own; `NODE_KIND_COUNT`
comes last. Every kind between them is sorted by name, in the byte order of `LC_ALL=C sort`, and `node_spellings[]` lists them in the same order.

No number of a kind outlives a run: the scan sets a kind from its spelling when it reads the syntax tree, compares kinds only with each other, and
writes words, never the number of a kind, to its facts. So sorting renumbers the kinds and changes no output.

A new kind takes three lines, each in its sorted place: its line in `enum node_kind`, its line in `node_spellings[]`, and its line in the list
of `native/tests/node_kinds_test.c`. The test fails when the enum is out of order, when the list misses a kind, or when a spelling gives back
another kind. Two pull requests that add different kinds then touch different lines, and rebasing one onto the other stays mechanical: put each
line where its name sorts.
