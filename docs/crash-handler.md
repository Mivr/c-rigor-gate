# The host's crash handler must be off where tests and mutants run

Mutation testing crashes test processes all the time: a mutant that breaks the code makes its test die by `SIGSEGV`
or `SIGABRT`, and a test that loops dies by `SIGXCPU` at its CPU limit (`docs/ctest.md`, "Resource limits"). On a
stock Ubuntu machine every one of those deaths starts the distribution's crash reporter. This page says why that
matters, how to check a machine, and how to turn it off. It applies to every machine that executes test or mutant
actions: a GitHub-hosted runner, a remote-execution worker host, a developer or agent machine.

## What happens

- `kernel.core_pattern` on Ubuntu is a pipe. For a piped pattern the kernel starts the handler for every process
  that dies by a core-dumping signal. `RLIMIT_CORE = 0`, which `ctest` sets, does **not** stop that: it only makes
  the handler skip writing the core file at the end.
- Two forms were seen. A server install pipes straight to the reporter (`|/usr/share/apport/apport -p%p -s%s ...`);
  the kernel then runs at most ten at a time (`core_pipe_limit`, set by the reporter's service). The GitHub-hosted
  runner image pipes to `|/usr/lib/systemd/systemd-coredump ...`, and one `apport` process per crash still appears
  behind it, with no limit on how many are alive (how the image starts it was not inspected).
- The reporter is a Python program. It takes one system-wide lock (`/var/run/apport.lock`, waiting up to 30 s),
  reads the core dump, inspects the dead process, and only then finds that the executable belongs to no package
  and drops the report (`executable does not belong to a package, ignoring` in `/var/log/apport.log`). So one
  works and the rest wait in memory.
- The setting belongs to the host kernel, not to a container. A test that crashes inside a container starts the
  handler on the host.

A test run never needs any of this: `ctest` reports the signal itself (`killed by signal 11`).

## Measured (2026-11-28)

GitHub-hosted `ubuntu-24.04` runner, 4 vCPU, 15.7 GB, all actions local, mutants of one library module (129
actions) and of eleven modules in one build (612 actions):

| Job | Handler on (image default) | `core_pattern = core` |
|---|---|---|
| one module's mutants | 4 of 8 runners lost; 342 to 536 s when it finished | 5 of 5 passed, 279 to 308 s |
| eleven modules' mutants, one job | 0 of 5 finished | 2 of 2 passed, 400 s and 515 s |
| peak memory in use | 11 to 12.5 GB | 1.5 GB |
| peak load average | about 270 | 5 to 23 |
| `apport` processes alive at the peak | 353 (one sampled job; about 14 GB of anonymous memory in total) | 0 |

With the handler on, the number of `apport` processes climbs steadily through the mutants phase (5, 103, 179, 281,
353 in samples a minute apart) and memory with it, until the runner agent stops answering ("The runner has received
a shutdown signal", or a job that hangs to its timeout). A lost runner keeps no artifacts, so the cause is not
visible in the job itself.

A machine with 4 cores of a faster desktop CPU and `core_pattern = core` ran the same single-module job in 239 s
at 2.7 GB. A host with many cores survives the handler but still pays for it: one worker host with the default
setting logged about 106,000 handler runs in under eight hours.

## Check a machine

```
cat /proc/sys/kernel/core_pattern
```

A value that starts with `|` means a handler runs for every crash. `core` (or any plain file pattern) together
with the tests' `RLIMIT_CORE = 0` means the kernel does nothing.

## Turn it off

A throwaway CI machine (first step of the job, before any test runs):

```
sudo sysctl -w kernel.core_pattern=core
```

A machine that stays up (Ubuntu): stop the service, which also resets the pattern, and keep it off across reboots.

```
sudo systemctl disable --now apport.service
cat /proc/sys/kernel/core_pattern    # core
```

Where the pattern pipes to `systemd-coredump` instead, the check is the same and the fix is the same `sysctl` line
(made permanent with a file in `/etc/sysctl.d/`).

`.github/workflows/unit.yml` does this in its first step.

## What this does not fix

- **A test left running after the mutation helper's timeout.** `mutate/tool.py` kills the test binary's process
  group when a run exceeds its limit, but `ctest` puts each test in a process group of its own, so the looping
  test lives on until `RLIMIT_CPU` ends it (20 s of CPU). Measured on 4 cores, one module's mutants: up to 33 test
  processes alive with 4 actions running, 8 when the helper also kills every process of the binary's session; on
  the hosted runner the load average was 15 to 23 without that change and about 5 with it. Not fixed in this
  repository yet.
- **Hermeticity.** The numbers above are from local execution, which is a statement about time and memory only.
  A local Buck2 result is still not evidence for a merge (`docs/agents.md`, "The cloud machine").
- **Timing checks.** The hosted runner's CPU model changed from job to job (five models seen), so wall times
  from different jobs are not comparable.
