# The recorded cases

`COLLECTION/NAME.cases` is a stream for `git fast-import` with the commits `before` and `after`. Beside it, `NAME.cases.pin` has the number of its cases, and its id as
`git ls-files -s` shows it, so a file that was cut, merged by hand or swapped with another one is red, and so is a pin without its file. A pin per file, not one list, so that two branches that change different files do not conflict. `native/tests/replay` runs them. What is right comes from the gate at `64b6e93`, the last one before the C programs, not from them.

| Collection | What it runs |
|---|---|
| `judge` | `rigor judge` |
| `tool` | the generators `bin2c`, `enum2c`, `po2c`, `sim_merge` and the mutation tools `mutate_gen`, `mutate_tool` |
| `scan` | `rigor-scan`, and single functions of it through `native/tests/scan/probe.c` |
| `command` | the other commands of `rigor`, and `command-probe` |

The programs that recorded them ran that gate, and went with it ([rigor-c](https://github.com/Mivr/rigor-c/blob/main/docs/parity.md), "Deleting it").

In `tool` and `scan`, a stream `action*` holds build actions of the farm as a worker starts them: the same words, the argument files, the environment
(only `BUCK_SCRATCH_PATH`, and `TMPDIR` for the check that nothing is left), the directory and the ignored `SIGXFSZ`. Their outputs were those of the farm. A
stream `random-*` holds random inputs, each of which took an edge of the C programs or gave a message that no smaller case did; the seed is in the name
of the case. A stream `weakened` holds a case for each weakening of the C programs that no other case noticed and that can change an answer: what clang
says in it comes from clang 19, at times with a part taken out or changed by hand, what is right from the gate at `64b6e93`. Its case
`combine-unreadable-unit` needs a run that is not root: root reads a file of mode 0 all the same, and the case says so and fails.

A command case keeps its world in `case`: the inputs, keys, and repositories as `.git-saved`, which its `run` moves into place first. The `run`
reads `steps` (a copy of `native/tests/command/steps`), starts each program with `r N`, which writes `work/N.exit`, `N.out` and `N.err`, and ends with
`end`. The stand-ins of `ssh-keygen` and `git` in its `bin/` are copies of those in `native/tests/command`, and `calls.log` is what they were asked. A changed
stand-in is copied into every case (`open`, copy, `close`); `real_signer` is red for a case with an older copy of `ssh-keygen`. `same_steps` is red for a stream with
another copy of `steps` (#448).

A case is a directory:

- `run`: the commands, in shell. They start in `case`. `$CASE` and `$WORK` are the full names of `case` and `work`, `$BIN` is the directory of the programs.
  One of them has to be `"$BIN/..."`. All of them together get 2 seconds of the processor, and 15 times as many on the clock (a case killed on the
  clock says so on stderr). They run in a session of their own, and get only `PATH` and `LC_ALL=C`: anything else is set in `run`. A case that
  stops itself (SIGSTOP) is killed on the clock too.
- `cpu`: in both commits, when a case needs more of the processor: the number of seconds, a space and why.
- `case`, `work`: what it finds. An empty directory is made in `run`.
- `exit`, `stdout`, `stderr`: only in `after`. The last two are there when something was written.
- `unseen`: only in `after`, what is there and git does not keep: empty directories (`d`), what is no file, link or directory (`p` for a pipe, ...), a `.git`,
  and files whose mode is not 644 or 755. The content of a `.git` is not compared.
- `note`: why the case expects something else than the gate at `64b6e93` did, in both commits. A case without it expects what that gate did.

Everything below the directory is compared, also the files that the program should leave alone. Where bubblewrap can run (`native/tests/replay sandbox` says `bwrap`), each case runs in a sandbox of its own: it can write only to its `case`, `work` and `programs` and to a `/dev/shm` of its own, which is gone when it ends; it has no network but loopback and no IPC shared with the host; and a write anywhere else fails, so the case is red (#448). CI requires it with `REPLAY_SANDBOX=bwrap`. Without the sandbox, a file written beside the cases in the scratch directory is red, and what a program writes elsewhere is not seen. A process that a case leaves behind is red (it is stopped). `@CASE@` and `@WORK@` stand for the two names, and `.rigor-XXXXXX` for the
name of a temporary file.

A command case's own `bin` (stand-ins of `ssh-keygen` and `git`) is `/usr/local/bin` in its sandbox, as rigor runs those programs only from `/usr/local/bin`, `/usr/bin` and `/bin` (#450). Such a case needs the sandbox: where bubblewrap cannot run, the run bails out and says so.

A case of `tool` or `scan` may start other programs: the compiler, the linker, the test it links, `llvm-nm`. They are `native/tests/cases/stand_in`, and their answers
are in the directory `programs` of the case, one directory for each question:

- `question`: the program, its words, the argument files they name, the files of a mutant and of an overlay. `@CASE@` and `@SCRATCH@` stand for the names that
  change from run to run. The directory has the first 16 digits of the SHA-256 of the question.
- `stdout`, `stderr`, `exit`: the answer. `wrote` goes to the file after `-o` or `--out`. An object is the line `object SHA-256` of the real one, and a linked
  test is the stand-in again, with the name of its link in the last line.

A question without an answer fails the case, with the question on stderr. So does a file left in `$WORK/tmp`, which the `run` lists on stderr.

## One case

```
native/tests/replay OUT_DIR native/tests/cases/judge/build.cases build-nan                          # the command and the difference, when there is one
native/tests/replay try OUT_DIR native/tests/cases/judge/build.cases build-nan gdb --args           # or valgrind, strace, ...
```

## A new case, or a changed one

There is no recorder any more. A person says what is right, and the case has a `note` when that is not what the gate at `64b6e93` would say.

```
native/tests/replay open native/tests/cases/judge/build.cases DIR                                   # DIR must not exist
cp -r DIR/before/build-nan DIR/before/build-mine; cp -r DIR/after/build-nan DIR/after/build-mine
$EDITOR DIR/before/build-mine/...                                                     # what it finds
$EDITOR DIR/after/build-mine/...                                                      # what is right: the same inputs, and the answer
native/tests/replay OUT_DIR DIR build-mine                                                   # the difference between that and the program
native/tests/replay accept OUT_DIR DIR build-mine                                            # or: take the program's answer, after reading the difference
native/tests/replay close DIR native/tests/cases/judge/build.cases                                  # writes build.cases.pin too
```

A new file is a `close` of a `DIR` with `before` and `after` of your own. After a merge of two branches that changed the same file, `open` and `close` it: its pin conflicts, and `close` writes it again.

A new case that starts a compiler: put an executable `programs/real` into it, which is asked as `programs/real ANSWER PROGRAM WORD...` for each question that
has no answer, and writes the answer to the directory ANSWER. Run `accept`, keep `after/NAME/programs` without `real` as `before/NAME/programs`, and run it again.

`accept` takes whatever the program does. So read the difference, write into the commit message where the right answer comes from, and look at the diff of the
`.cases` file: it is text, with each changed file below its name.

## Inputs that nobody recorded

`native/tests/changed OUT_DIR CASES...` changes an input or the command of recorded cases at random and looks only for what is wrong whatever the input: a signal, a
report of a sanitizer, more time than the replay gives, another exit code than 0, 1 and 2, a refusal without a message, a file left in the scratch directory
or beside the cases, a process left behind, a result that is not JSON. `native/tools/test.sh` runs 300 of them; run more by hand with `-- COUNT SEED`, and `-- keep SEED DIR` writes one of them as a case.
