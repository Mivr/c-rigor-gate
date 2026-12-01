"""C17 rules of the gate's own programs: the sealed warning profile of rules/c.bzl and two modes.

`release` is the default target platform; `san` (--target-platforms toolchains//:linux_san) adds ASan, UBSan and LSan.
The programs are built as tools, for the execution platform, which has no mode: the default is release.
"""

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

def rigor_c_library(name, srcs = [], headers = [], deps = [], visibility = ["PUBLIC"]):
    native.cxx_library(
        name = name,
        srcs = srcs,
        exported_headers = headers,
        header_namespace = "",
        deps = deps,
        compiler_flags = _compile_flags(),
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
