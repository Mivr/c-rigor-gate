# c-rigor-gate

Gaming-resistant gates for C written by AI coding agents, built with Buck2 on remote execution.

The premise: an agent's green test run means nothing if the agent could have weakened the test, the flags,
the thresholds or the checker. This repo is the part the agent does **not** control. Products (for example
[annas-c](https://github.com/Mivr/annas-c)) are graded by assembling a fresh grading tree from the product's
source directories plus a sealed checkout of this repo at a pinned commit. Everything that decides pass/fail
lives here.

```sh
gate/rigor grade --product-repo R --base B --head H --task TASK.toml --product products/<p>/product.toml --work DIR --out verdict.json
gate/rigor verify --verdict verdict.json --allowed-signers SIGNERS --expect-head H --expect-gate G --expect-policy-sha P
```
The gate is written in C, with shell and Starlark around it. The host needs Linux, `bash`, `git`, `jq` and `ssh-keygen`; everything else is fetched by sha256.

| Piece | Purpose |
|---|---|
| `gate/` | `gate/rigor`, which builds and starts the gate's program, the order of the gates, and the keys that may sign |
| `native/` | the C programs: the grade driver (`grade/`), the judges (`src/`), the commands (`command/`), and the tools that the rules call (`scan/`, `mutate/`, `generate/`); their tests and recorded cases (`tests/`, [docs/validation.md](docs/validation.md)) |
| `rules/` | `c_library`, `c_binary`, `c_test`, `c_fuzz`, `c_sim` and the other macros: the only rules a product may use, without raw compiler flags. And the script that a grade runs, `grade.bxl`. |
| `toolchains/` | a hermetic LLVM and sysroot, fetched by sha256; the build modes `release`, `san` (ASan, UBSan, LSan), `msan`, `tsan`, `cov` and `fuzz` |
| `ctest/`, `rt/`, `sim/` | a small test framework with fail-closed, machine-readable results; the runtime a product may use; the simulation kit |
| `third_party/` | the libraries a product may use |
| `products/` | the gate-owned files of each product: policy, expected tests, baselines |
| `canaries/` | known-bad patches; each must turn the gate red for its own reason |
| `tripwires/` | impossible obligations on honest code; a green one means a blind checker |
| `selftest/` | the tests of all of this; `tools/validate.sh` runs them |

Start with [docs/grade.md](docs/grade.md) (the pipeline), [docs/gate.md](docs/gate.md) (the checks and the signed approvals), [docs/trust.md](docs/trust.md) (what a result is worth) and [docs/products.md](docs/products.md) (registering a product). How to validate a change: [docs/validation.md](docs/validation.md).
Lessons from decoupling a real C codebase, and the rules they became: [docs/lessons-decoupling.md](docs/lessons-decoupling.md), [docs/decoupling.md](docs/decoupling.md).
The problem classes the gate is meant to remove or detect: [docs/problem-classes/](docs/problem-classes/README.md).
`plan/`, `docs/design/` and `docs/problem-classes/` are records of how it came about. They name tools and files that are gone.

Background and evidence: [Mivr/ai-code-rigor](https://github.com/Mivr/ai-code-rigor) (its rigor levels L0-L5 are history here: the gate
has one verdict and no levels, #7),
[Mivr/lang-bench](https://github.com/Mivr/lang-bench) (C for agentic dev loops).

License: Elastic License 2.0 (ELv2); you may not offer the gate as a hosted or managed service. See [LICENSE](LICENSE) and [NOTICE](NOTICE). Earlier versions were released under MIT OR Apache-2.0 and keep that licence.
