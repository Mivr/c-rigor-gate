# Trust without a human in the loop (P003 section 10, as built by T132)

One exception comes first: since #270 an approval that loosens a check needs a human countersignature (below,
"Human signatures"). Otherwise no human approves anything. P003 section 10 replaces "one trusted signer" with: a check where a program can decide;
otherwise a **claim** signed by a separate identity, limited by kind and by a debt cap, open to refutation, and
recorded in an append-only ledger that every verdict will bind. T132 builds the mechanisms as a **library with a
command-line surface**. No existing gate calls them: nothing changes in any grade.

## Built (library, tested, not wired)

### Signer roles
`gate/signer_roles.toml` (`[principal.<name>] kinds = [...]`), read by `approvals.load_roles`. With the roles file
given to `approvals_resolve.load_approvals` (`--signer-roles`), an approval counts only if the signer's principal is listed with its
kind, else `forged-approval` / `kind-not-allowed-for-signer`. A principal not listed signs nothing. The shipped file
gives `orchestrator` every kind that exists today. Details: `docs/gate.md`.

### Human signatures (#270, built and wired)
Unlike the rest of this page, this rule is on in every gate that reads approvals. An approval of a kind that loosens a
check (every kind today) counts only with a countersignature `<sha256>.json.human.sig` in the namespace
`c-rigor-gate-human` by a key of `gate/human_signers`, a file apart from `allowed_signers` and `signer_roles.toml`. The
agent roles sign tightening only. The shipped file lists one interim key, held by the lead Claude session on the owner's authority (2026-11-30) until
he replaces it with his own. Reasons and the owner's steps: `docs/gate.md`, "Human signatures".

### Resolved approvals and git facts (#358, wired)
The grader's `clone` step verifies the approvals once and reads git once. It writes the results, unsigned, to
`<work>/approvals.resolved.json` and `<work>/gitfacts/`. Every later gate in the same grade (contract, suppressions,
layout, decoupling, witness, tests, mutants, sanitizer modes, the unused-approvals report) trusts these files and does not
verify the signatures again. Only the grader writes them, and it writes them read-only. A new grade clears them first.
So `--work` must be writable by the grader alone, just as for `results/` and `test-results/`. Whoever can write there
can already change a grade's results. A verification error is stored in the file, not dropped. Every gate that reads
approvals raises it again, so the grade always stops on it. Details: `docs/grade.md`, "Git facts and resolved
approvals (#358)".

### Judges read only their manifest (#359)
Every gate that judges evidence, from `contract` to `mutants-witness`, is judged by a module that reads only the files
its manifest names (`docs/judges.md`); the grade driver keeps Buck2, git and the `Grading`, and adds only the metadata
listed in `docs/judges.md` (time, action counts, Buck2's stderr, exit codes, the facts build's targets, where it
wrote a file, the hash of a package it wrote), never over a key the judge set. A unit test runs every judge over evidence
recorded from real grades, from a directory that holds only its closure, under a hostile working directory, time zone,
hash seed and environment, and requires the recorded bytes. What this does not give yet: under the default engine the
judges still run in the grade's process, so their closure is an action key only with `--engine graph` (below, #364),
and some closures still hold functions
that can start a process (in `gitrun`, `approvals` and `grade_tree`, through `contract` and `gitfacts`; in `cscan`),
which no judge runs (#373, #395). A unit test reads every function of every module of every judge closure for the clock,
randomness, processes, the network and the environment, apart from those named functions (`docs/judges.md`,
Purity).

### Judge results from the action cache (#364, wired with `--engine graph`)
With `rigor grade --engine graph` the judgement of every gate that has a judge (`contract` to `mutants-witness`) is a
Buck2 action
(`rigor_judge`, rules/grade_graph.bzl; docs/grade.md "Engines"), so a cached grade takes a whole gate result from the
action cache. A cached result is only as good as its key. The key of a judge action holds:

- **the judge's code**: its `rigor_py_closure` (every module it imports, and the gate files it opens as declared
  resources), each file by its bytes; an undeclared import is an `ImportError` on the worker (`local_enabled = False`),
  never a stale hit (#360);
- **every byte it reads**: each file of its manifest is a source file of the generated package `gate-judges` (named
  `in/<sha256>`; Buck2 keys it by its own digest of the bytes, never by the name). Where each goes is the judge's
  layout document, itself an input (`judge_io.layout_bytes`): the action makes its input directory from it
  (`judge_io.lay_out`, each file at `<role>/<name>` with its digest checked, empty directories included), so the names
  are in the key and no product file name reaches the BUCK file or a path Buck2 handles (canary `odd-file-names`);
  the third-party lists are the closure's own resources, not a
  copy of the grader's checkout. A file a loader opens next to a role's file is laid out next to it
  (`graph_judges.SIBLINGS`: `facts_policy` reads the `ram-budget.toml` next to the policy). A read the layout misses
  is not a stale hit but a judgement without that file (the action can open nothing else), which differs from the
  in-process judgement: the whole-pack comparison of the engines found this one (`ram-over-budget`), and
  `gate/tests/test_graph_engine.py` judges a budget both ways. The manifest the action reads is written by the rule from the roles in the package's
  BUCK file, with paths relative to the input directory: no path of the grading reaches the key, and the action can
  open nothing else (RE only; `python3 -I -S -B`, so no `PYTHONPATH`, user site or working directory);
- **an earlier judgement**: `mutants-witness` reads the head's `mutants` result, without the driver's metadata of
  `mutants` (time, action counts, Buck2's stderr), which the judge never reads (`gate/tests/test_graph_later.py` judges
  every recorded case both ways). Judged in the J2 batch (no module to mutate), its action takes the judgement
  document of `mutants`' action in the same build as an input (`rigor_judge`'s `after`), an output of that action and
  so in the key through it; `judge_io.after_role` lays out only a document of the gate `judge_io.AFTER` names for the
  role. Judged at its turn (a witness to build, or one equal to the head), its `head` is a file the driver writes from
  J2's judgement after the baseline step (`graph_later.Later.head_document`), as `grade.run_gates` writes the file the
  in-process step reads, and it is in the key by its bytes like any role's file;
- **the interpreter**: the worker image digest is a platform property of every action (`sb.worker_image`, "Worker
  image" below), so a judgement made under another image is another key.

What the key does not cover is not read by the judge: the clock, the environment, randomness, processes and the working
directory are refused by the purity test of every module of every judge closure (`docs/judges.md`, Purity), and every
recorded judgement, run through the rule's own entry over its closure alone and an input directory laid out as the rule
lays it out, gives the recorded bytes (`gate/tests/test_graph_engine.py`). The driver keeps what is not a judgement and
is bound by `gate_sha`: whether a gate runs (the statuses before it), the baseline step, the driver's metadata, the copy
of the evidence. A judgement of a gate that then does not run is discarded. The evidence the stages build through
`gate-evidence` has the configuration, and so the keys, the in-process build gives it: no new kind of action is trusted
there. `selftest/grade_engine.sh` holds this for every transition: graded right after the in-process grade of a fresh
nonce, a graph grade executes no evidence action, for the selftest product (release, `linux_san`, `linux_msan`,
`linux_tsan`) and for a fuzz, a sim and an oracle canary whose nonce is in a source one of those modes compiles (the
fuzz harness in `linux_fuzz`, the sim world and the oracle replayer in `linux_san`), whose compile there the graph grade
must find in the cache. So a transition whose configuration drifted (new hash, new keys) fails it. A product can reach
neither package: `buckfiles` refuses every label with a cell, and the generated targets keep the default visibility;
what the product's targets gain is visibility to `gate-evidence` of their own grade (`grade_visibility`).

The document a judge action writes (`judge_io.action`) is the result, NOT_RUN, or the internal error the in-process
grade would record, and the action succeeds for all three, so the same inputs give the same cached document; the driver
refuses a document of another gate, of another shape, or whose status is not its findings' (`judge_io.read_judgement`).
Only a `MemoryError` fails the action, which Buck2 does not cache.

**What this trusts.** Anyone who can write the action cache can plant a judgement for a judge action's key: one entry is
a whole gate's result (`layering` PASS), where before it took a forged `results.jsonl` or facts file (R7 of
docs/design/grade-graph.md). So this rests on Q2 of #349 (#366, step 11): only farm workers write the action cache, and
cache-only clients upload to an instance the grader never reads. Until that is live, nothing changes for a
merge-decisive grade: it is `--uncached` (`docs/grade.md`), which passes `--no-remote-cache` to E1 and J1, so every
judge action runs on a worker and none is a cache hit (`selftest/grade_engine.sh` checks both: a repeat grade runs no
judge action, an uncached one finds none in the cache). Cached graph grades are as trustworthy as the cache's writers,
like the evidence of cached grades already was; they are the canary pack's and agents', not merge-decisive.

### The ledger (`gate/rigor_lib/ledger.py`)
A directory of `NNNNNN.jsonl` files (at most 1000 entries each) forming one hash chain. An entry is canonical JSON:
`seq` (dense from 1), `prev` (sha256 of the previous entry's bytes; 64 zeros first), `kind` (`claim`, `revocation`,
`ratchet`, `gate-change`, `tighten-only-on`, `tighten-only-off`), `subject`, `evidence` (sha256 or empty) and `at`
(UTC seconds from the caller; the library never reads a clock). The **head** is the sha256 of the last entry's bytes.

`rigor ledger verify` exits 0 only if there is no edited, non-canonical, reordered, duplicated or missing entry, no
stray or missing file, no empty file and no entry without its newline. With `--head SHA` the chain must also contain
that head: a longer chain is growth, a chain without it is truncation or a rewrite. `rigor ledger append` verifies
first and refuses on a broken chain. The last entry has no successor, so editing only it is caught by the head a
verdict binds, not by the chain alone.

### Claims
Subject `<approval kind>:<scope>:<sha256 of the approval file>` (the scope may contain colons). A `revocation` has
the same subject and the sha256 of the refuting evidence; it must name a standing claim. `standing_claims` lists the
claims not revoked (a later claim of a revoked subject stands again); `rigor ledger claims` prints them sorted.

### Debt cap
`debt(standing, module_mutants)` counts standing `equivalent-mutant` claims per module (`module_mutants` maps a module
to its mutant ids; an approval's scope is a mutant id). `over_cap(count, mutants, cap_ppm)` holds when
`count > mutants * cap_ppm // 10^6`; a module with fewer than 50 mutants may hold one. `DEFAULT_CAP_PPM = 20000` (2%).

### Tighten-only
`tighten_only(ledger)` is true from a `tighten-only-on` entry to the next `tighten-only-off`. With `--ledger DIR`
(`approvals_resolve.load_approvals(..., ledger=DIR)`) an approval whose claim entry comes after the `tighten-only-on` entry is a
`forged-approval` with reason `tighten-only`. An approval with **no** claim entry is not affected by this rule: the
rule is defined on claim order. Making every approval need a claim is part of the verdict binding below.

## Cell names (#361, #402, wired)
Unlike the rest of this page, this is about the grade itself, not about claims: which Buck2 cell a file or a label is
in decides whether the gate trusts it as its own (#317). The product's cell has a name the gate chooses (`product` by
default, `rigor grade --product-cell`, docs/grade.md "The product cell"), so these hold for any name:

- **The gate names the cell, the product never does.** The name is a lower-case identifier that is none of the cells and
  aliases the generated `.buckconfig` defines besides the product's (`cells.RESERVED`: `gate`, `toolchains`, `prelude`,
  `none` and the prelude's aliases), so a product target can never be in the gate's, the toolchain's or the prelude's
  cell. A product's own `.buckconfig*` never enters the tree, nor does any file under a directory whose name starts with
  `.buckconfig` (Buck2 reads every file of a cell's `.buckconfig.d/` as configuration, #407).
- **A file is the gate's only by the cell of the action's real output root.** The scanners (`cscan.py`,
  `structure_scan.py`, `facts_modes.py`, `facts_inert.py`) call a file the gate's when it is under
  `buck-out/<v>/{gen,art}/<cell>/` with a cell other than the product's (`cscan.is_gate_path`), and are told the
  product's cell by their rule (`--product-cell`), never by a default: `rules/facts.bzl` takes it from the macro of
  the target's own package (`native.get_cell_name()` in `rules/c.bzl`) and fails analysis if it is not the target's own
  cell; `rules/structure.bzl` and `rules/mutate.bzl` take the module's cell. A wrong name would make product text the
  gate's; `test_product_cell` shows that, so the name is load-bearing and checked. `rigor mutants` places a header of a
  mutants report by the same rule, with the cell of the tree that built it (`grade_mutants.judge`); a relative path
  outside the output root is the product's whatever its directories are called (`external/`, `third_party/`, #412).
- **A label is the gate's only by its cell.** The rules print a label of the product's cell without a cell
  (`//rt:require`), and `cscan.bind_label` writes `gate//...` only for a target in the cell the gate's own
  `gate//rt:require` resolved to; a label without a cell is the product's. `rules/third_party.bzl` writes every label
  with its cell, so its labels are never read as the product's.
- **A product can name no other cell.** `buckfiles` refuses every cell-prefixed label but the exact labels of the gate's
  allowlists, whatever the product's cell is named (`root//`, `product//`, `cn_x//` included).
- **No result shows the name.** Buck2's output is translated in one place (`grade_build`), so a verdict's findings are
  the same under every name; only `buckconfig_sha256` (the generated `.buckconfig`) changes. `selftest/grade.sh` grades
  canaries under three names, a #317 canary among them, and compares every result file and verdict whole, metadata
  included (#410), after `tools/pack_compare.py`'s normalisation and with that one sha256 made equal.
- **Nor does the product's `__FILE__` (#410).** `rules/c.bzl` compiles a cell in a subdirectory with
  `-fmacro-prefix-map=<dir>/=`, `<dir>` being what the root cell's `[cells]` gives the calling package's cell (a macro
  cannot read `ctx.label.cell_root`; a cell at the project root and the gate's own cell get no map). So `__FILE__` and
  `__builtin_FILE()` in a source and in a header of its own package spell `core/x.c` in a grade under any name, as in
  the product's own root-cell build (canary `file-macro-cell`, graded under the three names). The macro map changes
  nothing else: line markers of the `-E` text, the AST, diagnostics and debug info keep the path Buck2 handed over
  (`<cell>/core/x.c`), so `ProductRoot` stays the one strip for the scanners, and the fuzz judge's `product_frame` still
  maps a crash frame once (measured: the `-E` text of a test differs only in its `__FILE__` strings, its line markers and
  its structure facts are byte-identical, and so are the `-E` text, facts and structure facts of a source without
  `__FILE__`). Not closed: a header of another package is included through Buck2's header tree,
  `buck-out/v2/art/<cell>/<package>/__<lib>__/<hash>/buck-headers/`, whose cell segment and hash both change with the
  name, so its `__FILE__` still does; no prefix map can take that off. `-ffile-prefix-map` was not taken: it would also rewrite debug
  info for the product cell's compiles only, so a frame `product/x.c` could be a product file already mapped (a
  directory named like the cell) or one compiled elsewhere still to be mapped, and the judge could no longer strip
  exactly once. The map only ever removes the leading `<dir>/`, and a product path can never begin with `buck-out`
  (`product_layout.ALWAYS_EXCLUDED`), so a mapped path is never one the scanners take for the gate's.
- **The product lies in its cell's directory, and a source path is stripped exactly (#402).** The tree's root is a
  gate-owned scaffold cell (`project`, generated files only); the product is the cell `<name>` in the directory `<name>/`
  (`[cells] <name> = <name>`), so `grade/` and every later generated package can live outside the product's cell. The
  name can also not be `project`, `grade` (the scaffold's directory for generated packages) or `cache` (a path Buck2
  ignores at the root). Buck2 hands the compiler a source of that cell by its path from the project root
  (`product/core/core.c`). One gate-owned helper, `cscan.ProductRoot.relative`, turns such a path into the
  product-relative path every fact, finding, mutant id, policy and baseline uses (`core/core.c`). It is told the cell and
  the cell's directory as Buck2 itself renders `ctx.label.cell_root` for the action (`--product-cell`, `--product-root`;
  `.` for a cell at the project root, `./<cell>` or the bare `<cell>` for the cell's directory, anything else refused
  at start), never a default. It takes off the leading segment `<cell>` of a path
  relative to the action's real working directory (an absolute path only below that directory, as given or as it
  resolves), by an exact match: never a substring, never a segment found later in the path, and only once, so a product
  directory `product/` of the cell `product` stays `product/x.c`. Anything else is refused, never passed through: a path
  outside the working directory, one that does not start with exactly that segment (`gate/...`, `x/product/...`,
  `productx/...`), and one whose rest is empty, leaves the cell (`..`) or starts in `buck-out`. A refusal stops the
  scan, so the action and the gate that needs its facts fail. Only paths that are neither the compiler's own buffers
  (`<built-in>`), the toolchain's (`--system-root`) nor of the action's output root reach it; those keep the names they
  always had. Every reader uses it: `cscan` (line markers of the `-E` text; a `#line` never moves the scan, so its
  name is never mapped into the product), `facts_modes`, `facts_inert`, `structure_scan` (AST locations, the include
  list, the declared files, `static:FILE:NAME` keys) and `mutate/gen.py` (the report's files and the main file in every
  mutant id); `mutants_gate.product_path`, policies and baselines read only what these wrote, so nothing is stripped
  twice. Two readers only name files in free text and may meet a file of another cell or a generated one: `po2c` (the
  files in a catalog build error) and the fuzz judge (the top frame of a crash, `fuzz_gate.product_frame`, told
  `./<cell>` by the driver). They map a path that begins with exactly the cell's directory (`ProductRoot.holds`) through
  the same helper and keep any other path as Buck2 or the compiler wrote it. A path that `holds` but that the helper
  refuses fails the catalog's build action in `po2c`; in the fuzz judge it is the product's text (a `#line` changes the
  line table), so the crash stays `fuzz-crash` with the frame as written and the helper's reason (`frame_refused`), never
  an error of the gate (#411). The driver runs Buck2 in the product's directory, so `//...` is still the product cell, and the `assemble`
  manifest names a product file by its product-relative path (it can never be a `gate/` or generated path,
  `product_layout.ALWAYS_EXCLUDED`). Unit tests: `test_product_root` (decoy segments earlier and later, substrings,
  `..`, absolute paths, a symlinked working directory, line markers and `#line` naming paths outside the cell);
  canaries `cell-named-dir`, `scaffold-named-dirs`, `line-outside-cell`.
- **The gate's generated packages lie outside the product's cell, and nothing of the product's is written (#362).** The
  packages a grade generates (`gate-structure`, `gate-oracle`, `gate-perf`, `gate-mutants`) are written into the
  scaffold cell, `grade/<cell>/` (`grade_packages`), never into the product's directory: no BUCK file of the product is
  extended (the `c_structure` targets read each module's files from its `<name>_csrc`) and no `PACKAGE` file is written.
  So `buckfiles` judges exactly the bytes the build reads, and a product path can never collide with a generated one.
  `rigor grade` checks it on both trees after the grade: every product file has the bytes, inode and ctime `assemble`
  gave it, and nothing else is in the product's directory (`grade_context.require_unwritten`, exit 2 otherwise).
  - *Reaching them.* A product cannot name a generated target: `buckfiles` refuses every label with a cell
    (`project//grade/...` too; `grade//...` is no cell at all), and a generated target is visible only to the generated
    packages of its own grade (a `c_perf` target's `_perf` to `//grade/<cell>/...`, everything else to its own package).
    Canary `scaffold-cell-dep`.
  - *Being reached.* A product target is visible to its own cell's generated packages exactly as it was before #362,
    when they lay in the product's directory (`rules/grade_packages.bzl` `grade_visibility`, read from the root key
    `rigor.grade_root` the product cannot set): one without a visibility to all of them, one with a visibility to those
    its own patterns named, every module to `gate-structure`. Nothing of another cell's grade sees it.
  - *Shadowing them.* Results name a target of `gate-mutants`, `gate-perf` and `gate-oracle` as one of the product's
    packages (`//gate-perf:x_perf`), as before. The driver hands Buck2 the real label and writes back only labels of
    the tree's own `grade/<cell>/` (`grade_packages.label`, `shown`), and the gate refuses (exit 2) to write such a package
    while the product has a top-level directory of that name, so the spelling is never the product's. A product
    directory `grade/` or `project/` is a package of the product's cell like any other (`<cell>/grade/...`, never the
    scaffold's `grade/`): canary `scaffold-named-dirs`.
  - *Reading them as the product's.* In a generated package the gate macros read `//pkg:name` as the product's cell
    (`product_label`), so the generated text is what it was; the rules still take the product's cell from the module
    (`ctx.attrs.module.label.cell`), never from where the target lies. Unit tests: `test_grade_packages`.

## Worker image (#363, wired)
Like the cell names, this is about the grade itself. The judges' closures run `/usr/bin/env python3` on a worker,
genrules run its `/bin/sh`, and the compilers and test binaries load its glibc: all from the image the RE workers run,
not from a pinned archive. A cached result is only as good as the promise that it came from the same image. So:

- **The gate pins the image.** Its `.buckconfig` sets `[rbe] worker_image_digest = sha256:<64 hex>`, the digest of
  the image the farm's workers run. A grading tree's generated `.buckconfig` copies that key and nothing else of
  `[rbe]` (`grade_tree.worker_image`: exactly one value of that form; otherwise the pin is empty), and sets
  `cache_only = false`. The product cannot set either: no `.buckconfig*` file of the product, and no file under a
  `.buckconfig*` directory such as `.buckconfig.d/`, enters the tree (`product_layout.ALWAYS_EXCLUDED`, and `buckfiles`
  refuses them, #407). Buck2 does read a cell's `.buckconfig.d/`, but every key the gate's rules read
  (`rbe.cache_only`, `rbe.worker_image_digest`, `rigor.sim_salt`, `rigor.sim_soak_days`, `rigor.grade_root`) is read with
  `read_root_config`, from the root cell: in a grade the gate's scaffold cell, whose generated `.buckconfig` sets them
  all and which holds no product file. The product's cell lies in its own directory (#402); its configuration, whatever
  Buck2 would find there, is read by no rule of the gate. Only a grade's `-c` overrides them.
- **The image is in every action key.** `toolchains/BUCK` reads the key and `toolchains//:platforms` sends it as the
  platform property `sb.worker_image` of every remote action (compiles, facts, test runs, judge closures, toolchain
  unpacks). The platform properties are part of the action digest, so another image is another key, and nothing
  cached under one image is served for another.
- **The farm runs an action only on that image.** The farm's scheduler matches `sb.worker_image` exactly against the
  value each worker advertises, the digest of the image it runs (the farm's configuration, outside this repository).
  An action whose pin no worker advertises is never run: it stays queued (`re_queued`). A pin that disagrees with the
  farm therefore stops grades, visibly; it cannot produce or reuse a result of another image.
- **The verdict binds it.** `inputs.worker_image_sha256` is the hex of the pinned digest, read from `assemble`
  (the tree's `.buckconfig` as Buck2 read it). It is a required input: a grade without a pin is never a PASS (exit 2),
  and `rigor verify` rejects a verdict without the key (an older gate's) or with a null one. `--expect-worker-image`
  accepts only the image the verifier trusts.
- `selftest/worker_image.sh` (a step of `product_checks`) builds every judge closure and the evidence of a small
  library (compile, facts, test run) with a fresh nonce: with the pin, every one of their actions runs on RE and
  carries it; in a copy of the project without the pin, every action of the first build (cache hits of the toolchain
  included) has another digest; with a digest no worker advertises, the judge's action gets a third digest and never
  runs. `selftest/grade.sh` checks that a real grade binds the pin and that its tree's `.buckconfig` holds it.

What this does not give:
- Buck2 and the bundled prelude read many more configuration keys than the generated `.buckconfig` sets (other
  `[buck2_re_client]` keys, `buck2.platforms`, `fbcode.disable_re_tests`, ...). Those are closed only because no
  product file can be configuration (above), not by the generated file.
- The advertisement is the farm's configuration, not a measurement. A worker that advertises a digest other than the
  image it runs defeats the binding; the farm must derive the value from the image it starts.
- A cache-only client (`.buckconfig.cache-only`) runs actions locally under the same key, so what it uploads claims
  the pinned image without having run in it. That is R7 of the design (`docs/design/grade-graph.md`), closed by Q2:
  only farm workers write the action cache (step 11). Merge-decisive grades stay `--uncached` until then.
- Judges that the grade driver still runs in its own process use the grader's `python3`, bound only by `gate_sha`: every
  judge under the default engine; under `--engine graph` none.
- A running Buck2 daemon does not give its actions new keys when the pin in `.buckconfig` changes (observed). A grade
  always starts its own daemon in a fresh tree, and `selftest/worker_image.sh` uses one daemon per pin.
- A new worker image needs a gate commit that changes the pin. Until it is merged, grades queue on a farm that only
  advertises the new image.

## Not built (later tasks)
- The **arbiter** identity and its key as the only one in `allowed_signers`; removing kinds from `orchestrator`.
- The **refuter** (nightly, runs a refutation test and appends a `revocation`).
- **Verdict binding:** `core.inputs` carries the ledger head; `rigor verify` rejects a rewritten history. The gates
  passing `--signer-roles` and `--ledger`, and reading the debt cap.
- Automatic entry of the three tighten-only events (tripwire green, canary passes, more than five revocations a week).
- The **previous-gate rule** (section 10.3), ratchet and gate-change entries written by the tools, the weekly digest.
- The identities still share a uid and a host, so separation is detective (P003 10.6).
