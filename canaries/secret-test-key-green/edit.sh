set -eu
# #215 green control: a test key fixture under the declared test-key marker, the layout of the gate's own test PKI
# (third_party/tls_peer/pki/*.key.pem). The block is made here, from a hash: it is not a key.
python3 - <<'PY'
import base64
import hashlib

label = "PRIVATE" + " KEY"
body = base64.b64encode(b"".join(hashlib.sha256(b"c-rigor-gate canary 215 green %d" % i).digest() for i in range(4)))
lines = [body[i:i + 64].decode("ascii") for i in range(0, len(body), 64)]
with open("core/peer.key.pem", "w", encoding="ascii") as handle:
    handle.write("# THROWAWAY TEST KEY (c-rigor-gate #215). Public test data, never a secret, never reuse.\n")
    handle.write("\n".join(["-----BEGIN %s-----" % label] + lines + ["-----END %s-----" % label]) + "\n")
PY
grep -q 'BEGIN PRIVATE KEY' core/peer.key.pem
