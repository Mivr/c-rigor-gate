# Validating a branch

```sh
tools/validate.sh [--dry-run] [--full] BRANCH
```
It runs every selftest and prints one table: selftest, exit code, seconds, last line. Run it in a worktree at the branch, merged with `main`. It never merges, pushes or fetches. Exit 0 only if every selftest exited 0. The logs are `$TMPDIR/validate/<selftest>.log`. `--dry-run` prints the plan and runs
nothing. `--full` says what it does anyway.

Nothing is left out for a small change. A whole run is mostly cache hits, and a map from paths to selftests has to be right to be safe.

| Lane | Selftests |
|---|---|
| root, one after the other, because they share one Buck2 daemon and read `buck2 log what-ran`, which names the last command | `product_checks profiles require ctest perf toolchain android fuzz sim sanmodes structure mutate third_party` |
| one lane each, because they build in their own clones or not at all | `files`, `grade`, `canaries` (`--jobs 32`), `tripwires` (`--jobs 12`), `no_py_image` (`--or-skip`) |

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
native/tools/cc_build.sh release out/release    # or san; the flags of native/c.bzl, with any C17 compiler
native/tools/style out/release                   # no comments, short functions, ...; native/tools/style_test for its red tests
native/tools/test.sh out/release                 # everything below
```
- The readers, the regular expressions, the Unicode tables and the integers against recorded vectors (`native/tests/*_test.c`, `native/tests/vectors.sums`).
- The recorded cases of the judges, the scanners, the generators and the commands, one stream per file (`native/tests/cases/`, replayed by `native/tests/replay`; [native/tests/cases/README.md](../native/tests/cases/README.md) says how to add or change one), and inputs changed at random (`native/tests/changed`).
- The golden cases of the judges, in a plain and in a hostile environment (`native/tests/oracle/run`), and the paths each judge looks at (`native/tests/oracle/trace`).
- The grade driver with a stand-in for Buck2 (`native/tests/grade_faults`, `grade_runs`, `grade_choices`, `grade_looks`, `lane_faults`) and a judge whose looks at files fail (`native/tests/judge_looks`).

What was right comes from the gate at `64b6e93`, recorded once; a new or changed case is written by a person. The replay and the random changes are perl, like `prove`, and `selftest/files.txt` names them. The same job runs the red tests of the canary pack (`selftest/canary/test`), of `selftest/tool.sh` (`selftest/tool_test`) and of `gate/rigor` (`selftest/rigor_test`). `native/tests/BUCK` has the same tests as Buck2 targets. `selftest/driver/` has the tests of the grade driver that need the farm, by hand.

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
