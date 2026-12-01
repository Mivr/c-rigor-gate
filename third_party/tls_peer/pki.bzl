"""The test PKI of the TLS test peer as one generated C header (see embed_pki.sh)."""

def _impl(ctx: AnalysisContext) -> list[Provider]:
    out = ctx.actions.declare_output("tls_peer_pki.h")
    ctx.actions.run(cmd_args("bash", ctx.attrs._script, out.as_output(), ctx.attrs.pems), category = "tls_peer_pki")
    return [DefaultInfo(default_output = out)]

tls_peer_pki = rule(
    impl = _impl,
    attrs = {
        "pems": attrs.list(attrs.source()),
        "_script": attrs.source(default = "gate//third_party/tls_peer:embed_pki.sh"),
    },
)
