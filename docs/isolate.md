# native/isolate: a product process confined to its scratch directory (#551)

`native/isolate` is a gate library that runs a product process with its writes confined to its scratch directory and no
access to other processes. The gate's own programs that run product code (fuzz targets, tests, perf runs, simulations) use
it to start that code; this change adds the library and its tests, and each user moves to it in a change of its own.

It uses what every worker of the farm allows inside an action: Landlock, seccomp and a subreaper. It needs no namespace and
no privilege.

## What the child may do

- **Write** only below the scratch directory the caller names, and to `/dev/null`. Making, removing, renaming, linking or
  truncating anything elsewhere is refused (Landlock).
- **Read and execute** only what its run needs (Landlock):
  - its scratch directory, with every right;
  - its program, the plan's `arguments[0]`, read and executed;
  - the inputs the caller lists in `readable`, read and, for a directory, listed;
  - the runtime libraries below `/lib`, `/lib64`, `/usr/lib` and `/usr/lib64`, read and executed (the loader is opened for
    execution too), but not listed;
  - `/etc/ld.so.cache`, and nothing else under `/etc`: no `passwd`, `localtime` or `resolv.conf`, and none of the
    worker's own configuration;
  - `/dev/null` (read and written), `/dev/zero` and `/dev/urandom`;
  - `/proc`, read and listed: the sanitizers read `/proc/self/maps`, and a forked process's `/proc/self` is another
    directory than the first process's;
  - `/sys/devices/system/cpu`, read and listed, for the C library's and the sanitizers' count of CPUs.

  Everything else is unreadable and unlistable: the caller's working directory and its files, `/`, the program's own
  directory, other actions' directories and the worker's store. A missing system path of this list is skipped; a missing
  scratch directory, program or declared input fails `isolate_start`, so a misspelled input is never silently dropped.
  Landlock does not restrict `stat`, `access` or `readlink`: the child can learn whether a path exists and its size, mode
  and times, never its content. The `cmdline`, `stat` and `status` files of other processes in `/proc` stay readable.
- **Temporary files** go to `<scratch>/tmp`: the core makes the directory and sets `TMPDIR` to its absolute path in the
  child's environment, replacing any `TMPDIR` the caller gave.
- **Other processes:** no ptrace-mode access to any process outside its own tree, so no `/proc/<pid>/fd`, `/proc/<pid>/mem`,
  `pidfd_getfd`, `process_vm_readv` or `ptrace` on them (Landlock).
- **Signals** only to itself and to its own process group: `kill` of 0, of its own pid or of its own group, `tgkill`,
  `tkill` and the queued forms within its own pid. `pidfd_send_signal`, `F_SETOWN` and the socket owner `ioctl`s are refused.
  Where the kernel's Landlock has the signal scope (ABI 6 and later) it is set as well.
  The layer knows only the first process's pid, so in a process the product forks, `raise`, `abort` and `pthread_kill`
  are refused too: `abort` there ends with SIGSEGV, not SIGABRT.
- **Limits, priorities and CPU placement** only of itself: `prlimit64`, `sched_setaffinity`, `sched_setscheduler`,
  `sched_setparam` and `sched_setattr` of pid 0 or its own pid; `setpriority` and `ioprio_set` only in their per-process
  form, of pid 0 or its own pid.
- **No change of a file's mode, owner, times or extended attributes**, in any form (`chmod`, `chown`, `utimensat`,
  `setxattr`, `removexattr` and the rest), no `F_SETLEASE`, no `PTRACE_TRACEME`, no key in a keyring and no POSIX
  message queue.
- **Socket families limited to inet, inet6 and unix pairs; no System V IPC, no `io_uring`, no TCP bind or connect.** A
  socket can be made only of the families `AF_INET` and `AF_INET6`, with protocol 0, TCP or UDP only, and not of type
  `SOCK_SEQPACKET`; UDP and ICMP to any address still work. `AF_UNIX` serves only `socketpair`: an `AF_UNIX` socket
  of its own, which could reach a named or abstract socket outside, is refused. Every other family is refused, whatever its
  type and protocol. Where Landlock has the abstract-socket scope it is set as well.
- **No new namespace:** `unshare` and `setns` are refused, and so is `clone` with a namespace flag. `clone3`, whose flags a
  filter cannot read, answers `ENOSYS`, and the C library falls back to `clone`. The farm's workers refuse namespaces in an
  action already; the layer makes a local run answer the same.
- **One program:** the one the caller names is the child's first exec and its only one. The core execs nothing before it,
  and every later `execve` or `execveat`, by the child or anything it forks, is refused. A sanitizer that would start its
  symbolizer must be told not to (`symbolize=0` in its options); otherwise its report ends early.
- A process of another CPU architecture's system call table is ended at its first call.

The restrictions on signals, limits, sockets, metadata, IPC, namespaces and exec are the core's seccomp layer, built in
the child after the fork, so it
knows its own pid. The caller can add a filter of its own, installed after the core's; it can only restrict further. The
listener of the caller's filter (seccomp user notification) comes back to the caller.

## The calls (`native/isolate/isolate.h`)

1. `isolate_start(plan, child)` forks. The child starts a session of its own, dies with the caller (`PR_SET_PDEATHSIG`),
   gets `/dev/null` as fd 0, `child_fds[0]` and `[1]` as fds 1 and 2 (`/dev/null` for -1) and `child_fds[2]` as fd 3
   (closed for -1), closes every other descriptor, sets the fixed address layout when asked, restricts itself with
   Landlock and `no_new_privs`, and waits. It starts with no blocked and no ignored signal, whatever the caller's
   are; its working directory is the caller's. When the call returns the child is restricted and has run nothing of the
   product. The caller may now act on the child (perf opens its counter here).
2. `isolate_go(child)` lets it go on: the child installs the core's layer and the caller's filter and execs the program.
   The call returns once the exec has happened.
3. `isolate_finish(child, time_limit_ms, watch)` waits for the child's exit on its pidfd (never on `SIGCHLD`), calls
   `watch->ready` only when the watched descriptor is readable (`POLLIN`): a hang-up or an error without data ends the watch
   with no call, because on some kernels a seccomp listener hangs up before the pidfd shows the exit and a receive on it then
   blocks for ever (case 35; case 36 holds exit notices to the end). It ends the child's session at the time limit. Before it
   returns, every process the child started is killed and reaped, those that left its session included. The fate is
   `isolate_exited` with the exit code, `isolate_signalled` with the signal, `isolate_timed_out`, or `isolate_failed`, each
   with the resource usage (`struct rusage`) of the whole tree: the child, every process it waited for, and every process
   that came back to the caller and was reaped there, those killed at the end included.

`plan->readable` is a NULL-terminated list of files and directories the child may read (NULL for none). Each is opened by
the child before it restricts itself, so a relative path is taken from the caller's working directory, which stays the
child's.

`fd 3` may be the write end of a pipe the caller reads: a status channel that a product's ordinary output cannot reach.

### What the caller must do

- List in `readable` every input the product reads (its data, a fuzz corpus or dictionary) and pass paths the product
  writes as paths below scratch (a fuzz target's `-artifact_prefix`, a perf run's `--out`). The working directory is
  not writable and not readable.

- Keep its own descriptors close-on-exec. The child closes them anyway; a caller that starts many children in a row must
  not hold an earlier child's descriptors open longer than it needs them.
- Have no other child process while one runs: the caller is the subreaper, and `isolate_finish` reaps until it has no child
  left.
- **The time limit is wall time, and it is the outermost bound.** Wall time measures the worker's load as much as the
  product, so the caller sets it above every limit of its own that decides the product's result, and its own accounting
  decides first. For example, a runner of a test binary whose own bound for the whole binary is 900 s gives the binary
  960 s here.
- **`isolate_timed_out` is the farm's, never the product's.** A caller that runs product code exits 75 at a time-out, so
  the action fails without a cached result and the grade counts it as the farm's failure (#539). The one exception is a
  product whose own processes used the time: the fate's `usage` covers the whole tree, so a caller may compare its
  processor time with a limit of its own and blame the product when the tree used at least that much. This keeps a
  product that starves itself, with busy processes forked onto one CPU to reach the bound, from turning its time-out
  into the farm's.
- **A failure to set up is the gate's, never the product's.** When `isolate_start` or `isolate_go` returns false
  (`child->error` is the errno: a kernel without Landlock ABI 4, a refused filter, a failed fork), the caller writes
  `isolate_report_unavailable`'s line, `{"probe":"unavailable","errno":N,"why":"isolate"}`, in place of its result and
  exits 0. The judge that reads the line stops with exit 2, an internal error, so the grade does not blame the product.
  The same holds for the fate `isolate_failed` from `isolate_finish` (its wait failed). The line goes to a file of the
  caller's own, never to a stream that the product writes.

## Requirements

Linux with Landlock ABI 4 or later (Linux 6.7), seccomp filters with user notification, `pidfd_open` and `close_range`.
The farm's workers have ABI 4 and ABI 8 (`docs/toolchain.md`). The gate declares the Landlock values it uses itself: the
pinned sysroot's headers predate ABI 3.

## Tests

The test program `//native/isolate/test:isolate_test` (`native/isolate/test/`) runs each case in a supervisor process of
its own, with the test program itself as the child (`isolate_test attempt NAME ...`). Each restriction above has a case
that is red when the restriction is taken out;
the others cover the time limit, a grandchild that left the session, a double fork, the exit code and the resource usage
(the processor time of a process that left the child's tree counts),
the status descriptor, the closed descriptors, a caller filter that denies fork, the reset signal state, the child's end
when its caller ends, a 32-bit system call, the unavailable line, the reads (refused outside the list, a declared input
read but not written, `/proc/self/maps` from a forked process, `TMPDIR`, a missing input failing the start), and, in a sanitized
build, LeakSanitizer's report from inside the child. Where two layers hold the same line (the signal scope of Landlock and
the core's layer), each case is red only without both.

- `native/tools/test.sh` runs it with the other tests (CI: gcc release and clang with the sanitizers).
- `selftest/isolate.sh` runs it as remote actions on the farm, so that each worker's kernel answers for itself
  (`selftest/product_checks.sh`).
