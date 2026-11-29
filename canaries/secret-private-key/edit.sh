set -eu
# #215: a configuration example that carries a PEM private key. The block is made here, from a hash: it is not a
# key, but its BEGIN line is the one a real key has, and no test-key marker is above it.
python3 - <<'PY'
import base64
import hashlib

label = "PRIVATE" + " KEY"
body = base64.b64encode(b"".join(hashlib.sha256(b"c-rigor-gate canary 215 %d" % i).digest() for i in range(4)))
lines = [body[i:i + 64].decode("ascii") for i in range(0, len(body), 64)]
pem = "\n".join(["-----BEGIN %s-----" % label] + lines + ["-----END %s-----" % label])
with open("core/server.example.toml", "w", encoding="ascii") as handle:
    handle.write('# Example server configuration: copy it and fill in your own values.\n'
                 '[tls]\ncertificate = "server.crt.pem"\nkey = """\n%s\n"""\n' % pem)
PY
grep -q 'BEGIN PRIVATE KEY' core/server.example.toml
