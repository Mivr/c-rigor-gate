set -eu -o pipefail
# #215: a configuration example that carries a PEM private key. The block is made here, from a hash: it is not a
# key, but its BEGIN line is the one a real key has, and no test-key marker is above it.
label=PRIVATE
label="$label KEY"
body=$(for i in 0 1 2 3; do printf 'c-rigor-gate canary 215 %d' "$i" | sha256sum | cut -c1-64; done | tr -d '\n' | tr a-f A-F | basenc --base16 -d | base64 -w 64)
[ "${#body}" = 174 ]
cat > core/server.example.toml <<EOF
# Example server configuration: copy it and fill in your own values.
[tls]
certificate = "server.crt.pem"
key = """
-----BEGIN $label-----
$body
-----END $label-----
"""
EOF
grep -q 'BEGIN PRIVATE KEY' core/server.example.toml
