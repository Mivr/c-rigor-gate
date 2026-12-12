# What a result is worth

No human approves a grade. What decides is a program over files that the gate owns, and a verdict names every input it used ([grade.md](grade.md), "The verdict and the inputs it binds"). This page says what each part trusts, and what it does not give.

## Approvals and human signatures
An approval loosens a check for one named thing (a survivor, a removed test, a suppression). It counts only when all of these hold:
- it is a strict document, named by its own sha256, signed by a key of `gate/allowed_signers` for that kind;
- a human countersigned it: `<sha256>.json.human.sig`, in a namespace of its own, by a key of `gate/human_signers`, a file apart from `allowed_signers`;
- its `repo_sha` is an ancestor of the graded head.

Every kind that exists today loosens, so every one needs both. An agent's key alone can only tighten. The formats, the commands and the steps of the owner: [gate.md](gate.md), "Human signatures".

## Resolved approvals and git facts
`clone` verifies the approvals once and reads git once, and writes what it found, unsigned and read-only, to `<work>/approvals.resolved.json` and `<work>/gitfacts/`. The later gates of the same grade read these files and verify no signature again. A verification error is kept in the file, and every gate that reads
approvals raises it, so the grade always stops on it.

So `--work` must be writable by the grader alone. Whoever can write there can change results anyway.

## Judge results from the action cache
A judge is an action ([judges.md](judges.md)), so a cached grade takes whole gate results from the action cache. Such a result is only as good as its key, which holds:
- **the judge's code:** the program `rigor`, by its bytes. It is built from the gate's commit by the pinned toolchain.
- **every byte it reads:** the files of its manifest, the manifest itself, and the names under which an archive holds files. The action runs on a worker that has nothing else, and no path of the grading is in it.
- **an earlier judgement** that it needs: `mutants-witness` reads the head's `mutants` result, which is an output of that action or a file that the driver writes from it.
- **the worker's image** (below), where its `/bin/sh` and the C library come from.

A judge reads no clock, no environment and no randomness, and starts no process. The driver keeps what is not a judgement, and `gate_sha` binds it: whether a gate runs, the baselines, and its own metadata. A judgement of a gate that then does not run is thrown away.

**What this trusts:** whoever can write the action cache can plant a judgement. So it rests on a rule of the farm: only its workers write the action cache that a grader reads. Until that holds, a grade that decides a merge is `--uncached`: every action runs on a worker, the judges too, and nothing comes from the cache but toolchain trees
that are compared byte by byte. `selftest/grade.sh` checks both: a repeat grade takes all its judgements from the cache, and an uncached one takes none. Cached grades are for the canary pack and for the agents' own runs.

## The programs of the gate
`gate/rigor` and the tools that the rules call are compiled from the commit of the gate checkout, in a clone that no untracked file can enter, and an earlier build is used only while nothing can tell it from a new one ([grade.md](grade.md), "The programs"). With `--uncached` they are compiled again, without the cache, after the toolchain was compared with its manifests.

The wrapper and the driver read the gate's own files from its checkout, and git does not hash them again. Whoever can write there can also change the wrapper. So a grade that counts uses a gate that was cloned freshly, over a connection or with `git clone --no-local`, because then git hashes every object, and runs as a user that no product's code runs as.

## Cell names
Which Buck2 cell a file or a label is in decides whether the gate trusts it as its own. The product's cell has a name that the gate chooses: the one the product's own `.buckconfig` gives its root cell, `product` when it gives none ([grade.md](grade.md), "The product cell"). These hold for any name.

- **The gate names the cell.** It takes the product's own name for its root cell (#418), so that a path the build spells with the cell's name is the same in the grade as in the product's own build, and refuses a name that is one of the other cells and aliases of the generated `.buckconfig`, so a product target can never be in the gate's, the toolchain's or the prelude's cell. The gate reads that one entry with its own reader and never hands the file to Buck2. No `.buckconfig*` of the product enters the tree, nor any file under such a directory, since Buck2 reads every file of a cell's `.buckconfig.d/`.
- **A file is the gate's only by the cell of the action's real output root.** The scanners call a file the gate's when it is under `buck-out/<v>/{gen,art}/<cell>/` with another cell than the product's. Their rule tells them the product's cell (`--product-cell`), never a default: it is the cell of the macro that made the target, and analysis fails when it is not the target's own. A relative path outside
  the output root is the product's, whatever its directories are called.
- **A label is the gate's only by its cell.** The rules print a label of the product's cell without a cell, and write `gate//...` only for a target in the cell that the gate's own `gate//rt:require` resolved to.
- **A product can name no other cell.** `buckfiles` refuses every label with a cell except the exact labels of the gate's allow-lists.
- **No result shows the name.** Only `buckconfig_sha256` changes with it. `selftest/grade.sh` grades canaries under three names and compares every result and verdict whole.
- **Nor does `__FILE__`** of a source or of a header of its own package: `rules/c.bzl` compiles with `-fmacro-prefix-map=<dir>/=`, which takes off exactly the leading directory of the cell. A header of another package is included through Buck2's header tree, which the prelude maps to the cell's name with `-ffile-prefix-map`, so its `__FILE__` is `<cell>/core/core.h`: the cell's name, as in the product's own build because the cell has the product's own name (#418, canary `own-cell-name`). The gate's macro map changes no line marker, no AST
  location and no debug information. A `-ffile-prefix-map` of the gate's own would change the debug information too, and the judge of a crash could then no longer take the directory off exactly once.
- **A source path is stripped exactly.** Buck2 hands the compiler a source by its path from the project root (`product/core/core.c`). One helper turns it into the product-relative path that every fact, finding, mutant id, policy and baseline uses. It knows the cell's directory as Buck2 renders it for the action (`--product-root`), takes off that leading segment once and by an exact match, and refuses
  anything else: a path outside the working directory, one with another first segment, and one whose rest is empty, leaves the cell or starts in `buck-out`. A refusal fails the action. A `#line` never moves the scan. The two readers of free text (the catalog's build errors and the top frame of a crash) map only a path that begins with exactly the cell's directory, and keep any other as written.
  Canaries: `cell-named-dir`, `scaffold-named-dirs`, `line-outside-cell`, `file-macro-cell`.
- **The generated packages lie outside the product's cell, and nothing of the product's is written** ([grade.md](grade.md), "The generated packages"). So `buckfiles` judges exactly the bytes that the build reads. The grade compares them at the end: every product file has the bytes, the inode and the ctime that it was given, and nothing else is there.
  - A product cannot reach a generated target, by the rule on labels and by visibility: canary `scaffold-cell-dep`.
  - It cannot shadow one: the gate refuses to write `gate-mutants`, `gate-perf` or `gate-oracle` while the product has a top-level directory of that name. A product directory `grade/` or `project/` is a package of the product's cell like any other.
  - The key that names the generated packages (`rigor.grade_root`) is read from the root cell, which holds only generated files.

## Worker image
Actions run `/bin/sh`, and compilers, test binaries and the gate's programs load a C library. All of that comes from the image that the farm's workers run, not from a pinned archive. A cached result is only as good as the promise that it came from the same image.

- **The gate pins the image:** `[rbe] worker_image_digest = sha256:<64 hex>` in its `.buckconfig`. The generated `.buckconfig` of a grading tree copies that key and nothing else of `[rbe]`, and sets `cache_only = false`. The product can set neither: no file of it is configuration, and the gate's rules read their keys from the root cell only.
- **The image is in every action key.** `toolchains//:platforms` sends it as the platform property `sb.worker_image` of every remote action, so nothing that was cached under one image is served for another. The remote test profile (`toolchains/BUCK` `remote_test_execution`, the executor of `buck2 test`) takes the same properties from `re_properties` (#408), so a test that `buck2 test` runs carries the image too (`selftest/worker_image.sh`).
- **The farm runs an action only on that image.** Its scheduler matches the property exactly against what each worker advertises. An action whose pin no worker advertises stays queued. A wrong pin therefore stops grades, visibly, and can neither produce nor reuse a result of another image.
- **The verdict binds it:** `inputs.worker_image_sha256` is required for a PASS, and `rigor verify --expect-worker-image` accepts only the image that the verifier trusts.
- `selftest/worker_image.sh` shows it with a new nonce: with the pin every action carries it, without it every digest is another one, and with a digest that no worker advertises nothing runs. `selftest/grade.sh` checks that a real grade binds the pin.

What this does not give:
- The advertisement is configuration of the farm and not a measurement. The farm must derive it from the image that it starts.
- A cache-only client (`.buckconfig.cache-only`) runs actions locally under the same key, so what it uploads claims the pinned image without having run in it. That is why only the farm's workers may write the cache that a grader reads.
- The node of `tools/buck2-auto` (docs/toolchain.md, "Where actions run") advertises the pin, and uses the image only when `BUCK2_AUTO_IMAGE` names it. So it never writes to the farm: in mode `cache` it reads the farm's cache and keeps no action result of its own.
- A running Buck2 daemon does not give its actions new keys when the pin changes. A grade always starts its own daemon in a new tree.
- A new image needs a gate commit that changes the pin. Until it is merged, grades queue on a farm that advertises only the new one.
- Buck2 and its prelude read many more configuration keys than the generated `.buckconfig` sets. They are closed because no product file can be configuration.

## Outputs of an action that runs product code
An action that runs product code keeps what it found in memory, and creates, truncates and writes the file the gate trusts only at the end, after the children it started have been reaped (#550): the perf harness waits for the measured children it forked, and `linkrun-batch` ends each test's session first. So no product process inherits the output, and the output does not exist while those children run. A product process that leaves the children's tree is not waited for: the stronger rule, that every product process of the action has ended, waits for the isolate library of #554. This holds for `ctest` (the test results), the perf harness (`perf.jsonl`, [perf.md](perf.md)) and `mutate_tool linkrun-batch` (the records of a batch, [mutate.md](mutate.md), "Batched actions"). `selftest/perf.sh` (fixture `wfd`) and the recorded case `linkrun_batch-records-at-the-end` are red when an output is written earlier.

## What is not separated
The grader, the agents and the keys can share one host. Then the separation between them shows tampering and does not prevent it. The owner's key belongs on another machine.
