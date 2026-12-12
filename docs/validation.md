# Validating a branch

```sh
tools/validate.sh [--dry-run] [--full] [--root-lanes 1|2] [--only NAME,...] BRANCH
```
It runs every selftest and prints one table: selftest, exit code, seconds, last line. Run it in a worktree at the branch, merged with `main`. It never merges, pushes or fetches. Exit 0 only if every selftest exited 0. The logs are `$TMPDIR/validate/<selftest>.log`. `--dry-run` prints the plan and runs
nothing. `--full` says what it does anyway.

Nothing is left out for a small change. A whole run is mostly cache hits, and a map from paths to selftests has to be right to be safe.

| Lane | Selftests |
|---|---|
| root, one after the other, because they share one Buck2 daemon and read `buck2 log what-ran`, which names the last command | `product_checks profiles require ctest perf toolchain android fuzz sim sanmodes structure mutate third_party` |
| one lane each, because they build in their own clones or worktrees, or not at all | `files`, `grade`, `canaries` (`--jobs 32`), `tripwires` (`--jobs 12`), `no_py_image` (`--or-skip`), `native_tests` (`--jobs 4` and the revision) |

With `--root-lanes 2`, the default, the selftests of `second_root` (`toolchain android fuzz sim sanmodes structure mutate`) leave the root lane and run, in the same
order, from a second worktree of the branch at `$TMPDIR/validate/root2`. That is another project root, so another Buck2 daemon and another
`buck2 log what-ran`. The two lists take about the same time on the farm, and together they were the whole wall time of a run (#504). In 41 farm runs the
one root lane was the run's wall to within 10 s (mean about 1,800 s, against 1,137 s for `grade`), so two are the default. `--root-lanes 1` runs
the whole root lane in one daemon, at the cost of that wall. Each lane is a job of its own, so a process group of its own. The worktree and its daemon are removed at the end, and
also when the script gets TERM or INT: it then ends the process group of every lane first (the lane, its selftest and that selftest's children, such as
a Buck2 client), and exits with 143 or 130. `selftest/validate_test` shows this with stand-in selftests (CI runs it).

`--only NAME,...` runs only those selftests, each in its lane as above. `VALIDATE_CANARY_JOBS` and `VALIDATE_TRIPWIRE_JOBS` set how many grades the canaries and the
tripwires run at once (32 and 12 by default), and `VALIDATE_SIM_PART` (1 or 2) runs that part of `selftest/sim.sh`. `.github/workflows/selftests.yml` runs
every selftest that way on GitHub-hosted runners, one job each and `sim` in two, through `tools/buck2-auto` in mode local, except four: `perf` needs a
hardware instruction counter that the runners lack, the canaries run the perf gate, the pinned slim image has none of the interpreter programs that
`no_py_image` replaces (#696), and `native_tests` is the farm's: native.yml replays the same cases on the runners, but at the pushed head, not on the merge result.
`native_tests` is a subset of `native/tools/test.sh` for now: it does not run vectors.sums, the modules check and modules_test, catalog_cases with compile_check, scopes_cases, events_cases, judge_archives,
replay_test, oracle/run, event_glue_tests, grade_faults, lane_faults, grade_choices, grade_runs, the release-only trace_test, grade_looks,
judge_looks and judge_scale, and the san build. Those are covered only at the head, by native.yml. `selftest/hosted_test` fails when a selftest of `tools/validate.sh` is neither a job of that workflow nor on its
farm-only list, and when `tools/ci-green` does not require exactly its jobs; a new selftest goes in both. The farm's `farm` status stays the required
result.

`selftest/<name>.sh` can be run alone. A script that is a step of another one:

| Script | Is a step of |
|---|---|
| `selftest/embed.sh` | `ctest` |
| `selftest/worker_image.sh` | `product_checks` |
| `selftest/mutants_cache.sh`, `selftest/mutants_lane.sh` | `grade` |

A new selftest goes into one of the two lists of `tools/validate.sh` or is called by a script that is in one. `selftest/files.sh` fails for one that nothing runs.

## `selftest/files.sh`
The one selftest without Buck2 and without the farm: it needs `bash`, `git` and `jq`, takes a few seconds, and runs on every push (`.github/workflows/files.yml`). It checks what nothing else notices:
- there is no Python file, no script with a Python interpreter and no call of Python;
- every file, script and program that a text names exists, and the links of the documents lead somewhere;
- what stands in two places is the same in both: the gate's libraries, the system libraries, the fuzz budgets, the wire constants;
- the worker image is pinned, and the rules read only known keys of the root configuration;
- the recorded inputs have their recorded sums; every tripwire is whole, every gate has a canary that expects it to fail or a reason why not, and every witness directory has its shape.

`selftest/files.txt` lists the exceptions, each with its reason. One that nothing needs any more is an error.

## The C programs: `native/tests`
The C programs have tests of their own, which need neither Buck2 nor the farm. `.github/workflows/native.yml` runs them on every push, with the runner's gcc (release) and clang (ASan, UBSan, LSan):

```sh
native/tools/cc_build.sh release out/release    # or san; the flags read from native/c.bzl, and the pinned clang major when installed
native/tools/style out/release                   # no comments, short functions, ...; native/tools/style_test for its red tests
native/tools/test.sh out/release                 # everything below
```
`cc_build.sh` reads its compile and link flags from `native/c.bzl` (`cc_build.sh flags release` and `cc_build.sh link release` print them), so the local build and the Buck2 build cannot drift apart. It reads strictly: every line of `SEALED_HEAD`, `_COMPILE_BY_MODE` and `_LINK_BY_MODE` must be one flag or one mode in the form it knows, and `_SAN` one string. A comment, a blank line or a second list joined with `+` makes it refuse to build (exit 2), rather than skip a flag the Buck2 build has. `selftest/files.sh` checks the rest: `_compile_flags` adds nothing to `SEALED_HEAD`, and there are exactly the two modes. `selftest/toolchain.sh` checks what the farm really runs: every C target of `native/` is built by the rules of `native/c.bzl` (#460), so in release and san every compile action of `native/` that `buck2 aquery` shows is a `c_compile_chunk` running `native/compile.sh` and every link a `cxx_link_program` running `native/link.sh`, all with c.bzl's one set of flags. Any other action of `native/` that runs the toolchain or has a category of C, such as the prelude's `cxx_binary` with flags of its own, is red (`selftest/native_c_actions.jq`, #561). It sees an action as C only by its category or by a program of the toolchain in its command, so a rule under `native/` that compiles through a script of its own, naming neither, is a known limit. Without `CC` it builds with the major version of the pinned toolchain's clang (`bin/clang-19` in `toolchains/BUCK`) when that is installed, since another version gives other warnings: clang 19 refuses a file without a final newline under `-Wpedantic`, and clang 22 accepts it. Without it, `cc` builds and the script says so (#559).
It still compiles against the host's headers and C library, not the farm's glibc 2.31 sysroot with `-nostdinc`, so a call that the older glibc lacks passes here and fails on the farm; that is later work in #559.

- The readers, the regular expressions, the Unicode tables and the integers against recorded vectors (`native/tests/*_test.c`, `native/tests/vectors.sums`).
- The recorded cases of the judges, the scanners, the generators and the commands, one stream per file (`native/tests/cases/`, replayed by `native/tests/replay`; [native/tests/cases/README.md](../native/tests/cases/README.md) says how to add or change one), and inputs changed at random (`native/tests/changed`).
- The golden cases of the judges, in a plain and in a hostile environment (`native/tests/oracle/run`), and the paths each judge looks at (`native/tests/oracle/trace`).
- The grade driver with a stand-in for Buck2 (`native/tests/grade_faults`, `grade_runs`, `grade_choices`, `grade_looks`, `lane_faults`) and a judge whose looks at files fail (`native/tests/judge_looks`).
- The replay itself (`native/tests/replay_test`). Its 9 checks of the sandbox of a case run only where bubblewrap can make one; elsewhere they are one skip. The CI job installs bubblewrap and runs `test.sh` with `REPLAY_SANDBOX=bwrap`, so a sandbox that cannot be made fails the job instead of skipping.
- The generator of the glue of an event module, on a module of its own (`native/generate/event_glue_tests/run`, [events.md](events.md)).
- Every judge on hostile inputs under a limit of processor time (`native/tests/judge_scale`, inputs made by `native/tests/scale/make`, #426): for each
  input file of each gate a line of 1,000,000 characters, 100,000 entries and 100,000 levels of nesting, and the inputs of #426 (typedef names with
  several spellings each, 20,000 colliding names, 80,000 nested `_Atomic(`, lines of 1,000,000 characters that start many matches, 50,000 approved
  suppressions, 25,000 tests with 25,000 deps on them). Each judgement must end within 5 seconds of the processor with exit 0, 1 or 2.

What was right comes from the gate at `64b6e93`, recorded once; a new or changed case is written by a person. The replay and the random changes are perl, like `prove`, and `selftest/files.txt` names them. The same job runs the red tests of the canary pack (`selftest/canary/test`), of `selftest/tool.sh` (`selftest/tool_test`) and of `gate/rigor` (`selftest/rigor_test`). `native/tests/BUCK` has the vector tests, the recorded cases and the checks over them (`command_real_signer`, `command_same_steps`, `changed`) as Buck2 targets, not the others above, and `tools/validate.sh` runs none of them: the CI job is where they run. `selftest/driver/` has the tests of the grade driver that need the farm, by hand.

### Coverage of the C by these tests
`native/tools/coverage.sh OUT_DIR` builds the programs with clang 19's source coverage (`cc_build.sh release`, unoptimised, the frame
limit off), runs `native/tools/test.sh` on them without the replay sandbox, and writes `OUT_DIR/report.txt` (per file) and
`OUT_DIR/directories.tsv` (per directory). The profile path is built into the programs, so a case that clears the environment still
counts. Expected failures in that run, which come from the instrumentation: two command cases (`approvals` 59, `verdict` 120) cannot
write their profile under their file-size limit, and `native/tests/oracle/trace_test` sees the profile runtime call `atoi`. Measured on
55303333 (#448):

| Directory | Lines covered | Branches covered |
|---|---|---|
| `src/` | 98.8 % of 32,655 | 94.1 % of 18,650 |
| `command/` | 96.3 % of 5,908 | 89.5 % of 3,156 |
| `scan/` | 86.0 % of 9,055 | 80.4 % of 5,610 |
| `grade/` | 94.3 % of 3,776 | 79.6 % of 2,468 |
| `mutate/` | 98.0 % of 3,084 | 93.5 % of 1,958 |
| `generate/` | 99.4 % of 2,527 | 95.9 % of 1,320 |

`native/tools/test.sh` runs every part even when an earlier one failed, so one failing case does not hide the coverage of the rest.

## `selftest/no_py_image.sh`
The workers keep `python3` in their image, and `selftest/files.sh` reads text, so it cannot see a call of Python that a rule or a script builds at run time. This selftest runs the gate's actions in the pinned worker image itself, with every `python*` program and every `libpython*` library of the image replaced by one that fails and writes down its caller (a program built in the image that loads such a library and runs Python with it works without the stand-in and fails with it):
- a private scheduler, store and worker in a container of the image (its own `nativelink`, nothing shared with the farm), and a copy of the gate whose `[buck2_re_client]` names it, so every action runs there and nothing comes from the farm's cache;
- a call planted in `rules/grade_judge.sh`, which ignores its failure and which the text check cannot see, turns it red (graded on the control canary only);
- the canaries graded with the gate as it is (`--only control` by default; `selftest/no_py_image.sh -- --jobs 2` for the whole pack): nothing called Python, and the pack passes.

It needs `docker` and the image on the host. The farm validator always takes the skip path: its runner has neither, so there `--or-skip` says so and exits 0. The guard of the actions is local only, and a run on a host with `docker` is what shows it green.

The worker's container runs under `docker`'s default seccomp profile, pinned beside the selftest (`selftest/no_py_image.seccomp.json`, byte for byte that of the tag `docker-v29.10.1`, checked by its sha256), with one rule added: `personality(2)` and `perf_event_open(2)` with any argument. MSan turns off address randomization with the first, which the default allows only for a few arguments, and without it the msan tests die before their first test; the perf gate counts with the second, which the default allows only with `CAP_PERFMON`, and without it the perf canaries get `perf-counter-unavailable`.

## The nightly run
The farm validator runs `tools/validate.sh --full HEAD` once a night on `main`, and posts the result as the commit status `nightly`. It takes the same lock as the validator of the pull requests, so the farm stays serial.

## Which `tools/validate.sh` the farm runs
For a pull request, the farm validator merges the head with the current `main` and then puts `main`'s `tools/validate.sh` over
the branch's copy (#381). So the branch's own copy never runs: a change to this script, or to its lists, judges the pull
requests after it merges, not itself. The nightly run uses the copy on `main` too.
