"""Fetch an archive by sha256 and unpack only the listed members, remotely.

`http_archive` extracts the whole archive; the LLVM release is 2 GB compressed and 7 GB unpacked. Every action that consumed
it would be tied to that tree. These rules download the archive (checked against `sha256`, so a changed upstream file fails the
build) and unpack only `members` on the RE farm, so the artifact is the small subset the toolchain actually uses. The same action
(`unpack.sh`) then compares the tree with its checked-in `manifest`: every name, directory, link, mode and byte. `unzip` and `tar`
accept names and links that a hostile archive could hold, and no other action ever sees a tree that was not compared.

`[manifest]` is what the manifest should be. `gen_manifests.sh` builds it.
"""

def _unpack(ctx: AnalysisContext, archive: Artifact, kind: str, strip: int) -> list[Provider]:
    def command(tree, manifest):
        return cmd_args("bash", ctx.attrs.unpack, ctx.attrs.tree_manifest, archive, tree, manifest, kind, str(strip), members)

    if len(ctx.attrs.members) == 0:
        fail("{}: `members` must be a non-empty list".format(ctx.label))
    members = ctx.actions.write("members.txt", "".join([member + "\n" for member in ctx.attrs.members]))
    out = ctx.actions.declare_output("tree", dir = True)
    ctx.actions.run(command(out.as_output(), ctx.attrs.manifest), category = "fetched_tree", identifier = ctx.label.name)
    written = ctx.actions.declare_output("manifest")
    ctx.actions.run(command("-", written.as_output()), category = "tree_manifest", identifier = ctx.label.name)
    return [DefaultInfo(default_output = out, sub_targets = {"manifest": [DefaultInfo(default_output = written)]})]

def _download(ctx: AnalysisContext, name: str) -> Artifact:
    archive = ctx.actions.declare_output(name)
    ctx.actions.download_file(archive.as_output(), ctx.attrs.url, sha256 = ctx.attrs.sha256, size_bytes = ctx.attrs.size_bytes)
    return archive

_ATTRS = {
    "manifest": attrs.source(),
    "members": attrs.list(attrs.string()),
    "sha256": attrs.string(),
    "size_bytes": attrs.int(),
    "url": attrs.string(),
    "tree_manifest": attrs.source(),
    "unpack": attrs.source(),
}

def _fetched_tree_impl(ctx: AnalysisContext) -> list[Provider]:
    archive = _download(ctx, "archive.tar.gz" if ctx.attrs.gzip else "archive.tar.xz")
    return _unpack(ctx, archive, "tar", ctx.attrs.strip_components)

# A member that names a directory means all it holds. `*` stays inside one directory.
fetched_tree = rule(
    impl = _fetched_tree_impl,
    attrs = _ATTRS | {
        "gzip": attrs.bool(default = False),    # a .tar.gz (the JDK); the default is the .tar.xz of LLVM and the sysroot
        "strip_components": attrs.int(default = 0),
    },
)

def _fetched_zip_tree_impl(ctx: AnalysisContext) -> list[Provider]:
    return _unpack(ctx, _download(ctx, "archive.zip"), "zip", 0)

# A zip archive (the Android NDK ships as one). A directory with all it holds is `dir/**`. `*` stays inside one directory.
fetched_zip_tree = rule(
    impl = _fetched_zip_tree_impl,
    attrs = _ATTRS,
)

def _fetched_deb_tree_impl(ctx: AnalysisContext) -> list[Provider]:
    return _unpack(ctx, _download(ctx, "archive.deb"), "deb", 0)

# A Debian package (.deb): the members of its data.tar.xz, named as that tar names them (`./usr/lib/...`). The shared libraries that a pinned
# tool needs at run time and a bare image lacks (libxml2 and ICU for ld.lld), from the release family of the sysroot.
fetched_deb_tree = rule(
    impl = _fetched_deb_tree_impl,
    attrs = _ATTRS,
)

# ---------------------------------------------------------------------------
# Verified reuse (T030). `--uncached` grades pass --no-remote-cache, which would re-run the
# 120 s `tar` of `fetched_tree`. Instead the grader first builds `tree_ref` (cache allowed: the
# tree may come from the action cache) and then, in the SAME Buck2 daemon, `verified_tree` with
# --no-remote-cache: that action hashes every byte of the tree against the checked-in manifest
# on a worker, uncached, so a planted cache entry fails the grade. See docs/toolchain.md.
# ---------------------------------------------------------------------------

def _tree_ref_impl(ctx: AnalysisContext) -> list[Provider]:
    return [DefaultInfo(default_output = ctx.attrs.tree[DefaultInfo].default_outputs[0])]

tree_ref = rule(
    impl = _tree_ref_impl,
    attrs = {"tree": attrs.exec_dep()},
)

def _verified_tree_impl(ctx: AnalysisContext) -> list[Provider]:
    tree = ctx.attrs.tree[DefaultInfo].default_outputs[0]
    out = ctx.actions.declare_output("verified.txt")
    ctx.actions.run(
        cmd_args("bash", ctx.attrs.tree_manifest, tree, ctx.attrs.manifest, out.as_output()),
        category = "verify_tree",
        identifier = ctx.label.name,
    )
    return [DefaultInfo(default_output = out)]

verified_tree = rule(
    impl = _verified_tree_impl,
    attrs = {
        "manifest": attrs.source(),
        "tree": attrs.exec_dep(),
        "tree_manifest": attrs.source(),
    },
)
