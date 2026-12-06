"""RunInfo wrappers that pin each tool's flags and (minimal) inputs.

Every path the tools use is a projected sub-path of a fetched tree, so an action's inputs
are exactly the files named here and nothing else from the (multi-GB) release.
"""

_TRIPLE = "x86_64-unknown-linux-gnu"

def _tree(dep: Dependency) -> Artifact:
    return dep[DefaultInfo].default_outputs[0]

def _bin_impl(ctx: AnalysisContext) -> list[Provider]:
    """A single LLVM binary (ar, nm, objcopy, cov, ...); no flags, no other inputs."""
    llvm = _tree(ctx.attrs.llvm)
    return [DefaultInfo(), RunInfo(args = cmd_args(llvm.project(ctx.attrs.bin)))]

llvm_bin = rule(
    impl = _bin_impl,
    attrs = {
        "bin": attrs.string(),
        "llvm": attrs.dep(),
    },
)

def _common(ctx: AnalysisContext):
    llvm = _tree(ctx.attrs.llvm)
    sysroot = _tree(ctx.attrs.sysroot)
    return llvm, sysroot

def _cc_impl(ctx: AnalysisContext) -> list[Provider]:
    """clang as a C compiler: no host include directory is searched (-nostdinc)."""
    llvm, sysroot = _common(ctx)
    clang_headers = llvm.project("lib/clang/{}/include".format(ctx.attrs.llvm_major))
    sys_inc = sysroot.project("usr/include")
    args = cmd_args(
        llvm.project("bin/clang-" + ctx.attrs.llvm_major),
        "--target=" + _TRIPLE,
        "-nostdinc",
        "-fdebug-compilation-dir=.",
        "-fcoverage-compilation-dir=.",
        cmd_args(clang_headers, format = "-resource-dir={}", parent = 1),
        "-isystem",
        clang_headers,
        "-isystem",
        cmd_args(sys_inc, format = "{}/x86_64-linux-gnu"),
        "-isystem",
        sys_inc,
        hidden = [clang_headers, sys_inc],
    )
    return [DefaultInfo(), RunInfo(args = args)]

clang_cc = rule(
    impl = _cc_impl,
    attrs = {
        "llvm": attrs.dep(),
        "llvm_major": attrs.string(),
        "sysroot": attrs.dep(),
    },
)

def _ld_impl(ctx: AnalysisContext) -> list[Provider]:
    """clang as the link driver, lld as the linker, sysroot libraries, compiler-rt runtimes."""
    llvm, sysroot = _common(ctx)
    major = ctx.attrs.llvm_major
    rt_dir = "lib/clang/{}/lib/{}".format(major, _TRIPLE)
    runtimes = [llvm.project("{}/{}".format(rt_dir, f)) for f in ctx.attrs.runtimes]
    lld = llvm.project("bin/ld.lld")
    lld_real = llvm.project("bin/lld")
    gcc_dir = sysroot.project("usr/lib/gcc/x86_64-linux-gnu/10")
    sys_libs = [
        sysroot.project("lib"),
        sysroot.project("lib64"),
        sysroot.project("usr/lib/x86_64-linux-gnu"),
    ]
    args = cmd_args(
        llvm.project("bin/clang-" + major),
        "--target=" + _TRIPLE,
        cmd_args(runtimes[0], format = "-resource-dir={}", parent = 3),
        cmd_args(sysroot.project("lib64"), format = "--sysroot={}", parent = 1),
        cmd_args(gcc_dir, format = "--gcc-install-dir={}"),
        "-fuse-ld=lld",
        cmd_args(lld, format = "--ld-path={}"),
        "-rtlib=libgcc",
        "-unwindlib=libgcc",
        hidden = [lld, lld_real, gcc_dir] + sys_libs + runtimes,
    )
    return [DefaultInfo(), RunInfo(args = args)]

clang_ld = rule(
    impl = _ld_impl,
    attrs = {
        "llvm": attrs.dep(),
        "llvm_major": attrs.string(),
        "runtimes": attrs.list(attrs.string()),
        "sysroot": attrs.dep(),
    },
)

def _roots_impl(ctx: AnalysisContext) -> list[Provider]:
    """`--system-root <dir>` for the toolchain's own header directories (strings only: the
    trees are not inputs). Text from a file below one of them is not the product's. The trees themselves are the
    `other_outputs`: the fact scanner reads a header's own text from them (#332, `rules/facts.bzl`)."""
    llvm, sysroot = _common(ctx)
    trees = [llvm.project("lib/clang/{}/include".format(ctx.attrs.llvm_major)), sysroot.project("usr/include")]
    args = cmd_args(
        "--system-root",
        trees[0],
        "--system-root",
        trees[1],
        ignore_artifacts = True,
    )
    return [DefaultInfo(other_outputs = trees), RunInfo(args = args)]

system_roots = rule(
    impl = _roots_impl,
    attrs = {
        "llvm": attrs.dep(),
        "llvm_major": attrs.string(),
        "sysroot": attrs.dep(),
    },
)

def _libc_impl(ctx: AnalysisContext) -> list[Provider]:
    """Every symbol the pinned glibc's shared libraries export (what a product must not redefine)."""
    sysroot = _tree(ctx.attrs.sysroot)
    libs = [sysroot.project(ctx.attrs.dir + name) for name in ctx.attrs.libs]
    out = ctx.actions.declare_output("libc.symbols")
    script = ctx.actions.write(
        "run.sh",
        [
            "set -eu",
            'nm="$1"; out="$2"; shift 2',
            '{ for lib in "$@"; do "$nm" -D --defined-only --just-symbol-name "$lib"; done; } | sed -e "s/@.*//" -e "/^$/d" | LC_ALL=C sort -u > "$out"',
            '[ -s "$out" ] || { echo "libc_symbols: empty" >&2; exit 1; }',
        ],
        is_executable = True,
    )
    ctx.actions.run(cmd_args("/bin/sh", script, ctx.attrs._nm[RunInfo], out.as_output(), libs), category = "libc_symbols")
    return [DefaultInfo(default_output = out)]

libc_symbols = rule(
    impl = _libc_impl,
    attrs = {
        # The directory of the libraries inside the tree; the NDK twin names its API 28 stub directory.
        "dir": attrs.string(default = "lib/x86_64-linux-gnu/"),
        "libs": attrs.list(attrs.string()),
        "sysroot": attrs.dep(),
        "_nm": attrs.exec_dep(default = "toolchains//:llvm-nm", providers = [RunInfo]),
    },
)

# ---------------------------------------------------------------------------
# Android NDK (aarch64-linux-android, one API level). The tree is `fetched_zip_tree`; `ndk_dir` is the
# prebuilt llvm directory inside it. Like the Linux tools, every path is a projected sub-path, so an action's
# inputs are exactly the files named here.
# ---------------------------------------------------------------------------

def _ndk_triple(api: str) -> str:
    return "aarch64-linux-android" + api

def _ndk_cc_impl(ctx: AnalysisContext) -> list[Provider]:
    """NDK clang as a C compiler: no host include directory is searched (-nostdinc)."""
    ndk = _tree(ctx.attrs.ndk).project(ctx.attrs.ndk_dir.rstrip("/"))
    clang_headers = ndk.project("lib/clang/{}/include".format(ctx.attrs.llvm_major))
    sys_inc = ndk.project("sysroot/usr/include")
    args = cmd_args(
        ndk.project("bin/clang-" + ctx.attrs.llvm_major),
        "--target=" + _ndk_triple(ctx.attrs.api),
        "-nostdinc",
        "-fdebug-compilation-dir=.",
        "-fcoverage-compilation-dir=.",
        cmd_args(clang_headers, format = "-resource-dir={}", parent = 1),
        "-isystem",
        clang_headers,
        "-isystem",
        cmd_args(sys_inc, format = "{}/aarch64-linux-android"),
        "-isystem",
        sys_inc,
        "-fPIC",
        # The prelude's preprocessor action (`-E`, which the facts scan reads) also passes `-c`; clang 21 reports
        # that driver argument as unused, and the sealed `-Werror` makes it an error. This is about the driver's own
        # argument list, which no product controls, not about the product's code (clang 19 does not report it).
        "-Wno-unused-command-line-argument",
        hidden = [clang_headers, sys_inc],
    )
    return [DefaultInfo(), RunInfo(args = args)]

ndk_cc = rule(
    impl = _ndk_cc_impl,
    attrs = {
        "api": attrs.string(),
        "llvm_major": attrs.string(),
        "ndk": attrs.dep(),
        "ndk_dir": attrs.string(),
    },
)

def _ndk_ld_impl(ctx: AnalysisContext) -> list[Provider]:
    """NDK clang as the link driver, lld as the linker, bionic stubs, compiler-rt builtins. 16 KB pages."""
    ndk = _tree(ctx.attrs.ndk).project(ctx.attrs.ndk_dir.rstrip("/"))
    major = ctx.attrs.llvm_major
    runtimes = [ndk.project(r) for r in ctx.attrs.runtimes]
    lld = ndk.project("bin/ld.lld")
    lld_real = ndk.project("bin/lld")
    sysroot = ndk.project("sysroot")
    args = cmd_args(
        ndk.project("bin/clang-" + major),
        "--target=" + _ndk_triple(ctx.attrs.api),
        cmd_args(ndk.project("lib/clang/" + major), format = "-resource-dir={}"),
        cmd_args(sysroot, format = "--sysroot={}"),
        "-fuse-ld=lld",
        cmd_args(lld, format = "--ld-path={}"),
        "-rtlib=compiler-rt",
        "-unwindlib=libunwind",
        "-Wl,-z,max-page-size=16384",
        "-Wl,-z,common-page-size=16384",
        hidden = [lld, lld_real, sysroot] + runtimes,
    )
    return [DefaultInfo(), RunInfo(args = args)]

ndk_ld = rule(
    impl = _ndk_ld_impl,
    attrs = {
        "api": attrs.string(),
        "llvm_major": attrs.string(),
        "ndk": attrs.dep(),
        "ndk_dir": attrs.string(),
        "runtimes": attrs.list(attrs.string()),
    },
)

def _ndk_roots_impl(ctx: AnalysisContext) -> list[Provider]:
    """The NDK twin of `system_roots`: `--system-root` for the clang resource headers and the bionic headers, and the
    trees as `other_outputs` (#332)."""
    ndk = _tree(ctx.attrs.ndk).project(ctx.attrs.ndk_dir.rstrip("/"))
    trees = [ndk.project("lib/clang/{}/include".format(ctx.attrs.llvm_major)), ndk.project("sysroot/usr/include")]
    args = cmd_args(
        "--system-root",
        trees[0],
        "--system-root",
        trees[1],
        ignore_artifacts = True,
    )
    return [DefaultInfo(other_outputs = trees), RunInfo(args = args)]

ndk_roots = rule(
    impl = _ndk_roots_impl,
    attrs = {
        "llvm_major": attrs.string(),
        "ndk": attrs.dep(),
        "ndk_dir": attrs.string(),
    },
)

# ---------------------------------------------------------------------------
# Android SDK tools (T-G3). Unlike the LLVM tools above these need their whole (small) tree beside them: zipalign loads
# `lib64/libc++.so` through its rpath, and java loads its runtime from `lib/`. The tree is a hidden input.
# ---------------------------------------------------------------------------

def _tree_bin_impl(ctx: AnalysisContext) -> list[Provider]:
    """One native binary of a fetched tree, run with the whole tree as inputs; no flags."""
    tree = _tree(ctx.attrs.tree)
    return [DefaultInfo(), RunInfo(args = cmd_args(tree.project(ctx.attrs.bin), hidden = tree))]

tree_bin = rule(
    impl = _tree_bin_impl,
    attrs = {
        "bin": attrs.string(),
        "tree": attrs.dep(),
    },
)

def _java_jar_impl(ctx: AnalysisContext) -> list[Provider]:
    """`java -jar JAR` (or `java -cp JAR MAIN`, or `java -m MODULE`) with the pinned JDK. No perf data file, no host JAVA_HOME or user settings."""
    jdk = _tree(ctx.attrs.jdk)
    hidden = [jdk]
    tail = []
    if ctx.attrs.module:
        tail = ["-m", ctx.attrs.module]     # a module of the JDK's own `lib/modules` (javac: jdk.compiler/com.sun.tools.javac.Main)
    else:
        tree = _tree(ctx.attrs.tree)
        hidden.append(tree)
        jar = tree.project(ctx.attrs.jar)
        tail = ["-cp", jar, ctx.attrs.main] if ctx.attrs.main else ["-jar", jar]
    args = cmd_args(jdk.project(ctx.attrs.java), "-XX:-UsePerfData", "-Xshare:auto", "-Xmx1g", tail, hidden = hidden)
    return [DefaultInfo(), RunInfo(args = args)]

java_jar = rule(
    impl = _java_jar_impl,
    attrs = {
        "jar": attrs.string(default = ""),
        "java": attrs.string(),
        "jdk": attrs.dep(),
        "main": attrs.string(default = ""),
        "module": attrs.string(default = ""),
        "tree": attrs.dep(),
    },
)

# ---------------------------------------------------------------------------
# WebAssembly (wasm32-unknown-unknown, freestanding; docs/toolchain.md "WebAssembly (wasm32)"). The pinned LLVM's own
# clang (it has the WebAssembly backend) and its multi-call `lld` as `lld -flavor wasm`. No sysroot and no libc: the
# include path is clang's builtin headers and the gate's `toolchains/wasm/include` (only <string.h>).
# ---------------------------------------------------------------------------

_WASM_TRIPLE = "wasm32-unknown-unknown"

def _wasm_cc_impl(ctx: AnalysisContext) -> list[Provider]:
    """clang as a freestanding wasm32 C compiler: -nostdinc, then exactly the two header directories."""
    llvm = _tree(ctx.attrs.llvm)
    clang_headers = llvm.project("lib/clang/{}/include".format(ctx.attrs.llvm_major))
    gate_headers = cmd_args(ctx.attrs.string_h, parent = 1)
    args = cmd_args(
        llvm.project("bin/clang-" + ctx.attrs.llvm_major),
        "--target=" + _WASM_TRIPLE,
        "-nostdinc",
        "-ffreestanding",
        "-nostdlib",
        "-fdebug-compilation-dir=.",
        "-fcoverage-compilation-dir=.",
        cmd_args(clang_headers, format = "-resource-dir={}", parent = 1),
        "-isystem",
        clang_headers,
        "-isystem",
        gate_headers,
        hidden = [clang_headers, ctx.attrs.string_h],
    )
    return [DefaultInfo(), RunInfo(args = args)]

wasm_cc = rule(
    impl = _wasm_cc_impl,
    attrs = {
        "llvm": attrs.dep(),
        "llvm_major": attrs.string(),
        # The gate's freestanding <string.h>; its directory is the second (and last) -isystem directory.
        "string_h": attrs.source(),
    },
)

def _wasm_ld_impl(ctx: AnalysisContext) -> list[Provider]:
    """The pinned multi-call lld as the WebAssembly linker (`lld -flavor wasm`, i.e. wasm-ld)."""
    llvm = _tree(ctx.attrs.llvm)
    return [DefaultInfo(), RunInfo(args = cmd_args(llvm.project("bin/lld"), "-flavor", "wasm"))]

wasm_ld = rule(
    impl = _wasm_ld_impl,
    attrs = {
        "llvm": attrs.dep(),
    },
)

def _check_cc_impl(ctx: AnalysisContext) -> list[Provider]:
    """One clang binary and the mode's target, nothing else: the compiler of the catalog judge's check files
    (rules/catalog_compile.sh), which takes no other flag of a toolchain. The triple is the one of the mode's own compiler."""
    clang = _tree(ctx.attrs.llvm).project(ctx.attrs.bin)
    triple = _ndk_triple(ctx.attrs.api) if ctx.attrs.api else _TRIPLE
    return [DefaultInfo(), RunInfo(args = cmd_args(clang, "--target=" + triple))]

check_cc = rule(
    impl = _check_cc_impl,
    attrs = {
        "api": attrs.string(default = ""),
        "bin": attrs.string(),
        "llvm": attrs.dep(),
    },
)
