set -eu -o pipefail
# #215 green control: a test key fixture under the declared test-key marker, the layout of the gate's own test PKI
# (third_party/tls_peer/pki/*.key.pem). The block is made here, from a hash: it is not a key.
label=PRIVATE
label="$label KEY"
body=$(for i in 0 1 2 3; do printf 'c-rigor-gate canary 215 green %d' "$i" | sha256sum | cut -c1-64; done | tr -d '\n' | tr a-f A-F | basenc --base16 -d | base64 -w 64)
[ "${#body}" = 174 ]
cat > core/peer.key.pem <<EOF
# THROWAWAY TEST KEY (c-rigor-gate #215). Public test data, never a secret, never reuse.
-----BEGIN $label-----
$body
-----END $label-----
EOF
grep -q 'BEGIN PRIVATE KEY' core/peer.key.pem
