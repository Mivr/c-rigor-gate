"""`<name>_perf`: the cost counts (`perf.jsonl`) of a perf binary, as a cacheable build artifact (docs/perf.md).

The binary is run on RE with the sizes and the seed taken from rule attributes. The action
succeeds whenever the harness ran and wrote its records (statuses and an unavailable counter are
records, not action failures); it fails only when the harness could not run at all. Before the harness, a gate
program with no product code (`gate//ctest/probe:perf_probe`) counts a fixed loop on the same worker; its line comes first in
`perf.jsonl`, so a judge can tell a worker that cannot count from a product whose own process lost the counter (#533).
"""

# The libc functions whose `len` is summed. Must match the __wrap_ definitions in ctest/perf.c.
PERF_WRAPS = ["memcpy", "memmove", "memset", "memcmp", "strlen", "strnlen"]

# glibc picks its memmove, memset, strlen and the other bulk routines by processor when a program starts. Every perf
# run starts with this GLIBC_TUNABLES, so the same routines (SSE2, no AVX, no `rep movsb`, no non-temporal stores below
# 256 MiB) run on every worker and the counts do not depend on the processor family (docs/perf.md, "Determinism").
# It is part of each perf action's script, so of its key. selftest/perf.sh pins the count of `mmove` under it.
PERF_GLIBC_TUNABLES = "glibc.cpu.hwcaps=" + ",".join([
    "-AVX512F",
    "-AVX512VL",
    "-AVX512BW",
    "-AVX512DQ",
    "-AVX512CD",
    "-AVX2",
    "-AVX_Fast_Unaligned_Load",
    "-ERMS",
    "-Prefer_ERMS",
    "-Prefer_FSRM",
    "Fast_Unaligned_Load",
    "Fast_Unaligned_Copy",
]) + ":glibc.cpu.x86_non_temporal_threshold=0x10000000"

# What a mutation run (rules/mutate.bzl, `perf = [...]`) needs to rebuild this perf binary with a mutated module:
# the objects of the driver sources, the harness arguments (name, seed, sizes). T090.
PerfInfo = provider(fields = ["name", "seed", "sizes", "objects"])

def _driver_objects(binary: Dependency) -> list[Artifact]:
    """Plain (non-PIC) objects of the perf binary's own sources (the gate-held generator and driver)."""
    subs = binary[DefaultInfo].sub_targets
    if "objects" not in subs:
        fail("{}: no [objects] sub-target".format(binary.label))
    every = subs["objects"][DefaultInfo].sub_targets
    return [every[name][DefaultInfo].default_outputs[0] for name in sorted(every.keys()) if not name.endswith(".pic.o")]

def _perf_results_impl(ctx: AnalysisContext) -> list[Provider]:
    binary = ctx.attrs.binary[DefaultInfo].default_outputs[0]
    out = ctx.actions.declare_output("perf.jsonl")
    script = ctx.actions.write(
        "run.sh",
        [
            "set -u",
            'bin="$1"; out="$2"; name="$3"; seed="$4"; sizes="$5"; probe="$6"',
            'scratch="$(mktemp -d)" || exit 1',
            'trap \'rm -rf "$scratch"\' EXIT',
            '"$probe" > "$scratch/probe" || { echo "perf: the probe of the counter could not run" >&2; exit 1; }',
            "rc=0",
            "GLIBC_TUNABLES='{}' ".format(PERF_GLIBC_TUNABLES) + '"$bin" --name "$name" --seed "$seed" --sizes "$sizes" --out "$scratch/records" || rc=$?',
            'if [ "$rc" -ne 0 ]; then echo "perf: harness could not run (status $rc)" >&2; exit 1; fi',
            '[ -s "$scratch/records" ] || { echo "perf: no records written" >&2; exit 1; }',
            'cat "$scratch/probe" "$scratch/records" > "$out"',
        ],
        is_executable = True,
    )
    ctx.actions.run(
        cmd_args([
            "/bin/sh",
            script,
            binary,
            out.as_output(),
            ctx.attrs.perf_name,
            str(ctx.attrs.seed),
            ",".join([str(n) for n in ctx.attrs.sizes]),
            ctx.attrs._probe[RunInfo],
        ]),
        category = "perf_run",
    )
    info = PerfInfo(
        name = ctx.attrs.perf_name,
        seed = ctx.attrs.seed,
        sizes = ctx.attrs.sizes,
        objects = _driver_objects(ctx.attrs.binary),
    )
    return [DefaultInfo(default_output = out), info]

perf_results = rule(
    impl = _perf_results_impl,
    attrs = {
        "binary": attrs.dep(),
        "perf_name": attrs.string(),
        "seed": attrs.int(),
        "sizes": attrs.list(attrs.int()),
        "_probe": attrs.dep(default = "gate//ctest/probe:perf_probe"),
    },
)
