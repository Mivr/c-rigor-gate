# `rigor grade`: the grading pipeline

```
gate/rigor grade --product-repo R --base B --head H --task TASK.toml --product products/<p>/product.toml \
                 [--approvals DIR] [--witness DIR] [--perf DIR] [--oracle DIR] [--sim-salt FILE] [--sign-key KEY] \
                 [--tier merge|nightly] [--uncached] [--only GATE,...] [--product-cell NAME] [--allow-dirty-gate] \
                 --work DIR --out verdict.json
```
Exit 0 is an overall PASS, 1 a FAIL, 2 an internal error (the verdict, if one is written, is a FAIL). `R` must be a local directory.
`--work` is locked while the grade runs: a second grade in it is refused. What an earlier grade left there (and the earlier
`verdict.json` and `.sig`) is removed first, so a grade never reads another grade's files and a crash never leaves an old PASS.
Before that, the Buck2 daemons of the earlier grade's trees are stopped with `buck2 kill` (when the tree still has its `buck2`). A process
still running in either tree after that is exit 2 ("N process(es) still running in ... after `buck2 kill`"), for `rigor grade` and
`rigor lane mutants` alike, and nothing is removed (#385). A process is in a tree when its working directory, its root directory, its
program or any file it holds open is in the tree, also one removed since (`/proc/PID/{cwd,root,exe,fd/*}`); the same count ends every
grade. A grade runs as one user: the processes of other users, root's among them, cannot be read and are not counted.

The driver (`rigor grade` and `rigor lane mutants`) ends every process that descends from it, also one that left its session or came from a
double fork (#613); #644 is about the rest. Before its first Buck2 command it becomes the child subreaper of its processes (`PR_SET_CHILD_SUBREAPER`); if it cannot, that is
exit 2. Once it holds the lock on `--work` it writes `grade.started` there, with the boot's id
(`/proc/sys/kernel/random/boot_id`). At every end, after `buck2 kill`, it kills and reaps every process that is still its descendant
until none is left, and only then writes `grade.ended`; processes that outlast 128 rounds of that, or a process list it cannot read, are
exit 2 without `grade.ended`. A grade that was killed (SIGKILL, a crash) leaves `grade.started` without
`grade.ended`; the next grade in that work directory then stops with exit 2 before it touches anything ("an earlier grade in ... started
in this boot and has no clean end"), until its processes are ended and `grade.started` is removed by hand. A start mark that is a
well-formed id of another boot ends nothing that could still run, and is no reason to stop; any other start mark without `grade.ended`
stops the next grade the same way. A driver that runs out of memory exits at once: it writes no `grade.ended` and ends none of its
processes, so the next grade stops until they are ended by hand. A container killed during a grade takes its processes with it, but a
next container on the same work directory sees the same boot id and stops too, until `grade.started` is removed.

## The programs
`gate/rigor` is a shell script that starts the C program `rigor`. It builds the target `gate//native:programs` (`rigor` and the tools that the
rules call) with the pinned Buck2, from the commit of its own checkout, in a clone of its own under `TMPDIR`. The result stays in `gate/programs`, with
the commit and the sha256 of each program beside it, and is used again only while the checkout is clean, at that commit, and every program
has its recorded sha256. A command holds a lock on the programs until it ends. With uncommitted changes in the checkout (a warning says so: the programs
are those of the commit) and with `--uncached`, the command gets a build of its own, which goes when the command ends. A wrapper that was killed with
SIGKILL leaves `rigor-programs.*` in `TMPDIR` and `gate/programs.*`. No later command uses them, and they can be deleted.

`--uncached` compiles the programs without the cache too, and refuses them when one came from it. The toolchain trees still come from it, so they are compared with their manifests first, uncached, on a
worker (`docs/toolchain.md`). A tree that differs ends the command with exit 2 and names the manifest and the first path: without a toolchain to trust there
is no program that could write a verdict.

Only Linux tools are needed on the host: a POSIX userland, `bash`, `git`, `jq` (the selftests), `ssh-keygen`.

## How a grade runs
The driver (`native/grade/`) is one C program. It calls git, and Buck2 commands, which are the entries of one BXL script, `rules/grade.bxl`:

1. The driver copies the inputs, clones the product, reads the git facts, verifies the approvals and assembles the grading tree (below).
2. `first` queries the product, builds the tests in release and san and the facts, and judges 11 gates, up to `tests-stub`.
3. `modes` runs when `build` passed: it builds the tests in msan and tsan, the facts of the sanitizer twins and the structure, and judges
   `structure`, `mode-divergence`, `applicability`, `tests-msan` and `tests-tsan` once the tests built clean in release and san. What `first`
   built is read again, not built. So a product that does not build never builds its sanitizer modes, and no command holds every mode at once.
4. The driver reads the judgements, applies the baselines, decides which of the remaining gates run, and writes the generated packages for them.
5. When `mutants` is due, the commands `mutants` build its evidence first, 12 modules each (`mutants-1`, `mutants-2`, ...), three at a time in
   the head's daemon and one at a time when the grade is uncached. They judge nothing: a mutant that does not build is data for `later`.
   So no command holds every module's mutants in flight.
6. `later` builds the evidence of `fuzz`, `sim`, `oracle`, `perf` and `mutants`, and judges it; the mutants are built already, so it only
   reads them. The witness gates are judged here too when nothing has to be built for them.
7. `witness` runs only when the witness needs a tree of its own: the daemon of the head's tree is stopped, the witness tree is assembled, and one command in its
   own daemon builds and judges it.
8. The driver writes the results and the verdict, stops the daemons, checks the trees, and signs.

**A judge is an action.** `rigor judge GATE` reads a manifest that names its input files and writes one result ([judges.md](judges.md)). In a grade it
runs on a worker, over declared inputs, so the action cache answers for a judge whose inputs are the same. A FAIL is a successful action with a failing
result, and is cached like a PASS. A judge that stops, or whose exit code, result and findings disagree, ends the grade with exit 2.

**The plan and the answer.** The driver puts the plan, the judge and the gate-owned files in `<tree>/grade/inputs`. The plan names every file there; the script
fails when the directory holds another one or lacks one. The script answers with one JSON document that carries the plan's id. The driver reads it only when the command
ended with exit 0, the id is that of the plan it just wrote, and Buck2's event log is whole and shows no action that failed for a reason other than its own program.

**When the farm fails.** A failure of the farm is never a finding about the product. `first` is not repeated. `modes`, `later`, `witness` and each part
of `mutants` are repeated once. After that the grade is exit 2, and a part that fails stops the parts beside it.
A worker that kills a program (out of memory) reports an exit code, so that counts as the program's failure.
An action that runs out of time is the product's failure when the product's code can run in it or make it slow (a test, a fuzz or perf run, a compile, a link),
and the farm's when it runs only the gate's own programs on the gate's inputs (`judge`, the fact scanners, the mutant list and reports, `bin2c`,
`po2c`, `enum2c`, `sim_merge`, `sim_report`, the third-party lists): `gate_only_kinds` in `native/grade/event_log.c`. `selftest/files.sh` checks that each
kind of action in `rules/` is on exactly one of the two lists, so a new kind must be placed (#533). It reads every string of a `category =` value or a `"category":`
key, both branches of a conditional too, and a value that is anything else (a name, a sum) fails the check, since it cannot say which kind it is. So that each
category is written where the check reads it, the Starlark of `rules/` and `native/` has no `**` and no `getattr` in its code (strings and comments aside)
but on the lines that the check lists by file and by their exact text, each with its reason: a listed line that changes must be listed again. `rules/` and `native/` are the gate's own code, which every review reads: this check
backs the review up and does not replace it, and any other way to hide a category is the review's to find.

**Limits of a command.** A Buck2 command is stopped when its event log has shown no new event for 15 minutes in a merge grade, or for an hour in a
nightly one, and in any case after 4 hours. Either ends the grade with exit 2 and says which limit it hit.
Buck2 writes a snapshot of its own state into the log every few seconds, also while it only waits, so a snapshot is not progress; a package
loaded, a target analysed or an action started or ended is. A large product may take long, but a command that makes progress writes such events all along.
One action that runs alone for longer than the quiet limit of its tier is stopped too.

**Signals.** SIGHUP, SIGINT, SIGQUIT and SIGTERM stop the running command and the daemons, then the grade ends with exit 2. After a SIGKILL the next grade in the
same work directory stops with exit 2 until the processes of the killed grade are ended and its `grade.started` is removed (#613).

### The work directory
`results/<gate>.json` (what the verdict is made of), `applicability.json`, `approvals.resolved.json`, `gitfacts/`, `inputs/` (the copies of the inputs), `src/` (the clone), `tree/` and
`tree-witness/` (the grading trees), `commands/` (the answer, the messages and the event log of each Buck2 command), `judges/` (the plans that the driver made for a judge).
The facts and reports that the judges read are build outputs in the tree's `buck-out`.

## The gates
`gate/order.txt` is the order of the gates in the verdict. A gate that did not run has no result: it is NOT_RUN, and that fails the verdict. A gate that fails by findings does not
stop the others, except where the table says so. An internal error in a gate is its `internal-error` FAIL; the later gates do not run, and the exit code is 2.

"After a clean build" in the table means: `assemble`, `buckfiles`, `build`, `tests-release` and `tests-san` passed, otherwise NOT_RUN. Every gate that compiles also needs `toolchain`.

| Gate | What it does |
|---|---|
| `clone` | clones R (`--no-local --no-hardlinks`, without replace objects, grafts, hooks, fsmonitor or any configuration of the host), resolves B and H in the clone, and checks H out. Then it reads, once, everything that a later gate learns from git: "Git facts and resolved approvals" below. Later gates never read R. |
| `contract` | the diff against the task contract, `TASK.toml` ([gate.md](gate.md)) |
| `suppressions` | suppression patterns in the added lines (`forbidden-pattern`) and in every file that is graded at H (`forbidden-pattern-in-tree`), so one that was committed before B is found too. An approval covers both. |
| `assemble` | builds `<work>/tree` (below). Findings: `bad-path`, `unsupported-entry` (a symlink or gitlink that the layout would copy), `product-cell-refused` (#418, "The product cell"); info `ignored-by-gate` and `product-manifest` (the sha256 of the copied product files, so the verdict commits to them). Without a tree nothing that builds runs. |
| `toolchain` | is the toolchain the one that `toolchains/*.manifest` pins? `--uncached` verifies it once, before anything compiles: PASS with info `toolchain-verified`, or FAIL with `toolchain-mismatch`. A cached grade passes with info `toolchain-not-verified`. |
| `buckfiles` | the `BUCK` files of the product may only call the gate's macros with literal arguments ([product-checks.md](product-checks.md)), and every code file is in the layout ("Layout coverage" below) |
| `semantic-suppressions`, `symbols` | the facts of every module in release, against `products/<p>/policy.toml`. `symbols` also owns the `threads` declaration of every `c_test`: `threads-undeclared` (the test, or a library it links, references `pthread_create` or `thrd_create` without `threads = True`) and `threads-vacuous` (the reverse). Without the facts both are NOT_RUN, and `build` says why. |
| `layering` | the architecture contract `architecture.toml` ([layering.md](layering.md)). Without one: PASS with info `no-architecture`. |
| `decoupling` | the decoupling rules under their baseline ([decoupling.md](decoupling.md)). Without `decoupling.toml`: PASS with info `not-applicable`. |
| `build` | every test of the product builds in release and san. Findings: `build-failed` (target, mode), `missing-output`, `query-failed`, `no-results-targets`. |
| `structure` | recursion and size limits from clang's AST ([structure.md](structure.md)). A plan with no module is `no-structure-modules`. |
| `mode-divergence` | the release facts of each module against its san, msan and tsan twins ([product-checks.md](product-checks.md), "Modes"): `mode-divergent-code`. Also `missing-san-twin`, `missing-msan-twin`, `missing-tsan-twin` (a release target without its twin in that mode; msan leaves out the targets it cannot build), `missing-release-twin` (target, and `mode` but for san: a twin without its release target), `modes-build-failed` (target, mode) and `no-mode-targets` (no release facts at all). |
| `applicability` | which checks apply to which module, from computed facts ([profiles.md](profiles.md)). `fuzz`, `sim` and the mutation gates read its table. |
| `tests-release`, `tests-san` | every id of `expected-tests.json` passed, with an assertion, in that mode; none is missing, double or removed. In role `test-author` only presence is judged: the head is the stub commit. |
| `tests-msan`, `tests-tsan` | the same for the results of those modes. `tests-msan` expects every id except those of a test that links a sysroot library beyond libc and pthread (info `msan-not-applicable`). `tests-tsan` expects the ids of the tests with `threads = True`; without one it passes with info `no-threaded-tests`, and `tests-msan` without a test to run with info `no-msan-targets`. A sanitizer runtime that dies at start-up is the one error `sanitizer-startup`: the worker must allow `personality(ADDR_NO_RANDOMIZE)`. |
| `tests-stub` | role `test-author` only: "The stub check" below |
| `fuzz`, `sim`, `oracle` | after a clean build: the sections below |
| `perf` | after a clean build: the cost counts of the perf targets against their complexity classes ([perf.md](perf.md)) |
| `mutants` | after a clean build: mutation testing of every library of the product, below. Not applicable in role `test-author`. |
| `witness-tests`, `mutants-witness` | the witness gates, below |

Every result passes through the baselines of its gate, if the product has any ([baselines.md](baselines.md)): a listed error that a human signed for and that did not grow becomes the info
`baselined`, and the gate is BASELINED instead of PASS. One version only: the approvals may name at most one version of a product's baseline for a gate, signed or not, and two or more are the error
`baseline-version-conflict`, which covers nothing ([baselines.md](baselines.md#one-signed-version-per-product-and-check-343)). Then the verdict is made from the results, in the order of `gate/order.txt`.

`--only GATE,...` runs the named gates and what they need. A verdict of such a grade is never a PASS.
Its plans name those gates (`only`), and `first` and `modes` build only what they read. `contract`, `suppressions` and `buckfiles` build nothing,
so with only those `first` does not load the product. The tests of release and san are built for `build`, the `tests-*` gates and the gates of
`modes`. The facts are built for `semantic-suppressions`, `symbols`, `layering`, `decoupling`, `applicability` and `mode-divergence`.
In `modes`, the tests of msan and tsan are built for their own gates, the structure for `structure` and `applicability`, and the twins for `mode-divergence`.

## The grading tree
`<work>/tree/` is built from nothing and contains only:
- `gate/`: the gate at the commit that `rigor` runs from, read as git blobs. Its own `.buckconfig` and `.buckroot` are not copied, because it is a cell here and not the root.
  Neither are `canaries/`, `docs/`, `native/tests/`, `plan/`, `products/`, `selftest/` and `tripwires/` (`native/grade/assemble.c`): no target of a grade reads them, Buck2's file
  watcher would hash them in every grade, and `gate_sha` binds them with the rest of the commit.
- `<product cell>/`: the product files, read as git blobs of the clone at H (so no attribute, filter or symlink plays a part), when `product.toml` `[layout] include` matches them, none of `exclude`
  does, and they are not always excluded (`.buckconfig*`, `.buckroot`, `*.bzl`, `tools/**`, `third_party/**`, `toolchains/**`, `prelude/**`, `gate/**`, `.git*`, `**/buck-out/**`).
- `grade/`: the inputs of the plan, the tools of the rules (`grade/tools`, the programs that the gate built), and the generated packages.
- a generated `.buckconfig`: the cells, the bundled prelude, `[buck2_re_client]`, `[http]` and the worker image of the gate's own `.buckconfig`, the platform `toolchains//:linux_release`, the key `[rigor]`
  of the gate, the file watcher `fs_hash_crawler` (the default one can miss a file in a directory that is made between two commands), and the two keys that keep the client from running or uploading
  an action (`[rbe] cache_only = false`, `[buck2] default_allow_cache_upload = false`; "`--uncached`" below).

Buck2 is the gate's pinned wrapper, `tree/gate/tools/buck2`, which checks the binary's sha256. The product's `tools/` is never consulted. The metadata of `assemble` has the
`manifest`: path and sha256 of every file of the tree.

After the grade every file of the product's directory must have the bytes, the inode and the ctime that `assemble` gave it, and nothing else may be there. Otherwise the
grade is exit 2 and there is no verdict. The directories are held the same way: each one, the product's directory itself too, keeps its inode and its ctime, so an
entry added and removed again during the grade is seen, and a directory touched (#417). An entry that is another type now is a new entry, with another
inode. The product's directory holds only regular files and directories (`assemble` writes a link of the product as an `unsupported-entry` finding, not
as a link), so a link or a special file is refused wherever it is. An entry the check cannot read is exit 2. So `buckfiles` judges exactly the bytes that the build reads.

### The product cell
The product is the cell in the directory of its name, `<work>/tree/<cell>/`, beside the root cell `project`, which holds only generated files. The gate names it (#418): with the name that the product's own `.buckconfig` at the head gives its root cell (the entry of `[cells]` or `[repositories]` whose path is `.`), with `product` when the product has no `.buckconfig` or no such entry, or with any name of
`--product-cell NAME`, which wins. A name is a lower-case identifier (`[a-z][a-z0-9_]*`, at most 32 bytes) that is none of the tree's other cells, aliases or directories.
The gate reads the product's `.buckconfig` with its own reader and hands it to nothing else: at most 64 KiB, lines of at most 1024 bytes of printable ASCII (a tab too), each blank, a comment (`#`, `;`),
a `[section]` or `KEY = VALUE`, one cell at `.` at most, and every other cell at a plain relative path (no `.` or `..` segment, nothing absolute, no `$(`). A head with a `.buckconfig.local` or a `.buckconfig.d/` is refused too, since Buck2 reads those as well. A name it may not take or a file it does not read is the error finding `product-cell-refused` of `assemble` (`path`, `reason`,
and `name` when there is one), and the product is graded under `product`. Why the product's own name: in the product's own build a header that another package includes through Buck2's header
tree has the `__FILE__` `<cell>/core/core.h`, with the cell's name, so under another name the product could tell that it is graded. No result depends on the name: the results write
a label of the product's cell without a cell (`//core:core`), or as `root//core:core` where Buck2 prints one. Only `buckconfig_sha256` changes with it. `selftest/grade.sh` grades five canaries under
three names and requires the same results. Why a cell name carries trust: [trust.md](trust.md), "Cell names".

Paths in results are relative to the product. Buck2 hands the compiler `product/core/core.c`; every reader takes the leading `<cell>/` off through one helper, which matches it exactly
and refuses anything else. The compiler's `-fmacro-prefix-map` does the same for `__FILE__`.

### The generated packages
The gate writes up to three packages into `<work>/tree/grade/<cell>/`, never into the product's directory: `gate-perf`, `gate-oracle` and `gate-mutants` (`native/grade/packages.c`,
`rules/grade_packages.bzl`). The product may not have a top-level directory of one of these names when the gate writes it (exit 2), since the results name the targets `//gate-mutants:...`.

The generated `.buckconfig` names the directory in the root key `rigor.grade_root`. From it the macros know that a product target without a `visibility` is visible to the
generated packages of its own grade, and that one with a `visibility` is visible to those that its own patterns name. A library that is not `visibility = ["PUBLIC"]` therefore fails to build its mutants
(`mutants-build-failed`). A product cannot name a generated target: `buckfiles` refuses every label with a cell.

### Daemons
A tree has one Buck2 daemon for the whole grade, and a grade never has two at once: the head's is stopped before the witness tree starts its own. `rigor grade` stops
both at the end, and waits until every process that has its working directory in a tree is gone. One that stays ends the grade with exit 2 and without a verdict.

## Git facts and resolved approvals
`clone` is the one place where a grade reads the product's history. `rigor gitfacts` and `rigor approvals resolve` are the same steps as commands.
- `<work>/gitfacts/`: `gitfacts.json` (base, head and merge base, every path that changed since the merge base with its modes, blob ids and added lines, the listing of the head, and what `decoupling` needs of the
  merge base) and `blobs/<id>` (every file that the layout copies at H and the head side of every changed path). Byte strings are latin-1 text in the JSON, one code point per byte.
- `<work>/approvals.resolved.json`: the approvals directory, verified once (name, signature, human countersignature, no symlink, strict document, `repo_sha` an ancestor of H). An error while verifying is written
  down and raised again by every gate that reads it.

Both are written read-only and are not signed. What that means for who may write in `--work`: [trust.md](trust.md), "Resolved approvals and git facts".

## Layout coverage
`[layout].include` is an allow-list, so a new product directory could go ungraded in silence. `buckfiles` therefore reads every entry of the product head (the git tree) and fails closed. *Code* is a file
named `BUCK*`, `TARGETS*` or `PACKAGE*`; a file with a C or header extension (`.c .h .inc .def`, and the C++, assembler and linker-script spellings, in any letter case); and any file that a copied `BUCK` names in a string
literal, whatever its name and place.

| Rule (all errors) | When |
|---|---|
| `ungraded-path` | code outside `layout.include`, or a submodule that is not the gate's own `gate` |
| `excluded-code` | a `layout.exclude` glob covers code. `exclude` is for other files only (documents, plans, fixtures). |
| `ignored-code` | code inside a path that is always excluded. A product's own `third_party/` would never be built, so it is refused and not ignored. |
| `stale-include` | an include glob that matches no file at the head |
| `case-collision` | two paths that differ only in letter case or Unicode normalisation |

Symlinks are judged by name, like files. A product's libraries come from `gate//third_party` ([third-party.md](third-party.md)).

## Fuzz in the pipeline
The `fuzz` gate runs every `c_fuzz` target of the product, in the platform `toolchains//:linux_fuzz`. The rule, the judge and its findings: [fuzz.md](fuzz.md). A target that does not build is `fuzz-build-failed`.
- **What must be fuzzed:** every module whose row of the applicability table holds `fuzz`, and every module that the policy marks (`fuzz = true`, or `parser` in its `profile`), needs a `c_fuzz` target that lists it in `deps`
  (`fuzz-missing`). `fuzz_runs`, when the policy sets it, is the least the target must run (at most 2000000); a `runs` in the `BUCK` file below it is `fuzz-short`. A run short of its own budget is `fuzz-budget-short` ([fuzz.md](fuzz.md)).
- **Regression inputs:** an input that once crashed is committed into the target's `corpus`, and its sha256 into the gate-owned `products/<p>/fuzz-regressions.json` (`{"<target label>": ["<sha256>", ...]}`), which the verdict binds.
- The corpus files are product files: the layout must include them.
- The run is deterministic (a fixed seed and a number of runs, never a time), so the action cache answers a repeat grade.
- A product without a `c_fuzz` target and without a module that must be fuzzed passes with info `no-fuzz-targets`. Role `test-author`: not applicable.

## Simulation in the pipeline
The `sim` gate runs every `c_sim` target of the product in san, and the hashes of seeds 0 to 9 in release, which must be equal. The kit, the judge and its findings: [sim.md](sim.md). A target that does not build is `sim-build-failed`.
- **Salt:** `--sim-salt FILE` (lower-case hex, at most 64 bytes) is the grader's hidden salt of the seeds. Without it the product's `sim-salt.public`, beside `policy.toml`, is used, and without that none. Only its sha256 enters the verdict.
- **Seeds and soak** come from the policy's `[sim.seeds]` and `[sim.soak_days]` for the tier. A target with fewer seeds is `sim-seeds-short`.
- A product without a `c_sim` target and without `[sim] required = true` passes with info `no-sim-targets`. Role `test-author`: not applicable.

## The oracle gate in the pipeline
The `oracle` gate replays hidden traces through the product's replayer and compares the output byte by byte ([oracle.md](oracle.md)). `--oracle DIR` is the bundle with the traces. It is copied into `<work>/inputs/oracle` and checked before `clone`; a defect is
exit 2. The gate writes the package `gate-oracle`: the traces, and one action that runs the policy's `replayer` (a `c_binary`) over each of them, in san. A replayer that does not build, or fails on a trace, is
`oracle-replay-failed`; its own output is never kept, since it may quote the trace. Without `--oracle` and without `required = true` the gate passes with info `no-oracle`. Role `test-author`: not applicable.

## The perf bundle (`--perf DIR`)
A hidden bundle of cost workloads ([perf.md](perf.md), "The perf bundle"). It is copied into `<work>/inputs/perf` and checked before `clone` (format, product name, every target's module in the policy; a defect is exit 2). Its digest is
`core.inputs.perf_sha256`. `rigor verify --expect-perf-sha SHA` accepts only that bundle, and `none` only a grade without one.

## Mutation testing in the pipeline (`mutants`)
What is mutated, and against which tests, is decided by the gate alone. The operators, the verdicts and the rules per function: [mutate.md](mutate.md).
- **What:** every `c_library` of the product that has sources, with zero survivors allowed. A binary, a header-only library and a generated one (`c_catalog`, `c_embed`, `c_enum`) have nothing to mutate. Every `c_library` and `c_binary` needs a table in the policy
  (`module-not-in-policy`).
- **Nothing mutated is a failure:** `no-mutated-modules` for the product, `no-mutants` for a module whose sources give none, `module-without-tests` for a module that no test of its own package lists, `mutants-build-failed` for one without a report.
- **Tests: the module's own package only.** These are the `c_test`s of the module's package that list it directly in `deps`. A test of another package never runs against the module's mutants and cannot kill one. Otherwise one composition test makes each module's mutants depend
  on nearly every other module, and a one-line edit runs them all again. The tests of a package that `decoupling.toml` declares an integration or simulation package are never a module's own. `mutants-witness` and `tools/mutants` select in the same way.
- **Stop at the first kill.** The tests of a mutant run in a fixed order, and stop at the first that fails a check. The rest are recorded as skipped, never as passed. A crash does not stop them, so no verdict depends on the order.
- **Reuse.** Every run of a mutant is an action. Its key has the module's sources, its tests and what they link, the operators, the toolchain and the gate's rules, and no path, time or nonce. A repeat grade runs none. The verdict is read from the action's output and stored nowhere else.
  `selftest/mutants_cache.sh` proves it.
- **Perf kills:** a module with perf targets in the policy is also judged by its cost ([mutate.md](mutate.md), "Perf kills").
  A perf target of the policy whose binary is not a `c_binary` of the product is `perf-target-unknown` (module, target), and its
  mutant runs leave it out.
- **Unviable ratio:** more than 25 % of a module's mutants that do not compile is `unviable-ratio`. Code that is written so that its mutants fail to compile would otherwise escape.
- **Link dependencies.** A mutant links every library that the tests link in a normal build, through every cell, without the module itself, whose mutated objects replace it. A label that is no library is `unresolved-link-dep`, and the module is not mutated.

## The witness gates (`witness-tests`, `mutants-witness`)
They judge the product's tests against an implementation that the gate holds, the witness (`--witness DIR`). Its format, the roles, the procedure and which modules are judged (W): [witness.md](witness.md).
- A bundle for another product, or with a file outside the policy's `impl` globs, is exit 2 before any build. Every mutated module needs `impl` in the policy (`impl-missing`). A module of W without an entry in the bundle is `witness-missing`.
- **`witness-tests`** needs `assemble` and `buckfiles`, not the head's tests. `<work>/tree-witness` is assembled like the head's tree, with the bundle's files in place of the head files that the `impl` globs match. Every expected test is judged on it in release and san:
  `witness-test-not-pass`, `no-assertions`, `missing-test`, `unexpected-failing-test`, `witness-build-failed` (the compiler's output is not kept).
  A clean judgement of a non-empty W also carries the info `witness-manifest` (`sha256`: the digest of the bundle's manifest).
- **`mutants-witness`** needs `witness-tests`. It mutates the witness modules of W, with the same tests and rules as `mutants`. A survivor is `witness-survived-mutant`, and its approval kind is `witness-equivalent-mutant`.
- **Not applicable** (PASS, info `witness-scope`) when W is empty.
- **The witness is the head, file by file:** `witness-tests` judges the head's results (info `witness-equals-head`), and `mutants-witness` takes over the head's findings, unless the head's result used an approval, whose kind is the implementer's.
- **A module whose witness is the head's code** and that `mutants` judged in this grade is left out of `mutants-witness` (info `witness-module-equals-head`). In role `test-author` the head's `mutants` does not run, so nothing is left out.
- A result never quotes the source of a witness.

## The stub check (`tests-stub`)
The head of a test author is the stub commit, so every new test must fail on it. The role is `role` in `TASK.toml`. The gate reads the head's results in release and san and builds nothing.
- The new ids are those of `expected-tests.json` that `expected-tests.previous.json` lacks (both beside `product.toml`). In role `test-author` the previous list is required: without it the grade is exit 2 before any build.
- Findings: `test-passes-on-stub` (id, mode), `missing-test`, `no-new-tests`; info `stub-timeout`. Any kind of failure counts. A pass in one mode is enough for the finding. No approval exists for it: the stub is the test author's to change (return a
  sentinel such as `-12345`).
- NOT_RUN unless both modes built clean. In the other roles: PASS with info `not-applicable`.

Details: [witness.md](witness.md), "The stub judgement".

## Grade tiers: `--tier merge|nightly`
`nightly` is the default and the whole grade. `merge` is the grade that a merge bot can afford. The tier is in the hashed part of the verdict, so a PASS of one tier cannot be taken for one of the other; `rigor verify --require-tier TIER` refuses it.
Every command of `grade.bxl` gets `-c rigor.fuzz_tier=TIER`, which the fuzz rules read ([fuzz.md](fuzz.md)).

| Gate | `nightly` | `merge` |
|---|---|---|
| `sim`: seeds | `[sim.seeds] nightly` of the policy (2000) | `[sim.seeds] merge` (200) |
| `sim`: soak | `[sim.soak_days] nightly` days (400), or more when a capacity row needs them (`soak-too-short`) | none: `[sim.soak_days] merge` is 0 |
| `fuzz`: budget and hang guard | 2,000,000 runs, a guard of 3,300 s per target | 200,000 runs, a guard of 600 s per target |
| every other gate | the same | the same |

## `--uncached`: grades that decide a merge
Results are outputs of the farm, and a cached grade trusts the shared action cache: whoever can write it could plant a forged result. `--uncached` passes `--no-remote-cache` to every build, so nothing is read from the cache and every action
runs on a worker, the judges too. An action that came from the cache all the same ends the grade with exit 2. The verdict records the option. **A grade that decides a merge uses `--uncached`.**

Who writes the action cache (#366): only the farm's workers, with the results of the actions they ran. The endpoint that grades read refuses a client's write, and clients that run actions
themselves (`.buckconfig.cache-only`) write to a cache of their own that no grade reads. `selftest/cache_write.sh` checks the first part in every farm validation: it asks the gate's `action_cache_address`
to store a result, with a request that names no action and so cannot store anything, and requires the answer PERMISSION_DENIED (gRPC status 7). Another answer fails it, and so does a run that cannot ask
(no `curl`, or one without HTTP/2). A grade's own client runs no action itself and uploads nothing: the tree's `.buckconfig` sets `[rbe] cache_only = false` and `[buck2] default_allow_cache_upload = false`,
and the project's configuration wins over what the user's or the host's configuration says for the same key. Merge grades still use `--uncached`: a cached grade trusts every result the farm ever stored.

The toolchain trees are the exception, because unpacking them takes minutes. They may come from the cache, and every byte of them is compared, uncached and on a worker, with `toolchains/*.manifest` ([toolchain.md](toolchain.md)): once for each daemon that
builds, before its first build. The `toolchain` gate is that check for the head's daemon. It compares llvm and sysroot, and the four Android and Java
trees only for a product with a target of an Android kind; a tree it left out would be unpacked uncached and compared by the action that unpacks it.
- A tree that differs is the FAIL `toolchain-mismatch` with `manifest`, `first_difference`, `step` (`fetch`, `verify`, `what-ran`, `verify-served-from-cache`), `exit_code` and `verifier_exit_code`. The gates that compile are then NOT_RUN. The exit code is 1.
  It is a failure of the grader and not of the product, and the verdict says so.
- `gate/rigor` makes the same check before it compiles the programs, and there a difference is exit 2 without a verdict ("The programs" above).
- No product can make this gate fail, so no canary covers it. The last step of `selftest/grade.sh` does, with a scratch gate whose `llvm.manifest` has one wrong sha256.

## The sealed environment
`rigor grade` gives Buck2, git and `ssh-keygen` an environment of its own: `HOME=<work>/home` (made empty), `TMPDIR=<work>/tmp`, `PATH=/usr/local/bin:/usr/bin:/bin`, `LANG=C.UTF-8`. No `BUCK*`, `XDG_*`, `LD_*`, `SSH_*`, `GIT_*` or proxy variable is
inherited, and no `BUCK2_BIN` is passed on either, so the grade's `gate/tools/buck2` always runs the client at `/usr/local/bin/buck2`, which must be the pinned client of [toolchain.md](toolchain.md) (the wrapper checks its sha256). Buck2 would otherwise read `$HOME/.buckconfig.local` and `$HOME/.buckconfig.d/*` on top of the project's configuration. `/etc/buckconfig*` is outside the gate's control.
`selftest/grade.sh` plants hostile configuration and requires the same `core_sha256`.

## The verdict and the inputs it binds
`core` holds `format`, the gates (id, status, number and hash of the findings), the checks and the classes they cover (below), `overall`, `uncached`, `unused_approvals` and `inputs`. `overall` is PASS when every gate is PASS or BASELINED. What varies (paths, seconds, action counts, messages) is in `metadata`. Two grades of the same inputs
have the same `core_sha256`, whether the build was cold or cached, and any other input changes it.

**The checks and the classes they cover.** `gate/check-classes.toml` (`schema = 1`) has one `[check.<gate>]` for each gate of `gate/order.txt`; a gate
without one is exit 2. Each check has exactly these keys:

| Key | Is |
|---|---|
| `kind` | `rule`, `analysis`, `measure` or `test`: what kind of evidence its PASS is |
| `applies` | the fact that makes it apply when it ran and had something to do |
| `nothing` | the info rules of its result that say it had nothing to do here (`no-fuzz-targets`, `not-applicable`, ...) |
| `classes` | the catalog classes it covers ([problem-classes](problem-classes/README.md)), each with the one label that its kind allows |

| Kind | Label | Means |
|---|---|---|
| `rule` | `removed` | the class cannot occur in code that passes |
| `analysis` | `proved` | an analysis shows its absence |
| `measure` | `measured` | a number was measured against a limit |
| `test` | `tested` | a run (tests, sanitizers, fuzzing) did not show it |

A label that the kind does not allow, such as `proved` for a `test`, is exit 2. The table is the gate's claim; it does not show that a check closes a class.

`core.checks` has one record per gate, in the order of `core.gates`: `key` (the gate id), `status` (the gate's), `applies`, `fact`, and the `kind` and
`classes` of the table. `applies` is `unknown` with the fact `not run` for a gate that did not run; `no` when its result has an info finding whose
rule is in `nothing`, with that rule (and ` role <r>` when the finding names one) as the fact; and otherwise `yes`, with the table's `applies` as the fact.
`core.classes` maps each class that some check claims to `{label, checks}`: `checks` lists those checks in the order of `core.checks`, and `label` is
the strongest label of a check that applies and is PASS (`proved` and `removed` above `measured`, above `tested`), or `not-checked`. A BASELINED,
failed, not-run or not-applicable check never raises a class.

**The format.** `core.format` is 2. Format 2 is the verdict with every key named on this page: in `core`, the gates, `checks` and `classes` (#36), `overall`, `uncached`, `unused_approvals` and `inputs`, and in `core.inputs`, every key below, `check_classes_sha256` and the three of `architecture.toml`, `decoupling.toml` and `decoupling-baseline.toml` among them. A verdict without `format` is format 1, written before #450: its `inputs` have every key below but those three. Bump the format whenever a key is added to `core` or to `core.inputs`, and keep the key set of each format in `native/command/verdict_inputs.c`. `rigor verify` checks a verdict against the key set of its own format, so a format-2 verdict without one of its keys is refused and never read as format 1. A format it does not know is refused (`verdict format N is not known`). The signature covers every byte of the verdict, so a change to any of these keys, `core.checks` and `core.classes` included, fails it.

`core.inputs` (lower-case hex or booleans; `null` only where noted):

| Key | Is |
|---|---|
| `gate_sha`, `gate_clean` | the commit of the gate; `false` if tracked files differed (`--allow-dirty-gate`) |
| `head`, `base`, `merge_base` | the commits as `clone` resolved them |
| `product` | `name` in `product.toml` |
| `task_sha256`, `product_toml_sha256`, `policy_sha256`, `expected_tests_sha256` | sha256 of `TASK.toml`, `product.toml`, `policy.toml`, `expected-tests.json` |
| `expected_tests_previous_sha256`, `fuzz_regressions_sha256`, `ram_budget_sha256` | the same for the optional files of these names beside `product.toml`; `null` without the file |
| `approvals_sha256` | digest of the approvals (name, kind and content hash of every entry); `null` without `--approvals` |
| `allowed_signers_sha256`, `order_sha256`, `check_classes_sha256` | `gate/allowed_signers`, `gate/order.txt` and `gate/check-classes.toml`. `gate/human_signers` is bound by `gate_sha` and `gate_clean`. |
| `buckconfig_sha256` | the generated `.buckconfig` |
| `worker_image_sha256` | the worker image that the gate pins in its `.buckconfig`, sent as a property of every action ([trust.md](trust.md), "Worker image"). Without a pin no grade is a PASS. |
| `toolchain_buck_sha256`, `llvm_sha256`, `sysroot_sha256`, `buck2_sha256` | `toolchains/BUCK`, the archive pins in it, and the pin of Buck2 |
| `sim_spec_sha256`, `sim_regressions_sha256` | `sim.toml` and `sim-regressions.json` beside `policy.toml`; `null` without the file |
| `sim_salt_id`, `sim_seed_digest` | sha256 of the salt, and a digest of what every seed of every `c_sim` did; `null` without a salt or a simulation |
| `oracle_sha256`, `perf_sha256`, `witness_sha256` | digests of the bundles; `null` without the option |
| `oracle_policy_sha256`, `oracle_normalise_sha256`, `oracle_excluded_sha256` | `oracle-policy.toml`, `oracle-normalise.toml`, `oracle-excluded.toml` beside `policy.toml`; `null` without the file |
| `baselines_sha256` | digest of `baselines/` beside `product.toml` ([baselines.md](baselines.md)); `null` without it |
| `architecture_sha256`, `decoupling_sha256`, `decoupling_baseline_sha256` | `architecture.toml`, `decoupling.toml`, `decoupling-baseline.toml` beside `product.toml`; `null` without the file. Format 2 only |
| `uncached`, `tier` | the two options |

Every one of these files is copied into `<work>/inputs/` before a gate runs, and the gates read the copies, so the hash is of the bytes that were used. A file that is there and cannot be copied is exit 2. A required input that is missing in a PASS is exit 2 too.

**Unused approvals.** `core.unused_approvals` lists every valid approval that no gate used, as `unused-approval` (info, with `kind`, `stem`, `scope`, `reason`). The usual cause is an edit that changed a mutant's id. It does not affect `overall`. `reason` is `not_used`, or
`gate_not_run` when a gate that could have used it did not run.

**A dirty gate.** Tracked files of the gate checkout that differ from `HEAD` are exit 2, and so is an order, a table of checks or a list of signers that is not the one of the commit, whatever git says, and a gate that got another commit since the command started. With `--allow-dirty-gate` the grade runs, records `gate_clean = false`, and is never signed; `rigor verify` rejects it.

**The signature.** With `--sign-key` and a clean gate, `verdict.json.sig` is an SSH signature over the exact bytes of the verdict that the grade wrote, in the namespace `c-rigor-gate-verdict`. ssh-keygen gets those bytes from the grade, not the file by its path (#450). Before writing the signature, the grade checks it with `ssh-keygen -Y verify` against the public key of the signing key (`ssh-keygen -y`), over the same bytes. If the signature does not verify, the grade writes no signature, removes the verdict and ends with exit 2. The key must not need a passphrase.

## `rigor verify`: what a merge bot runs
```
gate/rigor verify --verdict verdict.json --allowed-signers SIGNERS \
    --expect-head <head> --expect-gate <gate commit> --expect-policy-sha <sha256 of policy.toml> \
    [--require-uncached] [--require-tier merge|nightly] [--signature verdict.json.sig] \
    [--expect-witness-sha SHA] [--expect-oracle-sha SHA] [--expect-perf-sha SHA] [--expect-sim-salt-id SHA] [--expect-sim-spec-sha SHA] \
    [--expect-baselines-sha <output of rigor baseline digest, or none>] [--expect-worker-image <worker_image_sha256>] \
    [--expect-architecture-sha SHA|none] [--expect-decoupling-sha SHA|none] [--expect-decoupling-baseline-sha SHA|none]
```
Exit 0 only for a PASS that can be trusted. Exit 1 prints every reason for the refusal (`REJECTED: ...`), exit 2 is an internal error. It checks the signature (`SIGNERS` must allow the verdict's namespace, which `gate/allowed_signers` does not), then `core_sha256`, computed again from
`core`, `overall`, that every required input is there and well formed, `gate_clean`, and the expected values. `--expect-architecture-sha`, `--expect-decoupling-sha` and `--expect-decoupling-baseline-sha` take the sha256 of the product's file, or `none` for a product without it, as `--expect-baselines-sha` does; a format-1 verdict is refused with any of them (`verdict format 1 predates the architecture and decoupling hashes`) and accepted without them. From the verdict alone it also
computes again what follows from the checks: one record for each gate, with its id and status; each label the one its kind allows; `overall`; and
`core.classes`. So a PASS that hides a failed check, or a class raised by a check that does not apply, is rejected. The tier and every BASELINED gate are printed on each run. Trust a `core_sha256` only together with the expected values.

## `c_catalog`: translations as a const C catalog
```
c_catalog(name = "catalog", pots = ["lockers.pot", "kit.pot"], po = {"bg": ["lockers.bg.po", "kit.bg.po"]},
          langs = ["bg", "en"], source_lang = "en", symbol = "lk_catalog", runtime = "//lib/fmt/i18n:i18n",
          deps = ["//lib/base/core:core", "//lib/fmt/fmt:fmt"], names = {"codes unavailable": "CODES_UNAVAILABLE_INLINE"},
          visibility = ["PUBLIC"])
```
- `pots`: the `.pot` files of the package, in order. `po`: language to `.po` files, one per pot, in the same order, for every language of `langs` but `source_lang`, whose text is the msgid itself. `langs`: the codes; the index is the runtime's `lang`. `symbol`: the C identifier of the
  generated `const i18n_catalog_t`. `runtime`: the i18n library, whose header is `<package>/<name>.h`. `deps`: the libraries that this header includes from, because a library's `deps` are not exported.
- The macro makes a `c_library` with the header `<package>/<name>.h` (the symbol, an enum `<symbol>_msg_t` of the msgids with the constants `<SYMBOL>_<WORDS>`, and `<SYMBOL>__COUNT`) and one generated `.c`, which is never checked in. `rules/catalog.bzl` runs the program `po2c`; its output is a pure
  function of the files. The layout must include the `.pot` and `.po` files.
- **Build errors name the file, the line and the msgid.** Only `msgid`/`msgstr` and continuation lines, the escapes `\\ \" \n \t` and UTF-8 are accepted. An empty or missing `msgstr`, a msgid twice in a file, a `.po` msgid that its `.pot` lacks, and a template outside the grammar of `i18n.h`
  (`{0}` to `{9}`, `{{`, `}}`) are errors. The placeholders of the source are exactly `0..n-1`, and a translation uses the same set: one that the source uses once is used once, one that it repeats at least once. A msgid in two pots is one id if all its translations are byte-identical,
  otherwise an error.
- **Names:** WORDS is the msgid with every run of other bytes than `[A-Za-z0-9]` turned into `_`, in upper case, cut to 48 characters, with `N` before a leading digit. Two msgids with one name fail the build. `names = {msgid: WORDS}` overrides the name of a msgid that collides, and is refused where it is not needed.
- **The other gates:** the generated `.c` is compiled, scanned and symbol-checked like any source. It has no structure target and no mutants, and needs no test. Its policy table lists `exports = ["<symbol>"]`.

## `c_embed`: a binary file as a const C byte array
```
c_embed(name = "font", src = "NotoSans-Regular.ttf", symbol = "ui_font_ttf", max_bytes = 524288, visibility = ["PUBLIC"])
```
- `src`: one checked-in file of the package. `symbol`: a C identifier of at most 63 characters. `max_bytes`: 1 to 16777216, by default 1048576. `nul`: see below.
- The macro makes a `c_library` with the header `<package>/<name>.h`, which declares `extern const unsigned char ui_font_ttf[];` and `extern const size_t ui_font_ttf_len;`, and one generated `.c` that defines both as read-only data. The array holds exactly the bytes of the file.
- `nul = True` appends one zero byte after the data, so that the array is a C string. The length still leaves it out.
- `rules/embed.bzl` runs the program `bin2c`. An empty file, one over `max_bytes` and one that is not a regular file are build errors.
- The other gates see it as a `c_catalog`. Its policy table lists both symbols.
- An embedded asset needs its licence file next to it. The gate does not check that.
- With LVGL: `lv_tiny_ttf_create_data(ui_font_ttf, ui_font_ttf_len, size)`.

## `c_enum`: an enum and its decoder
`c_enum(name, symbol, values)` generates `enum <symbol>` and `bool <symbol>_decode(uint32_t raw, enum <symbol> *out)`, one `switch` that rejects every value that no enumerator has (`rules/enum.bzl`, the program `enum2c`). It is the way an integer that was read from input becomes an enum, since `(enum x)raw` is
`unchecked-narrowing-cast`. The other gates see it as a `c_embed`. The checked conversions of `gate//rt:conv`: [conv.md](conv.md).

## What `selftest/grade.sh` checks
The properties that need one product graded in several ways. What one product must fail is the business of the canaries ([canaries.md](canaries.md)).
- **cold** (a new nonce, so every action runs), then at the same time: **warm** (nothing runs, all 23 judges come from the cache, the same `core_sha256`, the signature verifies under the verdict's namespace only), **hostile** environment (the same `core_sha256`), **uncached** (nothing comes from the cache, the judges
  included), **internal error** (exit 2), both tiers, a pure implementation change, a strong witness, a witness that equals the head, an export that the policy does not list, the fuzz gate with its corpus and budget, and the role `test-author` in seven forms, among them a stub that passes in one mode only.
- At the same time as those, from the cold run on: **toolchain mismatch**, the five canaries under three **cell names**, and `selftest/mutants_cache.sh` and
  `selftest/mutants_lane.sh`. Their output is printed after the checks of the parallel steps, in this order.
- After all of it the gate checkout is unchanged and no daemon is left.

## Grading a whole product
An audit grades the whole product at one head with a task contract that allows everything (`products/annas-c/tasks/whole-repo.toml`, `allowed = ["**"]`). `contract` fails `submodule` for a changed gitlink, so the base must be the last commit that changed the `gate` pointer:
```sh
gate/rigor grade --product-repo CLONE --base "$(git -C CLONE log -1 --format=%H -- gate)" --head HEAD \
    --task products/annas-c/tasks/whole-repo.toml --product products/annas-c/product.toml --work WORK --out verdict.json
```
Most gates read the whole tree at the head, whatever the base. The gates over the diff see only what changed since it.

## Known limits
- B and H must be in what `git clone` copies (branches and tags). Pass commit ids on a branch.
- Configuration of Buck2 in `/etc` is not isolated.
- The gate's own files are read from its checkout, and git does not hash them again. A grade that counts uses a gate that was cloned freshly ([trust.md](trust.md), "The programs of the gate").
