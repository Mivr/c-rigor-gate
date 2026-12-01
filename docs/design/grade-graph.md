# Grade as a Buck2 graph (epic #349, Phase 1): design

Status: proposal for the owner. Scope: Phase 1 of #349 only. The Python code stays; it moves into Buck2 actions.
Phase 0 (#350 `--jobs`, #351 canary selection) is independent and lands first.

## 1. Today, in one page

`rigor grade` (`gate/rigor_lib/grade.py`) runs the 26 gates of `grade_pipeline.GATES` in one Python process, one after
another, on a `Grading` object that every step reads and writes:

1. Snapshot the inputs into `<work>/inputs/` (`verdict_inputs.snapshot_inputs`: task, the 15 product files, baselines,
   approvals, `allowed_signers`, `human_signers`, `order.txt`, witness, oracle and perf bundles, sim salt). Record
   `gate_sha` and `gate_clean`. Seal the environment.
2. `clone`: hardened `git clone` of the product into `<work>/src`.
3. `contract`, `suppressions`: read git history of the clone (diff `base..head`, the graded head files) and the approvals.
   Approvals are checked with `ssh-keygen` and by git ancestry (`approvals._applies_to`).
4. `assemble`: write `<work>/tree`, with the gate commit under `tree/gate`, a generated `.buckconfig`, and the product
   files the layout allows. The product is the root cell. `copy_gate` reads 3,214 gate blobs with one `git cat-file`
   process each.
5. Every later gate does the same thing: `buck2 uquery` to find targets of a kind, write a generated package if it needs
   one, `buck2 build --keep-going --build-report`, `buck2 log what-ran`, copy the outputs to `<work>/…`, then judge
   them in-process with a `rigor_lib` module. Many gates kill the daemon when they end (`kill_daemon` is called 16 times across the grade modules),
   so the next gate starts a fresh one (about 2 s each, plus prelude analysis). `structure` appends `c_structure`
   calls to the product's own BUCK files and restores them afterwards.
6. `baselines.apply` filters each result. The verdict is built from `results/*.json` plus the bound inputs, then signed
   with `ssh-keygen`.

What already runs as cached Buck2 actions: the compiles, `c_facts` (cscan over `clang -E` output, `llvm-nm`), its
`[calls]`, `c_structure` (`structure_scan.py` per unit and a join), `ctest_results`, `c_mutants` (gen, compile, run,
collect), fuzz, sim, oracle replay and perf runs. What never runs as an action: query, planning, every judge, baselines,
the verdict, and the canary runner.

The canary pack (`canaries/runner.py`) builds a throwaway git repo per canary (base product plus `edit.sh`, or
`history.sh`, or `regress.patch` for `hist-*`), then calls `rigor grade` as a subprocess, with its own clone, gate copy,
`buck-out` and daemons. Every canary is also graded with a witness bundle, so most build a second tree. T025 measured a
cached canary at about 8 s alone (3.6 s local CPU, 8 to 9 Buck2 commands, 4 to 7 s in daemon start, query and
analysis). On the farm under load it takes about 48 s. The pack takes about 1,270 s of a 1,300 to 1,760 s farm run. The
gate list has grown since T025. Reading the code on `main`, a canary that reaches `mutants` now issues about 30 to 45
`buck2` client commands across up to 7 daemons. Step 1 measures this again.

## 2. Target shape of a grade

### 2.1 Four layers

| Layer | Runs where | Cached | What |
|---|---|---|---|
| **Prepare** | driver (Python, local) | no; it is cheap and bound by `gate_sha` | snapshot, clone, git facts, approval resolution, assemble cells, uncached toolchain check |
| **Evidence** | Buck2 actions on RE | yes (exists today) | compiles, facts, calls, structure, test results, mutants, fuzz, sim, oracle, perf |
| **Judgement** | Buck2 actions on RE (new) | yes | one `rigor_judge` action per gate, one `rigor_baseline` action per baselined check, one `rigor_verdict` action |
| **Seal** | driver | no | write `verdict.json` from the verdict artifact, sign it with `--sign-key`, print |

### 2.2 What stays outside Buck2, and why

| Work | Why it stays outside |
|---|---|
| Input snapshot, `gate_sha`, `gate_clean` | They read the grader's file system and the gate checkout. The snapshots become source files of the grade, so every action that reads them is keyed on their bytes. |
| `clone` and **git facts** (new `rigor gitfacts`) | Git history is not a file tree Buck2 can hash, and the hardened clone (`gitrun`: no replace objects, grafts, hooks) is a trust boundary of its own. `gitfacts.json` is the only thing judges learn from history: commits and merge base, changed paths with modes and blob ids, added lines per graded file, the head's tree listing, and the merge-base bytes of the headers `decoupling.toml` freezes. |
| **Approval resolution** (new `rigor approvals resolve`) | Signatures need `ssh-keygen` and the signers files, and `repo_sha` needs git ancestry. It runs once per grade, takes milliseconds, and writes `approvals.resolved.json` (valid approvals, `forged-approval` findings). Judges read that file, never a signature. Signing keys never become action inputs, so they never reach the CAS. |
| `assemble` | Buck2 only loads BUCK files that are source files. The layout filter (`product_layout`: unsafe paths, `**/.buckconfig*`, symlinks, `.gitattributes` tricks) must sit between git and Buck2. |
| `toolchain` in an `--uncached` grade | It already is a Buck2 verify action. The driver runs it once per daemon, as today. |
| **Planning** | Generated targets must be written as BUCK text before the build that uses them. The planner is a pure function of `layout.json` (one query) and the snapshot files. It is gate code bound by `gate_sha`. The judges get `layout.json` and `plan.json` as inputs, so a judgement is keyed on the plan it judges. |
| Signing, `rigor verify` | They need the private key and the verdict signers file. They are not part of a judgement. |

### 2.3 One build, or a thin driver? A thin driver over one daemon

A verdict cannot be literally one `buck2 build`. A product that does not compile makes prelude compile actions fail.
Every action that depends on them then fails too, and Buck2 has no way to turn an action failure into data for a
dependent action. Today `--keep-going` plus the build report turns failures into findings (`build-failed`,
`structure-build-failed`, NOT_RUN of later gates), and so must the new design. So a grade is a short, fixed sequence of
commands in **one daemon**:

```
prepare (driver) ──► Q   buck2 uquery  (one union query, JSON attributes of every kind any gate reads)  ─► layout.json
                     plan (driver)  writes gate-grade/BUCK and plan.json
                 ──► E1  buck2 build --keep-going --build-report  evidence of every gate but the mutation gates
                     status (driver) build report ─► status.json  (label ─► SUCCESS/FAIL, output digests)
                 ──► J1  buck2 build  judges of gates 1..23 (they take status.json and only successful evidence)
                 ──► E2  buck2 build --keep-going  mutants and witness mutants, only if J1 says build and tests PASS
                 ──► J2  buck2 build  mutants judges, baselines, rigor_verdict
seal (driver)    ──► verdict.json, .sig
```

That is 5 commands in one daemon instead of about 30 to 45 across several. E2 stays separate because mutation is the
expensive evidence, and today it runs only when the build and both test gates passed (`grade_mutants.REQUIRED`).
Building it speculatively would waste worker time on every red head. NOT_RUN keeps its meaning. A judge whose
prerequisite gate did not PASS is still an action: it reads the prerequisite's result and writes NOT_RUN. That keeps the
verdict's gate list fixed and keyed like everything else.

Rejected alternative, for now: **BXL**. One `buck2 bxl` could query, build with failures as data
(`BuildResult.failures()`), declare the judge actions and build them, all in one command. It is not used anywhere in
the gate, its failure API in the pinned binary (`tools/buck2.version`) is unverified, and it would put the planner into
Starlark. The staged driver uses only what the gate already relies on. BXL is open question Q5.

### 2.4 The judge action

Each gate becomes `rigor judge <gate-id> --inputs <manifest.json> --out <gate-id>.json`. The manifest names every
input file by role, and the result is the `GateResult` JSON of today, without volatile metadata. The rule:

```
rigor_judge(name = "j_layering", gate = "layering",
            impl = "gate//gate/rigor_lib:judge_layering",          # the module closure, 2.5
            evidence = {"facts": [...successful c_facts labels...]},
            files = {"policy": "inputs/product/policy.toml", "architecture": "inputs/product/architecture.toml"},
            after = {"toolchain": ":r_toolchain"})                    # prerequisite results, for NOT_RUN
```

Rules for every judge: no Buck2, no git, no network, no clock, no environment, no randomness. It reads only the
manifest's files and writes only `--out`. The driver adds the volatile metadata to the result file afterwards:
`seconds`, `executed_actions`, `cached_actions`, `stderr_tail`. `core` never held these, and `contains` and
`results/<gate>.json` keep their shape.

Inputs per gate. "Snapshot" means files under `<work>/inputs`. Every judge also takes its code closure and
`task.toml` (the role).

| Gate | Evidence (Buck2 artifacts) | Snapshot and driver files |
|---|---|---|
| `contract` | none | task, `gitfacts.json` |
| `suppressions` | graded head files (a filegroup of the manifest) | `gitfacts.json`, `approvals.resolved.json` |
| `buckfiles` | product BUCK and PACKAGE files as written by `assemble` | product.toml, `gitfacts.json` (tree listing, for layout coverage) |
| `semantic-suppressions`, `symbols`, `layering` | release facts (+ android facts), libc lists, `ctest_facts` | policy, architecture, third-party lists, `layout.json` (threads), `status.json` |
| `decoupling` | facts, product BUCK and sources (include lines) | decoupling.toml, decoupling-baseline.toml, `gitfacts.json` (frozen headers at the merge base) |
| `build` | none (status only) | `status.json` |
| `structure` | `structure.json` per module | policy (levels, `allow_unions`), `layout.json`, `status.json` |
| `mode-divergence` | facts and `[calls]` per mode | `layout.json` (twins, msan blockers), `status.json` |
| `applicability` | facts, structure facts | policy, third-party lists, `layout.json` |
| `tests-*`, `tests-stub` | results `.jsonl` per mode | expected-tests(.previous), `approvals.resolved.json`, `layout.json` |
| `fuzz`, `sim`, `oracle`, `perf` | their run outputs | their policy files, the applicability table artifact, tier, salt id and bundle digests (never the hidden bytes beyond what reaches Buck2 today) |
| `mutants`, `mutants-witness` | mutants reports, perf evidence | policy levels, tier, the applicability table, `plan.json`, `approvals.resolved.json` |
| `witness-tests` | results of the witness cell | expected-tests, `gitfacts.json` (scope), `approvals.resolved.json` |

`clone`, `assemble` and, in a cached grade, `toolchain` are written by the driver. They are what the driver did, not a
judgement of evidence. They enter the verdict action as files.

### 2.5 The code closure of a judge

Today rules pass one script, `attrs.source(default = "gate//gate/rigor_lib:cscan.py")`. That works only because cscan,
structure_scan and facts_modes import nothing but the standard library. Judges import many `rigor_lib` modules. Their
action must be keyed on exactly the modules they import, and fail if they import anything else:

- `gate/rigor_lib/BUCK` declares one `rigor_py` target per module, with its `deps` (the modules it imports) and
  `resources` (gate files it opens: `allowed_signers`, `human_signers`, the `third_party` lists). These become explicit
  inputs instead of paths derived from `__file__`.
- `tools/pydeps.py --check` (a unit test) parses every module with `ast` and requires the declared deps to equal the
  imports. Importing through `importlib` is refused in judge closures.
- `rigor_judge` puts the transitive closure in a `copied_dir` (a symlink tree would break `realpath(__file__)` in
  `gate/rigor` and `approvals.py`) and runs `python3 -I -S -B <dir>/rigor judge …`.
- The execution platform has `local_enabled = False` (toolchains/platforms.bzl). A worker sees only the declared
  inputs, so an undeclared import is an `ImportError`. It fails closed and is never a stale hit.

A change to `layering_check.py` changes only the judges whose closure holds it. `findings.py` or `jsonio.py` change
every judge, which is correct.

### 2.6 The verdict action

`rigor_verdict` takes `order.txt` (snapshot), every gate's baselined result, `approvals.resolved.json` (for
`unused_approvals`), and `inputs.json`. That file is written by the driver: the snapshot hashes plus `gate_sha`,
`gate_clean`, `uncached`, `tier`, `product`. The action writes the unsigned verdict with today's code
(`verdict.build_core`, `verdict_inputs.build_inputs`, `missing_inputs`). The driver copies it to `--out` and signs it.
The rule that a PASS needs every required input bound stays inside the action.

### 2.7 The grading tree: the product as a named cell

```
<work>/project/                 root cell: gate-owned scaffold only (generated .buckconfig, .buckroot); as built
                                (#402): `<work>/tree/`, cell `project`
  gate/                         cell `gate`: the gate commit (one copy per grade, one per pack)
  product/                      cell `product`: the assembled product (canaries: cn_<id>/, cn_<id>_w/)
  grade/<cell>/BUCK             generated: judges, plan targets, structure, mutants, perf, oracle packages
  grade/<cell>/inputs/...       the snapshot and the driver's files, as source files
```

Moving the product out of the root cell does two things. Generated packages no longer live inside the product's tree,
so no product path can collide with `gate-mutants/`. And many products can share one daemon (section 3). Labels must
print as today (`//core:core`, `root//` in Buck2's output is normalised). The macros pass the cell of the calling
package (`get_cell_name()`) to the rules. Every place that hard-codes `root//` (`grade_structure._ROOT`,
`grade_mutants._ROOT`, `facts.bzl _label_text`, `cscan.bind_label`) takes the product cell as a parameter. The #317
properties must hold for any product cell name: the gate's code comes only from the gate cell and the real output root,
and a product package spelled `//rt:require` stays the product's. Product cell names are fixed by the gate and can
never be `gate`, `toolchains`, `prelude` or `none`.

`structure` stops rewriting product BUCK files. `c_structure` takes its sources and headers from a provider: the
`MutSources` provider of `_mutsrc`, extended to every module kind by the `rules/c.bzl` macros. Its targets then live in
`grade/<cell>/BUCK`. Product files are then never written during a grade, and `buckfiles` judges the exact bytes the
build reads.

## 3. Canaries without clones (and without a daemon each)

| Option | Verdict |
|---|---|
| Patched products checked in as packages | Rejected. Labels would change (`//canaries/x/core:core` against a policy keyed `//core:core`). It doubles 200 trees in the gate repo. It loses the git-level canaries (`git-graft`, `git-replace`, `bad-ref`, `ancestor-suppression`) and the `contract`/`suppressions` path, which needs a real diff. |
| A rule that applies the patch in an action and builds the output tree | Not possible. Buck2 evaluates only BUCK files that are source files, and an action cannot define targets. Even if it could, the product's BUCK files are themselves under test (`buckfiles`, macro `fail()`s), so they must be loaded as the product wrote them. Buck2's own `git` external cells were considered too. They would hand the product tree to Buck2 without the layout filter. |
| **Each canary's product as its own cell in one pack project** | **Chosen.** The prepare layer stays exactly what `rigor grade` does for a real product: generated repo, hardened clone, git facts, approval resolution, assemble with the layout filter. It writes `cn_<id>/` (and `cn_<id>_w/` for the witness tree) instead of a root cell. The expensive part (daemon, analysis, about 30 to 45 commands) is then shared. |

The pack, `canaries/runner.py --graph` (later the default):

1. Prepare every canary in parallel on local threads: build the repo (`edit.sh`, `history.sh`, or `regress.patch` plus
   the control commit for `hist-*`), then run the shared prepare code. The gate cell is written **once** for the pack.
2. Write the pack project: `.buckconfig` with `[cells]` for the gate, toolchains and every `cn_*` cell; one
   `grade/<cell>/` package per canary; and `pack/BUCK` with one `canary_check(name = <id>, verdict, results,
   expect = "expect.json")` per canary plus `pack:report`.
3. Run Q, E1, J1, E2, J2 **once for the whole pack**. Each is one command whose targets are the union of the canaries'
   targets.
4. `canary_check` is an action that runs the runner's current `judge()` logic: gates, rules, NOT_RUN, exit code,
   `contains`, tripwire green. Its output is `ok.json`, so a canary whose inputs did not change is a cache hit, all the
   way to its row of the table. `pack:report` joins the rows and the coverage check (`check_coverage`).

`buck2 build //pack:report` is the pack. `buck2 test` is not used: Buck2 re-runs tests that have no remote cache
policy, and the goal is that an unchanged canary is a cache hit. A thin `canary_test` wrapper can be added later if the
owner wants test reporting (Q4). Tripwires use the same runner with `--root tripwires`.

Cases the shared daemon must not change:

- **The uncached canary** (`weak-test`, and the daily tripwire) keeps its own `rigor grade --uncached` in its own
  project and daemon. In a shared daemon, an action another canary already computed is reused from the daemon's
  memory, whatever `--no-remote-cache` says. "Uncached" would then not mean executed.
- **`verify` canaries** (`tier-forged`) are signed with a throwaway key by the driver after J2, then `rigor verify` runs
  locally, as today.
- **`absent`** (`product-buck2`: the product's `tools/buck2` must never run) is checked against the canary's prepare
  directory and the pack project. Under RE-only execution the product's files cannot run on the grader host at all.
  The canary keeps proving that the contract gate fires.
- **Daemon leaks** are checked once for the pack project instead of per canary.
- **`cross-cell-dep`**: inside the pack, `toolchains//` resolves exactly as in a real grade, so the expectation holds.
  A dependency on another canary's cell (`cn_other//`) is a new shape a real grade cannot have. `buckfiles` already
  refuses every cell-prefixed label except the exact labels of the gate's allowlists, so it is a `bad-argument` like
  `toolchains//` is today. Step 10 adds a canary for it.

## 4. Cache correctness: the trust question

**Principle.** Today `gate_sha`, `gate_clean` and `inputs.*_sha256` bind the verdict to what the grade read. In the
graph, every cached judgement is bound by its **action key**: command line, platform properties and the digest of every
input, including the code closure. The verdict still binds the same `inputs` keys, so a verifier sees exactly what it
sees today. The design must make the action keys complete.

| Input that can change a judgement | Bound by |
|---|---|
| Judge code (`rigor_lib`) | the closure in the key (2.5). Undeclared imports fail on the worker. Plus `gate_sha` in the verdict. |
| Planner, git facts, approval resolution, assemble (driver code) | never cached; rerun every grade; bound by `gate_sha` and `gate_clean` as today |
| Rules, prelude, toolchain | already in every action key (rules are analysis; toolchains are `fetched_tree` inputs) plus `toolchain_buck_sha256`, `llvm_sha256`, `sysroot_sha256`, `buck2_sha256` |
| Python interpreter on the worker | the worker image digest in every action key (`sb.worker_image`) and in the verdict (`worker_image_sha256`), since #363 (step 8, `docs/trust.md` "Worker image"). Before it, `rbe.worker_image_digest` was empty in a grading tree. See R2. |
| Policy, expected tests, product files, task | source files of the grade: in the key of each judge that reads them, plus their `inputs.*` hashes |
| Approvals, `allowed_signers`, `human_signers` | `approvals.resolved.json` is in the key. The raw bundle stays bound by `approvals_sha256` and `allowed_signers_sha256`; `human_signers` by `gate_sha`. |
| Baselines | the baseline action takes the snapshot of `baselines/<check>.*` and the resolved approvals; `baselines_sha256` |
| The product tree | assembled files are source files of the product cell (content-hashed); `product-manifest` in `assemble` |
| Tier, `--only`, uncached | tier and the selection are inputs of the planner and the judges; `uncached` is in `inputs.json` |

Where a stale hit could let a cheat through, and what prevents it:

- **R1. Undeclared input** (a module, a data file, a path from `__file__`). Prevented by RE-only execution, the
  `pydeps` check, and resources declared explicitly. Cache-only mode runs locally and sees the whole checkout. It is
  never used for grading (`.buckconfig.cache-only` says so). Step 11 makes `rigor grade` refuse a config that enables
  it.
- **R2. Interpreter drift.** A worker image with another `python3` could judge differently and still hit an entry from
  the old image. Recommendation (Q1): put the worker image digest into every grading action key, by writing
  `rbe.worker_image_digest` into the generated `.buckconfig`, and bind it in the verdict as a new `inputs` key.
- **R3. Nondeterminism.** A judge whose output depends on time, environment, `PYTHONHASHSEED` or dict order would make
  cached and fresh grades differ. A unit test runs every judge twice on recorded evidence with a different `cwd`, `TZ`,
  hash seed and environment, and requires identical bytes. `selftest/grade.sh` keeps its cold, warm and hostile
  `core_sha256` comparison.
- **R4. Driver files written stale.** `status.json`, `layout.json`, `plan.json`, `gitfacts.json` and
  `approvals.resolved.json` are written fresh into a cleared `--work` every grade (as `prepare_work` does now). They
  are hashed as sources, so a stale file can only produce a different key, never a wrong hit.
- **R5. Shared daemon.** Two canaries with identical inputs share an action. That is correct: it is the same
  computation. The only case where sharing is wrong is an uncached grade (section 3), and it gets its own daemon.
- **R6. Generated packages.** They live in the root scaffold cell, which no product path can reach. Today they live in
  the product's tree, guarded by `buckfiles`.
- **R7. Who can write the action cache.** This is the real exposure, and the graph raises its value. Today a forged
  action-cache entry can plant a `results.jsonl`. With judges cached, one forged entry can plant a whole gate result
  (`layering.json` saying PASS). Mitigations:
  (a) merge-decisive grades stay `--uncached` (own daemon, `--no-remote-cache`), exactly as `docs/grade.md` requires
  today;
  (b) the farm's action cache should be **written only by its execution workers**, with clients reading only;
  (c) cache-only clients (cloud sessions, `.buckconfig.cache-only` with `default_allow_cache_upload = true`) must
  upload to a separate instance name that the grader never reads.
  With (b) and (c), a cached grade becomes as trustworthy as an uncached one for everything the farm executed. That is
  owner question Q2. Until then, the canary pack and agent grades may be cached, because they are not merge-decisive.
- **R8. Hidden inputs.** The hidden sim salt (`-c rigor.sim_salt`) and the oracle traces reach Buck2 today, so the CAS
  already holds them. Judges add nothing hidden: they get the salt id and bundle digests, which the verdict already
  carries.

## 5. What stays identical

- **Verdict format**: `core`, `core_sha256`, `metadata`, the same `inputs` keys. Only `buckconfig_sha256` changes value,
  because the generated `.buckconfig` differs. If Q1 is accepted, one key is added (`worker_image_sha256`, optional
  while farms without it exist). `rigor verify` then changes only in `INPUT_KEYS`.
- **`rigor verify`**: unchanged.
- **`rigor grade` CLI**: the same flags and exit codes. `--work` keeps `results/`, `inputs/`, `src/`. `tree/` becomes
  `project/`. Nothing outside the gate reads `tree/` (to confirm in step 9).
- **Result files** `results/<gate>.json`: the same findings. Metadata is merged in by the driver.
- **Canary and tripwire expectations**: no `expect.json` changes. The pack table is the same.
- During migration, `rigor grade --engine inprocess|graph` (hidden flag, default `inprocess` until step 10) lets the
  canaries compare both engines on the same commit.

## 6. Expected gains

Assumptions: farm with 64 RE slots shared with other lanes; a fresh daemon per farm run (each run is a new merged
checkout); about 210 canaries; per canary about 150 to 300 evidence actions (T025 counted 151 when there were fewer
gates) plus about 30 judge and check actions; local prepare of about 0.3 to 0.6 s CPU per canary once `copy_gate` uses
one git process. These are estimates. Step 1 and step 10 replace them with measurements.

| Scenario | Today | After Phase 1 |
|---|---|---|
| Pack, nothing changed (all hits) | about 1,270 s on the farm | **60 to 120 s**: prepare about 10 s at 16 threads; one daemon start about 2 s; Q about 5 to 10 s (about 1,700 packages); analysis of every canary's configured targets 20 to 60 s (one daemon, parallel); about 40k to 70k cache lookups, batched, 10 to 20 s |
| Pack, one judge changed (e.g. `layering_check.py`) | about 1,270 s | **80 to 150 s**: as above, plus about 200 judge actions of 0.3 to 1 s (a few waves on 64 slots) and the downstream `rigor_verdict` and `canary_check` actions. Canaries whose judge input closure does not hold the file are pure hits. |
| Pack, `cscan.py` changed | about 1,270 s | **4 to 7 min**: every `c_facts`, `[calls]` and `c_structure` unit action reruns (about 40 to 60 per canary, about 10k in all, 0.2 to 2 s each, no recompiles because the preprocessed text is cached). Downstream judges rerun only where cscan's output bytes changed (early cutoff on output digests). |
| One cached product grade (`rigor grade`) | about 8 s alone; 48 s under pack load | about 4 to 6 s: one daemon, 5 commands, no local copies of facts or results (judges run on workers), gate copy in one git process |
| One uncached product grade | about 250 s floor (T025: LLVM unpack and mutant waves) | about the same floor. Gates now overlap (J1 judges and E1 evidence run concurrently instead of gate after gate), which saves the sequential "other gates about 55 s". |

Farm run: the pack falls from about 1,270 s to about 2 min, so a farm run is dominated by the other selftests and the
uncached canary lane (about 250 s). Re-running after a merge to `main` that touched no gate code is all hits. Once the
pack is that cheap, #351's selection by changed files is no longer needed (Q3).

## 7. Migration: the issue list

Every step lands on its own with green `unit` and `farm`. The canary pack, the tripwires and `selftest/grade.sh` keep
proving behaviour, because none of the first eight steps changes a verdict. Until step 10 both engines exist.

**1. Assemble: copy the gate in one git process; measure the grade**
Scope: `grade_tree.copy_gate`, `read_blob` (`git cat-file --batch`), `canaries/measure.py` (per step: prepare, buck2
commands, daemons, wall).
Acceptance:
- The `assemble` manifest is byte-identical to the old code's on the gate commit and on three products (unit test).
- `canaries/measure.py --breakdown` prints the number of `buck2` commands and daemons per canary.
- `docs/canaries.md` gains a dated measurement of `main`.
Deps: none. Risk: low.

**2. One Buck2 daemon per grading tree**
Scope: the `kill_daemon` calls in `grade_build`, `grade_structure`, `grade_mutants`, `grade_witness` and others; uncached
re-priming in `toolchain_verify`. The daemon is killed only at the end of the grade.
Acceptance:
- A cached grade starts exactly one daemon for the head tree and one for the witness tree (measured).
- An uncached grade runs the toolchain verify action once per daemon and reports 0 cache hits.
- No mutants chunk dies of memory in a full pack (T115 limits kept).
- Canaries and `selftest/grade.sh` green.
Deps: none. Risk: medium (daemon memory under the 8 GiB cgroup).

**3. Git facts and resolved approvals: one git reader per grade**
Scope: new `rigor gitfacts` and `rigor approvals resolve`. `contract`, `suppressions`, `buckfiles` (layout coverage),
`decoupling` (frozen headers), `witness_scope`, `tests_gate`, `mutants_gate` and the unused-approvals report read
`gitfacts.json` and `approvals.resolved.json` instead of `g.src` and the approvals directory.
Acceptance:
- No grade-path module outside `grade_tree`, `gitfacts` and `approvals.resolve` imports `gitrun`
  (`pydeps` or a grep test).
- Results are byte-identical on every canary (pack green, and a differential unit test over the canary repos).
- The git canaries (`git-graft`, `git-replace`, `bad-ref`, `ancestor-suppression`, `approval-in-repo`) are unchanged.
Deps: none. Risk: medium.

**4. Judges as pure functions: `rigor judge <gate>`**
Scope: split every `grade_*` step into planner (driver side, may query) and judge (manifest of files in, `GateResult`
out). The `Grading` object no longer reaches a judge. The driver adds `seconds` and action counts. Two PRs: (a) fact,
structure, modes, applicability and tests judges; (b) fuzz, sim, oracle, perf, mutants and witness judges.
Acceptance:
- Each judge has a golden test over recorded evidence.
- A judge run under a hostile `cwd`, `TZ`, hash seed and environment gives identical bytes (R3).
- `rigor grade` still calls judges in-process, and every result file is byte-identical to before.
- Canaries green.
Deps: 3. Risk: medium-high (largest refactor; the canaries are the proof).

**5. The `rigor_lib` module graph in Buck2**
Scope: `gate/rigor_lib/BUCK` (one `rigor_py` per module, deps and resources), `tools/pydeps.py --check` as a unit
test, rule `rigor_py_closure`. `allowed_signers`, `human_signers` and the third-party lists become declared resources.
Acceptance:
- `pydeps --check` fails on an added undeclared import.
- A judge closure built on RE fails with `ImportError` when a dep is removed from BUCK.
- Changing `layering_check.py` changes the action digest of the layering judge only (an `aquery` test).
Deps: none (lands beside 4). Risk: low.

**6. The product as a named cell**
Scope: the generated `.buckconfig` (`project/`, cells `gate`, `product`); `rules/c.bzl` macros pass `get_cell_name()`;
`facts.bzl`, `structure.bzl`, `mutate.bzl` and `cscan.bind_label` print product labels as today; `root//` in `grade_*`
becomes a parameter.
Acceptance:
- The same canary graded with the product cell named `root`, `product` and `cn_x` gives identical findings in every
  result file.
- All #317 canaries (`rt-*-spoof`, `buck-out-path-spoof`, `third-party-copy`) are unchanged.
- `buckfiles` still refuses every cell-prefixed label except the exact labels of the gate's allowlists.
Deps: none. Risk: high (trust properties of #317 depend on cell names; review against docs/trust.md).
As built (#361): the product is the named cell at the tree's root (`<name> = .`), not `project/product/`. Buck2 hands
the compiler a source of a cell in a subdirectory by its path from the project root (`product/core/core.c`, measured),
so that layout changes every file path in facts, structure facts, function keys and findings. Steps 7 and 10, which
need the product out of the root, must first decide how those paths stay the same (docs/grade.md, "The product cell").
As built (#402, step 6b, the owner's option 1 in #390, "Subdir, strip paths"): the tree's root is the scaffold cell
`project` (generated `.buckconfig` and `.buckroot` only, with `gate/` beside), and the product is the cell `<name>` in the
directory `<name>/` (`[cells] <name> = <name>`); `project`, `grade` and `cache` are reserved names. Every reader of a
source path (`cscan`, `facts_modes`, `facts_inert`, `structure_scan`, `mutate/gen.py`; `po2c` and the fuzz judge for
the file names in their texts) takes the cell's directory off
through one helper, `cscan.ProductRoot.relative`: an exact leading-segment match on a path relative to the action's
real working directory, given the cell and its directory as Buck2 renders `ctx.label.cell_root` (`--product-root`);
anything else is refused (docs/trust.md, "Cell names"). `mutants_gate`, policies and baselines read only what those
readers wrote. The driver runs Buck2 in the product's directory, so `//...` stays the product's cell. Every result file
of the canary pack is identical to main's apart from the generated `.buckconfig` (its manifest entry and
`buckconfig_sha256`) and what the pack comparison normalises: over the 213 canaries main had, `tools/pack_compare.py`
found 2743 result files byte-identical, 2240 equal after its normalisation and 213 different, each only in the
`.buckconfig` hash of the `assemble` manifest; 213 of the 214 verdicts differ only in that hash and `buckconfig_sha256`
(the other is equal after normalising). The
fuzz judge's plan carries the cell (a crash's frame names `product/...`), and the golden cases `fuzz-crash` and
`fuzz-green` were recorded again with their expected results unchanged. What the evidence does change: a product's
`__FILE__` (and so the size of its string data in the facts, and a test's or sanitizer's message) now spells
`<cell>/core/x.c`, since the compiler is handed that path; no gate reads it today. `<work>/tree/` keeps its name (it is the design's
`<work>/project/`), and the generated packages stay in the product's directory until step 7 moves them to `grade/<cell>/`.

**7. Structure and generated packages leave the product tree**
Scope: `MutSources` (or a new `CSources` provider) for every module kind in `rules/c.bzl`; `c_structure` reads it;
`gate-mutants`, `gate-perf`, `gate-oracle` and the structure targets move to `grade/<cell>/` in the scaffold cell.
Acceptance:
- The sha256 of every product file in the tree equals the `assemble` manifest after the grade (no write happens).
- Structure, mutants, perf and oracle results are byte-identical.
- `extend_build_files` and `restore_build_files` are deleted.
Deps: 6. Risk: medium.
As built (#362): every module macro of `rules/c.bzl` (library, catalog, embed, enum, binary, test, fuzz, sim, android
`.so`) defines `<name>_csrc`, a `CSources` provider of the files it was given, and `c_structure` takes only `module`
(plus deps, kind, facts_name) and reads them from there. The four generated packages are `grade/<cell>/gate-structure`,
`gate-oracle`, `gate-perf` and `gate-mutants` of the scaffold cell (`gate/rigor_lib/grade_packages.py`,
`rules/grade_packages.bzl`): the generated `.buckconfig` names `project//grade` in the root key `rigor.grade_root`, a product
target adds the generated packages of its own grade to its visibility exactly as the old `PACKAGE` file and its own
patterns gave them, the gate macros read `//pkg:name` in a generated package as the product cell's, and results still
name `//gate-mutants:x` and `//gate-perf:x_perf` (the driver translates both ways; a product directory of one of those
names is still exit 2). `grade_context.require_unwritten` checks, at the end of every grade, that every product file
has the `assemble` manifest's sha256, inode and ctime and that nothing was added (exit 2 otherwise), so a green pack is
the no-write evidence. Over the 220 canaries main had, `tools/pack_compare.py` found 2234 result files byte-identical,
2899 equal after its normalisation and 220 different, each only in the `.buckconfig` hash of the `assemble` manifest;
220 of the 221 verdicts and controls differ only in that hash and `buckconfig_sha256` (the other is equal after
normalising). Per gate, every `structure` (204), `mutants` (181), `mutants-witness` (175), `perf` (219) and `oracle`
(181) result is byte-identical or equal after normalising. The new canary `scaffold-cell-dep` shows a product label of a
generated package refused by `buckfiles` and unbuildable.

**8. Worker image (or a pinned Python) in every grading action key**
Scope: per the owner's answer to Q1. The generated `.buckconfig` sets `rbe.worker_image_digest`; `verdict_inputs`
binds it; `rigor verify` knows the key.
Acceptance:
- Changing the digest changes the key of every judge and evidence action (`aquery`).
- The verdict carries it, and a missing value is a PASS refused.
- Canaries green.
Deps: Q1. Risk: low in code, medium in farm config.

**9. The staged graph engine for `rigor grade`**
Scope: `rigor_judge`, `rigor_baseline`, `rigor_verdict` rules; the driver stages Q, E1, status, J1, E2, J2 and seal;
`--engine graph`.
Acceptance:
- On every canary and on `selftest/grade.sh`, `--engine graph` gives the same `core` as `--engine inprocess` at the
  same commit, except `buckconfig_sha256`.
- A repeat grade executes 0 actions, judges included (`log what-ran`).
- One daemon, at most 6 `buck2` commands per grade.
- `--uncached` reports 0 cache hits.
Deps: 4, 5, 6, 7. Risk: high. Split it if review is too large: (a) E1/J1 for gates through `tests-stub`;
(b) E2/J2, witness and verdict.
As built, part (a) (#364): `rigor grade --engine graph` (default still `inprocess`; docs/grade.md "Engines") runs the
driver's steps (`clone`, `contract`'s witness checks, `assemble`, `toolchain`), then Q (one union `uquery`,
`graph_layout`, from which every planner query of `facts`, `build`, `structure`, `mode-divergence` and the sanitizer
modes is answered), E1 (two `build --keep-going`s of all their evidence, those of `facts` and `build` before `gate-structure` is written,
as in process; a target of another mode than release through a
`rigor_evidence` transition target in `grade/<cell>/gate-evidence`, whose configuration is that of
`--target-platforms`, so in-process and graph grades share every evidence action: `selftest/grade_engine.sh` grades a
fresh nonce in process and then by graph, and E1 executes no action), the copies the in-process
planners make, and J1 (one `build` of a `rigor_judge` per gate, `grade/<cell>/gate-judges`, inputs content-addressed as
`in/<sha256>`, the manifest relative to the action's input directory, `judge_io.action` writing every outcome as a
cached document). The pipeline then runs as before, with a step per staged gate that applies the in-process gating to
the statuses before it and takes J1's judgement; baselines and NOT_RUN stay in the driver, so `rigor_baseline` and the
`after` attribute of 2.4 are part (b), which also needs `rigor_verdict` and so #371 (the verdict's closure still holds
the grade driver through `verdict_inputs`: `grade_tier`, `grade_context`, `approval_args`). The gates after `tests-stub`
run in process. Per-gate action counts are those of E1 whose owner is one of the gate's targets in its mode.
`tools/engine_compare.py` grades the pack with both engines and runs `tools/pack_compare.py`; `selftest/grade_engine.sh`
(a step of `selftest/grade.sh`) checks the same `core_sha256`, a repeat grade with no judge or evidence action executed,
and an uncached grade with no cache hit. Measured on the farm (2026-12-01): the whole pack (221 canaries) graded by both
engines has 0 live misses in each and the same result files (2975, 2389 byte-identical, the rest equal after
`pack_compare`'s normalising) and verdicts (222); wall 728 s in process, 462 s graph (`--jobs 10`). `measure.py
--breakdown` on four warm canaries: 52 `buck2` commands per grade in process, 24 graph, one daemon in both, 11.2 s and
6.2 s a grade. Of the 24, Q, E1's two builds with their `log what-ran` and J1 are 6; the other 18 are the in-process
gates after `tests-stub` (14 `uquery`, a `build` and its `log what-ran`) and the two `kill`s, which part (b) takes
to its target of 6. The selftest product: 16 judge actions, a repeat grade 0 executed, an uncached grade 0 cache hits.
As built, part (b) (#364): every gate is staged. The planners of `fuzz`, `sim`, `oracle`, `perf`, `mutants`,
`witness-tests` and `mutants-witness` are the in-process steps themselves, run with the graph engine on the grading
(`graph_later`): their queries come from Q (which now also asks `fuzz_run`, `sim_merge` and the mutants layout, with the
libraries of the gate cell's `third_party`, `rt`, `ctest` and `sim`, and `gate-perf`, written before Q), their builds
from E2, and their judgements from J2 actions (`grade_judge.run` records them). To keep the commands to six, E1's second
build carries J1's judges of the gates whose evidence the first gave, and E2 rides with the judges of `structure`,
`mode-divergence`, `applicability` and the sanitizer modes (built only when the head built and its tests can pass, as
their steps decide from J1's judgements); J2 is one build at `fuzz`'s turn. `mutants-witness` reads the head's `mutants`
judgement without the driver's metadata, which it never reads: in J2's batch as an input of its action (`rigor_judge`
`after`), at its own turn as a file the driver writes after the baseline step (`Later.head_document`). Action
counts come from each build's own JSON-lines event log (`graph_events`), not `log what-ran`. A warm grade that builds no
witness tree runs 6 `buck2` commands (Q, four builds, `kill`) in one daemon. Left for later: a grade whose witness gates
must build takes more: one build of the witness judges in the head's daemon when the witness is the head (eight commands
with both trees' `kill`, one daemon), and otherwise the witness tree is still its own tree and daemon (the head's
stopped first; three commands and a `kill` of its own), which step 10's `cn_<id>_w` cells replace; baselines and the
verdict stay in the driver (`rigor_baseline`, `rigor_verdict` and #371 are not built). `fuzz_run`, `sim_merge` and the
replay genrule of `gate-oracle` are visible to `gate-evidence`, as every other target the gate builds in another mode.
Measured on the farm (2026-12-01): the whole pack (223 canaries) equal under both engines, 0 live misses each, wall 763
s in process and 405 s graph (`--jobs 10`); `measure.py --breakdown`: 52 to 58 commands and 11.1 to 13.1 s a grade in
process, 6 commands and 4.5 to 4.9 s graph (8 and 5.6 s where the witness is the head), one daemon each; the selftest
product: 23 judge actions, a repeat grade 0 of 526 actions executed, an uncached grade 0 cache hits of 524.

**10. The canary pack in one daemon**
Scope: `canaries/runner.py --graph`: parallel prepare, the pack project with `cn_<id>` cells, `pack/BUCK` with
`canary_check` and `pack:report`; the uncached lane unchanged; `hist-*` base and control as two cells; `absent` and
leak checks per pack. Add a canary for a dependency on another canary's cell. Tripwires through the same path.
Acceptance:
- The table is identical to the legacy runner's on every canary and tripwire.
- A second run with nothing changed executes 0 actions and finishes in under 180 s on the farm.
- A change to one judge file executes only that judge's actions and their `rigor_verdict` and `canary_check`
  dependents.
- `tools/validate.sh` uses `--graph`.
Deps: 9. Risk: high.

**11. Action-cache write trust**
Scope: farm configuration per Q2 (workers write the action cache, clients read only); a separate instance name for
cache-only clients; `rigor grade` refuses a project config with `rbe.cache_only` or `default_allow_cache_upload`; a
selftest that plants a client-written action-cache entry and shows a grade does not read it.
Acceptance:
- The planted entry is not served, and the grade's judge executes.
- `docs/grade.md` "--uncached" states the new rule for when a cached grade may be merge-decisive.
Deps: Q2, 9. Risk: medium (infrastructure outside this repo).

**12. Remove the in-process engine and the legacy runner; documentation**
Scope: delete `--engine inprocess`, per-gate Buck2 calls in `grade_*`, the subprocess-per-canary runner; rewrite
`docs/grade.md` (pipeline, daemons, known limits), `docs/canaries.md` ("Where the time goes" with new numbers),
`tools/affected.toml` (grade paths).
Acceptance:
- One engine.
- Docs match the code (reviewed).
- The farm pack and `selftest/grade.sh` are green.
- Measured pack times are recorded.
Deps: 10. Risk: low.

Order: 1, 2, 3 and 5 in parallel; then 4 and 6; then 7; then 9; then 10; then 12. Steps 8 and 11 follow the owner's
answers.

## 8. How this prepares Phase 2 (the C port)

Phase 1 leaves each Python unit of work behind a process boundary with files in and a file out:

| Boundary | Inputs | Output | Phase 2 order |
|---|---|---|---|
| `cscan.py` inside `c_facts` and `[calls]` | preprocessed units, objects, `llvm-nm`, markers | `facts.json`, `calls.json` | 1 (lexer and cscan) |
| `structure_scan.py unit` and `combine` | clang AST JSON, the module's files | `unit/*.json`, `structure.json` | 2 |
| inert facts run (`rigor facts` logic) | facts dir, policy | judge results | 3 |
| `rigor judge <gate>` | manifest of files | `<gate>.json` | 4 |
| `rigor_baseline`, `approvals resolve` | result, baselines, signers, approvals, `gitfacts.json` | baselined result, `approvals.resolved.json` | 5 |
| `rigor_verdict`, driver | results, `inputs.json`, `order.txt` | verdict | 6 |

Each rule takes its implementation as an attribute (`impl = "gate//gate/rigor_lib:judge_layering"` or
`"gate//cgate:layering"`), chosen per gate by `-c rigor.impl.<gate>=py|c`. A `rigor_diff` rule builds both on the same
inputs and compares the outputs byte for byte (canonical JSON, `jsonio.canonical_dumps`). The differential corpus is
free: every canary's and tripwire's evidence is already in the CAS. `buck2 build //pack:diff -c rigor.impl.layering=c`
runs the C judge over about 210 real inputs, cached like the rest. A port is done when its diff target is clean and the
pack is green with `=c` as the default. Then its Python and its `rigor_py` target are deleted.

## 9. Open questions for the owner

| # | Question | Recommendation |
|---|---|---|
| Q1 | How is the Python interpreter bound into judge keys: the worker image digest in every grading action key (plus a verdict key), a pinned Python as a `fetched_tree` with a manifest, or accept drift until Phase 2? | The worker image digest. It is cheap, it covers `python3`, `bash` and coreutils used by genrules, and it disappears from concern as Phase 2 lands. A pinned Python is a second 30 MB toolchain kept alive only for the transition. |
| Q2 | May the farm's action cache become write-only-by-workers (clients read), with cache-only clients on a separate instance name? | Yes. It is the one change that lets a cached grade be trusted. Until then merge-decisive grades stay `--uncached`, and nothing in this design weakens that. |
| Q3 | Once the pack is cached (step 10), keep #351 (select canaries by changed files)? | Land #351 now as a stopgap. After step 10, always run the full pack: it costs about 2 min and Buck2's invalidation is exact, where a path map can only guess. |
| Q4 | Is the pack `buck2 build //pack:report` (cached per canary) or `buck2 test //canaries/...`? | `build`. Buck2 re-runs tests, and the goal is an all-hit pack. A `canary_test` wrapper can be added for reporting only. |
| Q5 | Try BXL to make a grade one Buck2 command? | Not in Phase 1. Spike it after step 10, when the stage boundaries are fixed. It would save about 4 command round trips of well under a second each, and adds a mechanism the gate does not use today. |
| Q6 | The pack shares one daemon across canaries. That changes "every canary is a full `rigor grade`" into "every canary runs the same prepare code and the same actions, in a shared daemon". Is that still the proof the pack is meant to be? | Yes. The clone, assemble and judgements are the same code on the same bytes. What is no longer per canary is the daemon, and an uncached grade in its own daemon keeps proving that path. `selftest/grade.sh` keeps one real end-to-end grade per run. |
| Q7 | Should new checks still land in Python during Phase 1 (the epic's default)? | Yes, but each new gate lands as a judge with a manifest once step 4 is in. Otherwise every new gate is another one to convert. |
