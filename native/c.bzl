"""C17 rules of the gate's own programs: the sealed warning profile of rules/c.bzl and two modes.

`release` is the default target platform; `san` (--target-platforms toolchains//:linux_san) adds ASan, UBSan and LSan.
The programs are built as tools, for the execution platform, which has no mode: the default is release.

A farm action costs seconds of waiting for a fraction of a second of work (#460), so a library compiles its sources in
chunks of CHUNK, one action each, and a program archives its libraries and links in one action. Every source is compiled
with the command a per-file action ran (`compile.sh`), and the archives and the link are those of the prelude's rules, in
the same order (`link.sh`): the programs are the same bytes.
A compile sees the other sources of its part (`__has_include` of a sibling `.c` depends on the part it falls into), and the gate's
code includes no `.c`. Two sources or two headers of one library with the same file name fail the analysis.
"""

load("@prelude//cxx:cxx_toolchain_types.bzl", "CxxToolchainInfo")

SEALED_HEAD = [
    "-std=c17",
    "-Wall",
    "-Wextra",
    "-Wpedantic",
    "-Werror",
    "-Wconversion",
    "-Wsign-conversion",
    "-Wshadow",
    "-Wcast-qual",
    "-Wcast-align",
    "-Wcast-function-type",
    "-Wvla",
    "-Wexpansion-to-defined",
    "-Wframe-larger-than=512",
    "-Wformat=2",
    "-Wnull-dereference",
    "-Wimplicit-fallthrough",
]

CHUNK = 40

_SAN = "-fsanitize=address,undefined,leak"

_COMPILE_BY_MODE = {
    "DEFAULT": ["-O2", "-ftrivial-auto-var-init=zero", "-fstrict-flex-arrays=3"],
    "toolchains//:san": ["-O1", "-g", _SAN, "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"],
}

_LINK_BY_MODE = {
    "DEFAULT": ["-lm"],
    "toolchains//:san": [_SAN, "-lm"],
}

_COMPILER_TYPE = ["-Xclang", "-fdebug-compilation-dir", "-Xclang", ".", "-fcolor-diagnostics"]

RigorCInfo = provider(fields = ["headers", "include", "libraries"])

def _compile_flags():
    return select(_COMPILE_BY_MODE) + SEALED_HEAD

def _header_tree(ctx: AnalysisContext):
    if not ctx.attrs.headers:
        return None
    files = {}
    for header in ctx.attrs.headers:
        if header.basename in files:
            fail("{}: two headers named {}: one include tree holds one file of a name".format(ctx.label, header.basename))
        files[header.basename] = header
    tree = ctx.actions.symlinked_dir("buck-headers", files)
    return struct(tree = tree, package = ctx.label.package, files = ctx.attrs.headers)

def _includes(own, deps):
    trees = ([own] if own else []) + [dep[RigorCInfo].include for dep in deps if dep[RigorCInfo].include]
    args = cmd_args([cmd_args("-I", tree.tree) for tree in trees])
    maps = cmd_args([cmd_args(tree.tree, format = "-ffile-prefix-map={}=" + tree.package) for tree in trees])
    inputs = [tree.tree for tree in trees] + [header for tree in trees for header in tree.files]
    return args, maps, inputs

def _compile(ctx: AnalysisContext, own, deps):
    toolchain = ctx.attrs._toolchain[CxxToolchainInfo]
    includes, maps, inputs = _includes(own, deps)
    args, _ = ctx.actions.write(".c.cxx_compile_argsfile", cmd_args(_COMPILER_TYPE, includes, ctx.attrs.compiler_flags, maps), allow_args = True)
    srcs = ctx.attrs.srcs
    named = {}
    for src in srcs:
        if src.basename in named:
            fail("{}: two sources named {}: their objects would be one file".format(ctx.label, src.basename))
        named[src.basename] = src
    chunks = []
    for start in range(0, len(srcs), CHUNK):
        part = srcs[start:start + CHUNK]
        name = "objects_{}".format(start // CHUNK)
        out = ctx.actions.declare_output(name, dir = True)
        command = cmd_args("bash", ctx.attrs._compile, out.as_output(), args, str(len(part)), part, toolchain.c_compiler_info.compiler)
        ctx.actions.run(cmd_args(command, hidden = inputs), category = "c_compile_chunk", identifier = name)
        chunks.append(struct(tree = out, names = [src.basename for src in part]))
    objects = [cmd_args(chunk.tree, format = "{}/" + base + ".o") for chunk in chunks for base in chunk.names]
    return [chunk.tree for chunk in chunks], objects

def _libraries(own, deps):
    seen = {}
    order = [own] if own else []
    for dep in deps:
        order.extend(dep[RigorCInfo].libraries)
    for library in order:
        seen.setdefault(library.key, library)
    return seen.values()

def _library_impl(ctx: AnalysisContext) -> list[Provider]:
    own = _header_tree(ctx)
    trees, objects = _compile(ctx, own, ctx.attrs.deps)
    library = struct(key = str(ctx.label.raw_target()), name = "lib{}.a".format(ctx.label.name), objects = objects, trees = trees)
    return [
        DefaultInfo(default_outputs = trees),
        RigorCInfo(headers = ctx.attrs.headers, include = own, libraries = _libraries(library, ctx.attrs.deps)),
    ]

def _binary_impl(ctx: AnalysisContext) -> list[Provider]:
    toolchain = ctx.attrs._toolchain[CxxToolchainInfo]
    trees, objects = _compile(ctx, None, ctx.attrs.deps)
    libraries = _libraries(None, ctx.attrs.deps)
    plan, _ = ctx.actions.write("link_plan", [cmd_args(library.name, library.objects, delimiter = " ") for library in libraries], allow_args = True)
    args, _ = ctx.actions.write(ctx.label.name + ".cxx_link_argsfile", cmd_args(ctx.attrs.linker_flags, objects), allow_args = True)
    out = ctx.actions.declare_output(ctx.label.name)
    archives = ctx.actions.declare_output("archives", dir = True)
    inputs = trees + [tree for library in libraries for tree in library.trees]
    command = cmd_args("bash", ctx.attrs._link, out.as_output(), archives.as_output(), plan, toolchain.linker_info.archiver, args, toolchain.linker_info.linker)
    ctx.actions.run(cmd_args(command, hidden = inputs), category = "cxx_link_program", identifier = ctx.label.name)
    return [DefaultInfo(default_output = out), RunInfo(args = cmd_args(out))]

_ATTRS = {
    "compiler_flags": attrs.list(attrs.arg(), default = []),
    "deps": attrs.list(attrs.dep(providers = [RigorCInfo]), default = []),
    "srcs": attrs.list(attrs.source(), default = []),
    "_compile": attrs.source(default = "//native:compile.sh"),
    "_toolchain": attrs.toolchain_dep(default = "toolchains//:cxx", providers = [CxxToolchainInfo]),
}

_rigor_library = rule(impl = _library_impl, attrs = _ATTRS | {"headers": attrs.list(attrs.source(), default = [])})

_rigor_binary = rule(impl = _binary_impl, attrs = _ATTRS | {
    "linker_flags": attrs.list(attrs.arg(), default = []),
    "_link": attrs.source(default = "//native:link.sh"),
})

def rigor_c_library(name, srcs = [], headers = [], deps = [], visibility = ["PUBLIC"]):
    _rigor_library(
        name = name,
        srcs = srcs,
        headers = headers,
        deps = deps,
        compiler_flags = _compile_flags(),
        visibility = visibility,
    )

def rigor_c_binary(name, srcs = [], deps = [], visibility = ["PUBLIC"]):
    _rigor_binary(
        name = name,
        srcs = srcs,
        deps = deps,
        compiler_flags = _compile_flags(),
        linker_flags = select(_LINK_BY_MODE),
        visibility = visibility,
    )
