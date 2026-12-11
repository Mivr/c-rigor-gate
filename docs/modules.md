# The modules of the C gate (`native/modules`)

The C programs of the gate (`native/`) are cut into modules, so that one issue changes one module and its pull request runs the tests
that the change can reach. `native/modules` says what the modules are; `native/tools/modules` answers questions about it, and
`native/tools/modules check` (run by `native/tools/test.sh`) holds it to the tree.

## The file
One stanza per module, a key and one value on each line, `#` starts a comment:

```
module native/scan        # a directory and its Buck2 package: the module owns every file below it, but those of a module below it
kind program              # library, judge, program or tests
dep native/src            # a module whose header it includes (also through another header) or whose functions it calls
uses native/rigor         # a module whose programs the tests of this one run, without linking them
test cases:scan/*         # unit:NAME, cases:COLLECTION/NAME (or COLLECTION/*) or script:NAME, as native/tools/test.sh names them
own native/tests/scan/    # a file, or a directory when it ends with /, outside the directory that belongs to the module
```

Before the first module:
- `whole PATH` names what every module depends on (the build rules, `native/tools/`, this file): a change of it runs everything.
- `fixture PATH` names data that only looks like C (the golden cases of the judges, the trees of the glue tests).
- `inert ERE` names paths outside `native/` that no build and no test reads (`^docs/.*\.md$`). The list stays short; a path is
  put on it only when nothing under `native/` and no test can read it.

A path has one owner: the first `own` that covers it, else the deepest module directory that holds it. A path under `native/`
that has neither is the whole tree's (`all`). A path outside `native/` is `-` when an `inert` line matches it, and the whole
tree's (`all`) otherwise.

The module of kind `tests` (`native/tests`) is the harness that the tests of every module run through: `replay`, `vectors.c`,
`changed`, the trace programs, its `BUCK`. A change of any of its files selects every test. The tests of one module, and their
data, are that module's (`own`).

## What `check` holds
1. Every key is known and every module is named once; every `kind` is one of the four.
2. Every `dep` and every `uses` is another module, and the deps have no cycle.
3. Every file that git knows under `native/` (not only C) has a module as its owner, or is under a `whole` path or a fixture,
   so a new directory cannot go unseen. No two headers have one name.
4. Every `#include "..."` of a file in a module's directory, and every include of the headers it reaches, is a header of the module
   itself or of a `dep`. (A Buck2 library sees only the headers of its direct deps, so the deps must also cover the headers that
   headers include.)
5. The deps of each module's `BUCK` are its `dep` lines, no more and no fewer (modules of kind `tests` are not compared).
6. Every recorded-case file (`native/tests/cases/*/*.cases`) has an owner, and a `test` of that owner runs it (`cases:COLLECTION/NAME` or `cases:COLLECTION/*`), so `affected` never leaves a case out.

The red and green cases of each rule are `native/tools/modules_test`.

## The questions (interface of `native/tools/modules`)
| Call | Output | Exit |
|---|---|---|
| `check` | one line `modules check: ...` per problem | 0 none, 1 some |
| `owner PATH...` | `PATH<tab>OWNER` per path; OWNER is a module, `all` or `-` | 0 |
| `deps MODULE...` | the modules these need, themselves included, one per line, in the order of the file | 0 |
| `users [--direct] MODULE...` | the modules that need these, themselves included; `--direct`: one step, to read the graph, not to select tests | 0 |
| `affected PATH...` | the test selection: the modules whose tests the change reaches, one per line, or the one line `all`; nothing when every path is inert | 0 |
| `tests MODULE...` or `tests all` | the tests of these modules, one per line, each once | 0 |
| `scope MODULE PATH...` or `scope all PATH...` | `PATH<tab>OWNER` per path the module may not change | 0 none, 1 some |

`affected` is `all` when a path is the whole tree's or the harness's. Otherwise it is the owners of the paths, every module that
uses them through `dep` (transitively), and then each module that `uses` one of those (one step: its tests run the changed
program; its own users are not reached through that). It has no `--direct`.

A wrong call, a module that is not in the file, or a file that cannot be read is exit 2. A PATH argument `-` reads paths from
standard input, one per line. `MODULES` names another file than `native/modules`.

## Issues and pull requests
- An issue names one module with the label `module:<path>` (for example `module:native/scan`). Its pull request changes only what
  `native/tools/modules scope <path>` lets through: the module's files, its `own` paths, and inert paths (`docs/**.md`). A rename
  counts as both of its paths, so a file cannot leave a module that way. `native/modules` itself is the whole tree's: a change of a
  module's deps or tests goes through a `module:all` issue.
- `module:all` is set only by the cloud planner, only for work that really spans modules (a toolchain bump, a rename across the
  tree), and with at most one such issue open at a time. Its pull request runs the full test set; the reviewer requires it.
- On a pull request the tests are those of `affected` on the changed paths (`git diff --name-only --no-renames BASE...HEAD`); when
  it says `all`, every test runs, and on `main` every test runs.

## Building and testing one module
`native/tools/cc_build.sh` reads `native/modules`: each module (but those of kind `tests`) is compiled with only its own directory
and its deps' directories on the include path, as Buck2 compiles it, and becomes an archive; each program links its entry and the
archives, users before deps. A file that moves from one module to another needs only its stanza changed, not the script.
`native/tools/test.sh OUT --only TEST...` runs the named tests alone; with no name it is exit 2, so an empty selection never
passes. The tests a change reaches:

```
set -e
changed=$(git diff --name-only --no-renames origin/main...HEAD)
selected=$(printf '%s\n' "$changed" | native/tools/modules affected -)
if [ -z "$changed" ] || [ "$selected" = all ]; then
  native/tools/test.sh out/release
elif [ -n "$selected" ]; then
  native/tools/test.sh out/release --only $(native/tools/modules tests $selected)
else
  echo "only inert paths changed: no test is selected"
fi
```
A failed `git diff` stops the script, and an empty diff runs every test.
