"""`c_apk` support: the signed APK and its check (see `c_apk` in rules/c.bzl).

Actions, all on RE with the pinned SDK (toolchains//:android_build_tools, :android_platform, :jdk):
  1. manifest   rules/apk_manifest.bzl writes AndroidManifest.xml from the declaration (no action);
  2. link       `aapt2 link` against the platform android.jar (and the assets, if any) -> the base APK;
  2b. java      (java_srcs only) rules/apk_java.sh: javac of the pinned JDK against android.jar (-Werror, no processors), then the pinned d8
                (--min-api 28) -> classes.dex; (res_xml only) `aapt2 compile` of res/xml/*.xml, linked with -R;
  3. pack       rules/apk_pack.sh: the JDK's own `jar` adds classes.dex (java_srcs only) and `lib/arm64-v8a/lib<name>.so`, every entry STORED;
  4. align      `zipalign -f -P 16 4` page-aligns the stored object;
  5. sign       `apksigner sign --alignment-preserved` (it must not move what zipalign placed) with the checked-in TEST-ONLY debug key (toolchains/android_debug.keystore, public password
                `android`, its certificate digest in toolchains/android_debug.cert.sha256). Release signing does not exist
                here: the macro has no signing argument, nothing reads an environment variable, and the check refuses any
                APK whose signer is not the debug key.
`<name>_check` runs rules/apk_check.sh on the result (a build action that fails when the APK is not acceptable) and is
also a runnable command: `buck2 run //pkg:<name>_check -- OTHER.apk`.
"""

load("@gate//rules:android.bzl", "AndroidSoInfo")
load("@gate//rules:apk_manifest.bzl", "apk_manifest")

# `base`: the APK that `aapt2 link` wrote, whose manifest is the declared one. `link`: that command without its manifest and its output.
# `entries`, `classes`, `exports`: what the APK must hold, one sorted name a line.
ApkInfo = provider(fields = {
    "apk": Artifact,
    "base": Artifact,
    "classes": Artifact,
    "entries": Artifact,
    "exports": Artifact,
    "lib": str,
    "link": cmd_args,
    "manifest": Artifact,
})

_ENTRY = "ANativeActivity_onCreate"
_LIB_FIRST = "abcdefghijklmnopqrstuvwxyz"
_LIB_CHARS = "abcdefghijklmnopqrstuvwxyz0123456789_"

def _as_command(run_info):
    """One argument holding a whole command line (the scripts split it), for a tool given as RunInfo."""
    return cmd_args(run_info, delimiter = " ")

def _lib_name(ctx: AnalysisContext, file: str) -> str:
    """The name of the NativeActivity's object, which the manifest holds and Android loads."""
    name = file.removeprefix("lib").removesuffix(".so")
    if file != "lib{}.so".format(name) or name == "" or name[0] not in _LIB_FIRST or [c for c in name.elems() if c not in _LIB_CHARS]:
        fail("{}: the packaged object {!r} must be named lib<name>.so with <name> matching [a-z][a-z0-9_]*".format(ctx.label, file))
    return name

def _lines(ctx: AnalysisContext, name: str, lines: list[str]) -> Artifact:
    return ctx.actions.write(name, "".join([line + "\n" for line in sorted(lines)]))

def _apk_impl(ctx: AnalysisContext) -> list[Provider]:
    so = ctx.attrs.so[DefaultInfo].default_outputs[0]
    exports = ctx.attrs.so[AndroidSoInfo].exports
    if exports != [_ENTRY]:
        fail("{}: the shared object must export exactly {} (a NativeActivity), it exports {}".format(ctx.label, _ENTRY, exports))
    android_jar = ctx.attrs._platform[DefaultInfo].default_outputs[0].project("android-35/android.jar")
    manifest = ctx.actions.write("AndroidManifest.xml", apk_manifest(ctx.attrs, _lib_name(ctx, so.basename)))

    base = ctx.actions.declare_output("base.apk")
    link = cmd_args(ctx.attrs._aapt2[RunInfo], "link", "-I", android_jar)
    if ctx.attrs.assets:
        assets = ctx.actions.copied_dir("assets", {name: src for name, src in zip(ctx.attrs.asset_names, ctx.attrs.assets)})
        link.add("-A", assets)
    if ctx.attrs.res_xml:
        res = ctx.actions.copied_dir("res", {"xml/" + name: src for name, src in zip(ctx.attrs.res_xml_names, ctx.attrs.res_xml)})
        compiled = ctx.actions.declare_output("res.zip")
        ctx.actions.run(
            cmd_args(ctx.attrs._aapt2[RunInfo], "compile", "--dir", res, "-o", compiled.as_output()),
            category = "apk_res",
            identifier = ctx.label.name,
        )
        link.add("-R", compiled)
    ctx.actions.run(cmd_args(link, "--manifest", manifest, "-o", base.as_output()), category = "apk_link", identifier = ctx.label.name)

    dex = None
    if ctx.attrs.java_srcs:
        dex = ctx.actions.declare_output("classes.dex")
        ctx.actions.run(
            cmd_args(
                "bash",
                ctx.attrs._java,
                _as_command(ctx.attrs._javac[RunInfo]),
                _as_command(ctx.attrs._d8[RunInfo]),
                android_jar,
                "28",
                " ".join(ctx.attrs.java_packages),
                dex.as_output(),
                ctx.attrs.java_srcs,
            ),
            category = "apk_java",
            identifier = ctx.label.name,
        )

    packed = ctx.actions.declare_output("packed.apk")
    ctx.actions.run(
        cmd_args("bash", ctx.attrs._pack, _as_command(ctx.attrs._jar[RunInfo]), base, so, packed.as_output(), [dex] if dex else []),
        category = "apk_pack",
        identifier = ctx.label.name,
    )

    aligned = ctx.actions.declare_output("aligned.apk")
    ctx.actions.run(
        cmd_args(ctx.attrs._zipalign[RunInfo], "-f", "-P", "16", "4", packed, aligned.as_output()),
        category = "apk_align",
        identifier = ctx.label.name,
    )

    out = ctx.actions.declare_output(ctx.attrs.apk_name)
    ctx.actions.run(
        cmd_args(
            ctx.attrs._apksigner[RunInfo],
            "sign",
            "--ks", ctx.attrs._keystore,
            "--ks-pass", "pass:android",
            "--ks-key-alias", "androiddebugkey",
            "--key-pass", "pass:android",
            "--min-sdk-version", "28",
            "--alignment-preserved", "true",
            "--v1-signing-enabled", "false",
            "--v2-signing-enabled", "true",
            "--v3-signing-enabled", "true",
            "--v4-signing-enabled", "false",
            "--out", out.as_output(),
            aligned,
        ),
        category = "apk_sign",
        identifier = ctx.label.name,
    )
    entries = ["AndroidManifest.xml", "resources.arsc", "lib/arm64-v8a/" + so.basename] + ["assets/" + name for name in ctx.attrs.asset_names] + \
              ["res/xml/" + name for name in ctx.attrs.res_xml_names] + (["classes.dex"] if dex else [])
    return [
        DefaultInfo(default_output = out),
        ApkInfo(
            apk = out,
            base = base,
            classes = _lines(ctx, "classes.txt", ctx.attrs.java_classes),
            entries = _lines(ctx, "entries.txt", entries),
            exports = _lines(ctx, "exports.txt", exports),
            lib = so.basename,
            link = link,
            manifest = manifest,
        ),
    ]

apk = rule(
    impl = _apk_impl,
    attrs = {
        "apk_name": attrs.string(),
        "application_class": attrs.string(default = ""),
        "asset_names": attrs.list(attrs.string(), default = []),
        "assets": attrs.list(attrs.source(), default = []),
        "categories": attrs.list(attrs.string(), default = []),
        "exclude_from_recents": attrs.bool(default = False),
        "java_classes": attrs.list(attrs.string(), default = []),
        "java_packages": attrs.list(attrs.string(), default = []),
        "java_srcs": attrs.list(attrs.source(), default = []),
        "label": attrs.string(),
        "launch_mode": attrs.string(default = ""),
        "lock_task_mode": attrs.string(default = ""),
        "orientation": attrs.string(),
        "package": attrs.string(),
        "permissions": attrs.list(attrs.string(), default = []),
        "receivers": attrs.list(attrs.dict(attrs.string(), attrs.any()), default = []),
        "res_xml": attrs.list(attrs.source(), default = []),
        "res_xml_names": attrs.list(attrs.string(), default = []),
        "so": attrs.dep(providers = [AndroidSoInfo]),
        "soft_input_mode": attrs.string(default = ""),
        "version_code": attrs.int(),
        "version_name": attrs.string(),
        "_aapt2": attrs.exec_dep(default = "toolchains//:aapt2", providers = [RunInfo]),
        "_apksigner": attrs.exec_dep(default = "toolchains//:apksigner", providers = [RunInfo]),
        "_d8": attrs.exec_dep(default = "toolchains//:d8", providers = [RunInfo]),
        "_jar": attrs.exec_dep(default = "toolchains//:jar", providers = [RunInfo]),
        "_java": attrs.source(default = "gate//rules:apk_java.sh"),
        "_javac": attrs.exec_dep(default = "toolchains//:javac", providers = [RunInfo]),
        "_keystore": attrs.source(default = "toolchains//:android_debug.keystore"),
        "_pack": attrs.source(default = "gate//rules:apk_pack.sh"),
        "_platform": attrs.exec_dep(default = "toolchains//:android_platform"),
        "_zipalign": attrs.exec_dep(default = "toolchains//:zipalign"),
    },
)

def _check_command(ctx: AnalysisContext) -> cmd_args:
    """rules/apk_check.sh with the declaration of `apk` and the pinned tools; what is left to add is the APK (and the output)."""
    info = ctx.attrs.apk[ApkInfo]
    command = cmd_args("bash", ctx.attrs._check, "--lib", info.lib, "--declared", info.base, "--entries", info.entries, "--classes", info.classes)
    command.add("--exports", info.exports, "--cert", ctx.attrs._cert, "--elf-check", ctx.attrs._elf_check)
    for name, tool in [("readelf", ctx.attrs._readelf), ("nm", ctx.attrs._nm), ("dexdump", ctx.attrs._dexdump), ("zipalign", ctx.attrs._zipalign), ("apksigner", ctx.attrs._apksigner), ("aapt2", ctx.attrs._aapt2)]:
        command.add("--" + name, _as_command(tool[RunInfo]))
    return command

def _check_impl(ctx: AnalysisContext) -> list[Provider]:
    command = _check_command(ctx)
    out = ctx.actions.declare_output("check.txt")
    ctx.actions.run(cmd_args(command, ctx.attrs.apk[ApkInfo].apk, out.as_output()), category = "apk_check", identifier = ctx.label.name)
    return [DefaultInfo(default_output = out, sub_targets = {"run": [DefaultInfo(), RunInfo(args = command)]})]

_CHECK_ATTRS = {
    "apk": attrs.dep(providers = [ApkInfo]),
    "_aapt2": attrs.exec_dep(default = "toolchains//:aapt2", providers = [RunInfo]),
    "_apksigner": attrs.exec_dep(default = "toolchains//:apksigner", providers = [RunInfo]),
    "_cert": attrs.source(default = "toolchains//:android_debug.cert.sha256"),
    "_check": attrs.source(default = "gate//rules:apk_check.sh"),
    "_dexdump": attrs.exec_dep(default = "toolchains//:dexdump", providers = [RunInfo]),
    "_elf_check": attrs.source(default = "gate//rules:elf_check.sh"),
    "_nm": attrs.exec_dep(default = "toolchains//:ndk-llvm-nm", providers = [RunInfo]),
    "_readelf": attrs.exec_dep(default = "toolchains//:ndk-llvm-readelf", providers = [RunInfo]),
    "_zipalign": attrs.exec_dep(default = "toolchains//:zipalign", providers = [RunInfo]),
}

apk_check = rule(
    impl = _check_impl,
    attrs = _CHECK_ATTRS,
)

def _lab_impl(ctx: AnalysisContext) -> list[Provider]:
    """Test tooling (selftest/android.sh): reads the APK of `apk` back (`readback`: lines that aapt2 must print), breaks it in each way of
    apk_lab.sh inside one RE action, and demands that apk_check.sh refuses each."""
    info = ctx.attrs.apk[ApkInfo]
    out = ctx.actions.declare_output("lab.txt")
    ctx.actions.run(
        cmd_args(
            "bash",
            ctx.attrs._lab,
            "--apk", info.apk,
            "--lib", info.lib,
            "--manifest", info.manifest,
            "--classes", info.classes,
            "--wide", ctx.attrs.wide[DefaultInfo].default_outputs[0],
            "--readback", ctx.actions.write("readback.txt", ctx.attrs.readback),
            "--keystore", ctx.attrs._keystore,
            "--link", cmd_args(info.link, delimiter = " "),
            "--jar", _as_command(ctx.attrs._jar[RunInfo]),
            "--keytool", _as_command(ctx.attrs._keytool[RunInfo]),
            "--aapt2", _as_command(ctx.attrs._aapt2[RunInfo]),
            "--apksigner", _as_command(ctx.attrs._apksigner[RunInfo]),
            "--zipalign", _as_command(ctx.attrs._zipalign[RunInfo]),
            out.as_output(),
            _check_command(ctx),
        ),
        category = "apk_lab",
        identifier = ctx.label.name,
    )
    return [DefaultInfo(default_output = out)]

apk_lab = rule(
    impl = _lab_impl,
    attrs = _CHECK_ATTRS | {
        "readback": attrs.list(attrs.string()),
        "wide": attrs.dep(providers = [AndroidSoInfo]),
        "_jar": attrs.exec_dep(default = "toolchains//:jar", providers = [RunInfo]),
        "_keystore": attrs.source(default = "toolchains//:android_debug.keystore"),
        "_keytool": attrs.exec_dep(default = "toolchains//:keytool", providers = [RunInfo]),
        "_lab": attrs.source(default = "gate//rules:apk_lab.sh"),
    },
)
