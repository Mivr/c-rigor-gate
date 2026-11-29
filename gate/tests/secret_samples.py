"""Secret-shaped sample text for the pattern tests (#215), made when the tests run.

Nothing here is a credential. The random parts come from a seeded generator, and every sample is put together
from pieces, so this file holds no key, token or password that a scanner (this gate's or anyone's) could see.
"""

import random
import string

_RNG = random.Random(215)
ALNUM = string.ascii_letters + string.digits
UPPER_DIGITS = string.ascii_uppercase + string.digits
URLSAFE = ALNUM + "-_"
HEX_DIGITS = "0123456789abcdef"


def fake(alphabet, size):
    """`size` characters drawn from `alphabet` by the seeded generator."""
    return "".join(_RNG.choice(alphabet) for _ in range(size))


def pem_begin(label):
    return "-" * 5 + "BEGIN " + label + "-" * 5


def pem_end(label):
    return "-" * 5 + "END " + label + "-" * 5


def word(*parts):
    """Join pieces, so the joined word never appears in this file."""
    return "".join(parts)


def random_tokens(alphabet, size, count, seed):
    """`count` tokens of `size` characters from `alphabet`, from a generator seeded with `seed` alone (#318)."""
    rng = random.Random(seed)
    return ["".join(rng.choices(alphabet, k=size)) for _ in range(count)]


PASSWORD = word("pass", "word")
TOKEN = fake(URLSAFE, 40)

RED = {
    "private-key": [pem_begin("PRIVATE KEY"), pem_begin("RSA PRIVATE KEY"), pem_begin("EC PRIVATE KEY"),
                    pem_begin("DSA PRIVATE KEY"), pem_begin("OPENSSH PRIVATE KEY"),
                    pem_begin("ENCRYPTED PRIVATE KEY"), pem_begin("PGP PRIVATE KEY BLOCK"),
                    '"private_key": "%s\\n%s\\n"' % (pem_begin("PRIVATE KEY"), fake(ALNUM, 64)),
                    'key = """' + pem_begin("PRIVATE KEY"),
                    word("PuTTY-User-", "Key-File-3: ssh-ed25519")],
    "bearer-token": ["Authorization: " + word("Bea", "rer ") + TOKEN,
                     'curl -H "Authorization: %s%s" https://example.invalid' % (word("Bea", "rer "), fake(URLSAFE, 64)),
                     'static const char auth[] = "%s%s";' % (word("bea", "rer "), fake(ALNUM, 32)),
                     word("BEA", "RER ") + fake(ALNUM, 20),
                     word("Bea", "rer\t") + fake("0123456789abcdef", 40),
                     word("Bea", "rer ") + "%s.%s.%s" % (fake(URLSAFE, 36), fake(URLSAFE, 60), fake(URLSAFE, 43)),
                     word("Bea", "rer ") + fake(ALNUM + "+/", 30) + "=="],
    "cloud-api-key": [word("AK", "IA") + fake(UPPER_DIGITS, 16), word("AS", "IA") + fake(UPPER_DIGITS, 16),
                      'aws_access_key_id = "%s"' % (word("AK", "IA") + fake(UPPER_DIGITS, 16)),
                      word("gh", "p_") + fake(ALNUM, 36), word("gh", "s_") + fake(ALNUM, 36),
                      word("github", "_pat_") + fake(ALNUM + "_", 82), word("gl", "pat-") + fake(URLSAFE, 20),
                      word("xo", "xb-") + fake(string.digits, 12) + "-" + fake(ALNUM, 24),
                      word("np", "m_") + fake(ALNUM, 36), word("AI", "za") + fake(URLSAFE, 35),
                      word("sk", "_live_") + fake(ALNUM, 24), word("rk", "_live_") + fake(ALNUM, 32),
                      word("sk-", "ant-") + fake(URLSAFE, 40), word("sk-", "proj-") + fake(URLSAFE, 40),
                      "DefaultEndpointsProtocol=https;AccountName=x;" + word("Account", "Key=")
                      + fake(ALNUM + "+/", 86) + "=="],
    "password-assignment": ['db_%s = "%s"' % (PASSWORD, fake(ALNUM, 12)),
                            '"%s": "%s"' % (PASSWORD, fake(ALNUM, 12)),
                            "%s: '%s'" % (PASSWORD.capitalize(), fake(ALNUM, 8)),
                            '%s := "%s"' % (PASSWORD, fake(ALNUM, 10)),
                            "%s => '%s'," % (PASSWORD, fake(ALNUM, 10)),
                            'static const char %s[] = "%s";' % (PASSWORD, fake(ALNUM, 9)),
                            'admin_%s = "%s"' % (word("pass", "wd"), fake(ALNUM, 9)),
                            '#define ADMIN_%s "%s"' % (PASSWORD.upper(), fake(ALNUM, 9)),
                            "DB_%s=%s" % (PASSWORD.upper(), fake(ALNUM, 12)),
                            "export ROOT_%s=%s" % (word("PASS", "WD"), fake(ALNUM, 12))],
}

GREEN = [
    pem_begin("CERTIFICATE"), pem_begin("PUBLIC KEY"), pem_begin("RSA PUBLIC KEY"), pem_end("CERTIFICATE"),
    "PRIVATE KEY", "BEGIN PRIVATE KEY", "-- BEGIN PRIVATE KEY --",
    "Authorization: " + word("Bea", "rer ") + "<token>", word("Bea", "rer ") + "${TOKEN}",
    word("Bea", "rer ") + "x" * 24, word("Bea", "rer ") + "0" * 32, word("Bea", "rer ") + "deadbeef" * 4,
    word("Bea", "rer ") + fake(URLSAFE, 19), word("bea", "rer ") + "tokens are checked",
    word("Bea", "rer ") + "tokentokentokentokentoken", "the bearer of a 20-character-long-word",
    word("AK", "IA") + "1234", word("AK", "IA") + fake(UPPER_DIGITS, 15), word("gh", "p_") + fake(ALNUM, 20),
    word("xo", "xb-") + "123", word("sk", "_test_") + fake(ALNUM, 24), word("sk-", "ant-") + "short",
    word("Account", "Key=") + "<key>",
    '%s = ""' % PASSWORD, '%s = "<your %s>"' % (PASSWORD, PASSWORD), '%s = "${DB_PASS}"' % PASSWORD,
    "%s = get_%s()" % (PASSWORD, PASSWORD), "if (%s == NULL)" % PASSWORD, "%s_len = 8" % PASSWORD,
    '%s_hash = "%s"' % (PASSWORD, fake(ALNUM, 12)), '%s = "*****"' % PASSWORD, "%s: str" % PASSWORD,
    'printf("%s: %%s\\n", name);' % PASSWORD.capitalize(), 'puts("Enter %s: ");' % PASSWORD,
    "DB_%s=$1" % PASSWORD.upper(), 'export %s="$X"' % PASSWORD.upper(), "%s = %s" % (PASSWORD, PASSWORD),
    'char *%s = argv[1];' % PASSWORD,
]

# Placeholders that stand where a token goes (#318): none of them is a `bearer-token` hit.
PLACEHOLDERS = [
    "your-access-token-goes-here", "insert_token_here", "your-api-key-here", "paste-your-token-here",
    "replace-with-your-token", "insert-access-token-here", "your-jwt-token-goes-here", "the-secret-token-value",
    "example-bearer-token-value", "dummy-token-for-local-testing", "placeholder-access-token",
    "your_personal_access_token", "put-your-oauth-token-here", "enter-your-client-secret", "fake-token-for-tests",
    "sample-access-token-value", "your-generated-api-token", "copy-the-token-here", "insert-your-real-token-here",
    "access-token-goes-here", "replace_this_with_your_token", "your-long-lived-access-token",
]
