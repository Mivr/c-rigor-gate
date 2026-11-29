set -eu
# #215: a source string with a bearer token. The token is made here, from a hash: high entropy, never a credential.
python3 - <<'PY'
import base64
import hashlib

token = base64.urlsafe_b64encode(hashlib.sha256(b"c-rigor-gate canary 215: not a credential").digest())
token = token.decode("ascii").rstrip("=")
scheme = "Bea" + "rer"
with open("util/util.c", "a", encoding="ascii") as handle:
    handle.write('\nconst char *util_auth_header(void);\nconst char *util_auth_header(void) {\n'
                 '    return "Authorization: %s %s";\n}\n' % (scheme, token))
PY
grep -q 'Authorization: Bearer ' util/util.c
