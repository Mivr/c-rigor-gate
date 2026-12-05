"""C17 rules of the gate's own programs: the sealed warning profile of rules/c.bzl and two modes.

`release` is the default target platform; `san` (--target-platforms toolchains//:linux_san) adds ASan, UBSan and LSan.
The programs are built as tools, for the execution platform, which has no mode: the default is release.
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

_SAN = "-fsanitize=address,undefined,leak"

_COMPILE_BY_MODE = {
    "DEFAULT": ["-O2", "-ftrivial-auto-var-init=zero", "-fstrict-flex-arrays=3"],
    "toolchains//:san": ["-O1", "-g", _SAN, "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"],
}

_LINK_BY_MODE = {
    "DEFAULT": ["-lm"],
    "toolchains//:san": [_SAN, "-lm"],
}

def _compile_flags():
    return select(_COMPILE_BY_MODE) + SEALED_HEAD

# The sources of a library compile in parts of SOURCES_PER_ACTION files, one action for each part (its sources one after another), and one more
# action archives the objects in the order of the sources, as the prelude does: the programs are the same, byte for byte. An
# uncached grade compiles the programs on the farm, where an action spends more time setting up its inputs, the toolchain
# included, than compiling one file.
SOURCES_PER_ACTION = 8

def _object_of(source):
    return source.basename.removesuffix(".c") + ".o"

# Each source compiles to `<out>/<name>.o`, named by `-o`: nothing is written to the working directory, which a local action
# (the cache-only mode of toolchains/platforms.bzl) shares with every other one. Arguments: the output directory, the number of
# sources, the sources, then the compiler and its flags.
_PART_SCRIPT = 'out=$1; count=$2; shift 2; sources=("${@:1:count}"); shift "$count"; mkdir -p "$out" || exit 1; ' + \
               'for source in "${sources[@]}"; do name=${source##*/}; "$@" -c "$source" -o "$out/${name%.c}.o" || exit 1; done'

def _compile_part(ctx, toolchain, includes, number, sources):
    objects = ctx.actions.declare_output("objects/{}".format(number), dir = True)
    command = cmd_args(
        "/bin/bash",
        "-c",
        _PART_SCRIPT,
        "--",
        objects.as_output(),
        str(len(sources)),
        sources,
        toolchain.c_compiler_info.compiler,
        "-Xclang",
        "-fdebug-compilation-dir",
        "-Xclang",
        ".",
        ctx.attrs.flags,
        includes,
    )
    ctx.actions.run(command, category = "c_compile_part", identifier = str(number))
    return [cmd_args(objects, format = "{}/" + _object_of(source)) for source in sources]

def _archive_impl(ctx: AnalysisContext) -> list[Provider]:
    toolchain = ctx.attrs._cxx_toolchain[CxxToolchainInfo]
    includes = [cmd_args(group[DefaultInfo].default_outputs[0], format = "-I{}") for group in ctx.attrs.header_groups]
    sources = ctx.attrs.srcs
    parts = [sources[start:start + SOURCES_PER_ACTION] for start in range(0, len(sources), SOURCES_PER_ACTION)]
    objects = [_compile_part(ctx, toolchain, includes, number, part) for number, part in enumerate(parts)]
    archive = ctx.actions.declare_output("lib{}.a".format(ctx.label.name))
    ctx.actions.run(cmd_args(toolchain.linker_info.archiver, "qcsD", archive.as_output(), objects), category = "archive")
    return [DefaultInfo(default_output = archive)]

_archive = rule(
    impl = _archive_impl,
    attrs = {
        "flags": attrs.list(attrs.string(), default = []),
        "header_groups": attrs.list(attrs.dep(), default = []),
        "srcs": attrs.list(attrs.source(), default = []),
        "_cxx_toolchain": attrs.toolchain_dep(default = "toolchains//:cxx", providers = [CxxToolchainInfo]),
    },
)

def _headers_of(label):
    return label + "_headers"

def _one_object_each(name, srcs):
    seen = {}
    for source in srcs:
        object = source.split("/")[-1]
        if object in seen:
            fail("{}: {} and {} would compile to the same object, one action writes the objects of a part side by side".format(name, seen[object], source))
        seen[object] = source

def rigor_c_library(name, srcs = [], headers = [], deps = [], visibility = ["PUBLIC"]):
    _one_object_each(name, srcs)
    native.filegroup(name = _headers_of(name), srcs = headers, visibility = visibility)
    _archive(
        name = name + "_archive",
        srcs = srcs,
        flags = _compile_flags(),
        header_groups = [":" + _headers_of(name)] + [_headers_of(dep) for dep in deps],
    )
    native.prebuilt_cxx_library(
        name = name + "_objects",
        static_lib = ":" + name + "_archive",
        deps = deps,
        preferred_linkage = "static",
    )
    native.cxx_library(
        name = name,
        exported_headers = headers,
        header_namespace = "",
        exported_deps = [":" + name + "_objects"],
        preferred_linkage = "static",
        visibility = visibility,
    )

def rigor_c_binary(name, srcs = [], deps = [], visibility = ["PUBLIC"]):
    native.cxx_binary(
        name = name,
        srcs = srcs,
        deps = deps,
        compiler_flags = _compile_flags(),
        linker_flags = select(_LINK_BY_MODE),
        link_style = "static",
        visibility = visibility,
    )
