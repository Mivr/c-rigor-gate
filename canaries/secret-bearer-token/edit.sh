set -eu -o pipefail
# #215: a source string with a bearer token. The token is made here, from a hash: high entropy, never a credential.
token=$(printf 'c-rigor-gate canary 215: not a credential' | sha256sum | cut -c1-64 | tr a-f A-F | basenc --base16 -d | basenc --base64url | tr -d =)
[ "${#token}" = 43 ]
scheme=Bea
scheme=${scheme}rer
cat >> util/util.c <<EOF

const char *util_auth_header(void);
const char *util_auth_header(void) {
    return "Authorization: $scheme $token";
}
EOF
grep -q 'Authorization: Bearer ' util/util.c
