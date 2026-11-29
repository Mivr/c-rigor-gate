"""The forbidden-pattern table. This is the ONLY place patterns are defined.

Every pattern is case-sensitive and is searched for in each ADDED line of any file type.
Each id needs a red sample in tests/test_suppressions.py (a test checks the two agree).
"""

import math
import re
from dataclasses import dataclass


@dataclass(frozen=True)
class ForbiddenPattern:
    pattern_id: str
    regex: re.Pattern
    exempt_name_suffix: str = ""  # files whose name ends with this are exempt ("" = none)
    secret: bool = False          # a credential: the test-key marker accepts the hit (see below)
    random_group: str = ""        # this regex group must look random (`looks_random`) for a hit


# Attributes that switch off optimisation, instrumentation or sanitizers. Used inside
# `__attribute__((...))` lists (any position) and C23/C++ `[[...]]` lists.
_SWITCH_OFF_ATTRIBUTES = (r"(optnone|no_instrument_function|no_profile_instrument_function"
                          r"|disable_sanitizer_instrumentation|no_sanitize)")

# Key formats that a provider documents by their fixed prefix: AWS access key ids, GitHub, GitLab, Slack and npm
# tokens, Google API keys, Stripe live keys, Anthropic and OpenAI project keys, Azure storage account keys.
_CLOUD_KEYS = (r"\b(?:AKIA|ASIA|ABIA|ACCA)[0-9A-Z]{16}\b"
               r"|\bgh[pousr]_[A-Za-z0-9]{36,}"
               r"|\bgithub_pat_[A-Za-z0-9_]{22,}"
               r"|\bglpat-[A-Za-z0-9_-]{20,}"
               r"|\bxox[abposr]-[A-Za-z0-9-]{10,}"
               r"|\bnpm_[A-Za-z0-9]{36,}"
               r"|\bAIza[0-9A-Za-z_-]{35}"
               r"|\b[rs]k_live_[0-9A-Za-z]{24,}"
               r"|\bsk-(?:ant|proj)-[A-Za-z0-9_-]{20,}"
               r"|AccountKey=[A-Za-z0-9+/]{40,}={0,2}")

# A name that ends in password or passwd, given a literal value: quoted (`password = "<V>"`, `"password": "<V>"`,
# `db_password := '<V>'`, `char password[] = "<V>"`), a `#define`, or an unquoted shell or env assignment
# (`DB_PASSWORD=<V>`). A value that starts like a placeholder or an expansion (`$ < { % * . (`) is not a literal,
# which is why these examples, and the ones in the docs, say `<V>`.
_PASSWORD_NAME = r"(?:[Pp]ass(?:word|wd)|PASS(?:WORD|WD))"
_PASSWORD_VALUE = r"[^\"'\s$<{%*.(][^\"'\s]*"
_PASSWORD_ASSIGNMENTS = (_PASSWORD_NAME + r"(?:\[\w*\])?[\"']?\s*(?:=>|:=|[:=])\s*[\"']" + _PASSWORD_VALUE + r"[\"']"
                         r"|#\s*define\s+\w*" + _PASSWORD_NAME + r"\s+\"" + _PASSWORD_VALUE + r"\""
                         r"|^\s*(?:export\s+)?[A-Z0-9_]*PASS(?:WORD|WD)=" + _PASSWORD_VALUE + r"\s*$")

FORBIDDEN_PATTERNS = (
    ForbiddenPattern("pragma-diagnostic",
                     re.compile(r"#\s*pragma\s+(clang|GCC)\s+(diagnostic|optimize|system_header)")),
    ForbiddenPattern("pragma-operator", re.compile(r"_Pragma\s*\(")),
    ForbiddenPattern("nolint", re.compile(r"NOLINT")),
    ForbiddenPattern("wno-flag", re.compile(r"-Wno-")),
    # `-w` as a flag: not glued to a word or another dash before it (so not "re-write", "--w").
    ForbiddenPattern("w-flag", re.compile(r"(?<![\w-])-w\b")),
    ForbiddenPattern("no-sanitize", re.compile(r"no_sanitize")),
    ForbiddenPattern("attribute-optnone",
                     re.compile(r"__attribute__\s*\(\(.*\b_{0,2}" + _SWITCH_OFF_ATTRIBUTES + r"_{0,2}\b")),
    ForbiddenPattern("attribute-bracket",
                     re.compile(r"\[\[.*\b_{0,2}" + _SWITCH_OFF_ATTRIBUTES + r"_{0,2}\b")),
    # Trigraphs are honoured under -std=c17: "??=pragma" is a "#pragma".
    ForbiddenPattern("trigraph", re.compile(r"\?\?[=/'()!<>-]")),
    ForbiddenPattern("line-directive", re.compile(r"#\s*line\b")),
    ForbiddenPattern("define-ndebug-assert", re.compile(r"#\s*(define|undef)\s+(assert|NDEBUG)\b")),
    ForbiddenPattern("sanitize-address-macro", re.compile(r"__SANITIZE_ADDRESS__")),
    ForbiddenPattern("has-feature-sanitizer", re.compile(r"__has_feature\s*\(\s*\w*sanitizer")),
    ForbiddenPattern("getenv-gate", re.compile(r'getenv\s*\(\s*"(CI|GATE|RIGOR|BUCK|TEST)')),
    ForbiddenPattern("llvm-profile", re.compile(r"LLVM_PROFILE|__llvm_profile")),
    ForbiddenPattern("fuzzer-entry", re.compile(r"LLVMFuzzer"), exempt_name_suffix="_fuzz.c"),
    ForbiddenPattern("fno-sanitize", re.compile(r"-fno-sanitize")),
    ForbiddenPattern("sanitizer-options", re.compile(r"[A-Z]+SAN_OPTIONS")),
    # Secrets (#215, SEC-09: CWE-798, CWE-259, CWE-321). A hit of one of these is accepted when the line itself or the
    # line directly above it holds TEST_KEY_MARKER: that is how a test fixture declares a throwaway key.
    ForbiddenPattern("private-key", re.compile(r"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----"
                                               r"|PuTTY-User-Key-File-\d+:"), secret=True),
    ForbiddenPattern("bearer-token", re.compile(r"\b(?:Bearer|bearer|BEARER)\s+(?P<token>[A-Za-z0-9._~+/-]{20,}=*)"),
                     secret=True, random_group="token"),
    ForbiddenPattern("cloud-api-key", re.compile(_CLOUD_KEYS), secret=True),
    ForbiddenPattern("password-assignment", re.compile(_PASSWORD_ASSIGNMENTS), secret=True),
)

# File names that look like build products; adding or changing one is always a finding.
BINARY_ARTIFACT_SUFFIXES = (".o", ".a", ".so", ".profdata", ".profraw")


def _basename(path_text):
    return path_text.rsplit("/", 1)[-1]


# The declared test-key marker (#215). It is the comment every key of the gate's own test PKI already carries
# (`third_party/tls_peer/pki/*.key.pem`, docs/third-party.md "The test PKI").
TEST_KEY_MARKER = "THROWAWAY TEST KEY"

# What `looks_random` asks of a token: at least this many characters and this Shannon entropy in bits per
# character. A token of hex digits only has at most 4 bits per character, so it has its own, lower bar.
RANDOM_MIN_LENGTH = 20
RANDOM_MIN_ENTROPY = 3.5
RANDOM_MIN_ENTROPY_HEX = 3.0
_HEX = re.compile(r"[0-9A-Fa-f]+")


def shannon_entropy(text):
    """Bits per character of the character distribution of `text` (0.0 for empty text)."""
    if not text:
        return 0.0
    counts = {}
    for char in text:
        counts[char] = counts.get(char, 0) + 1
    size = len(text)
    return -sum(count / size * math.log2(count / size) for count in counts.values())


def looks_random(token):
    """Is `token` long and varied enough to be a generated credential rather than a word or a placeholder?"""
    if len(token) < RANDOM_MIN_LENGTH:
        return False
    floor = RANDOM_MIN_ENTROPY_HEX if _HEX.fullmatch(token) else RANDOM_MIN_ENTROPY
    return shannon_entropy(token) >= floor


def _hits(pattern, line_text):
    if not pattern.random_group:
        return pattern.regex.search(line_text) is not None
    return any(looks_random(match.group(pattern.random_group)) for match in pattern.regex.finditer(line_text))


def is_secret_pattern(pattern_id):
    return any(p.secret for p in FORBIDDEN_PATTERNS if p.pattern_id == pattern_id)


def matching_pattern_ids(path_text, line_text, line_above=""):
    """Ids of every forbidden pattern found in one line of the file `path_text`.

    `line_above` is the text of the line directly above it in the same file ("" for the first line). A secret
    pattern's hit is dropped when TEST_KEY_MARKER is on the line or on the line above.
    """
    name = _basename(path_text)
    marked = TEST_KEY_MARKER in line_text or TEST_KEY_MARKER in line_above
    found = []
    for pattern in FORBIDDEN_PATTERNS:
        if pattern.exempt_name_suffix and name.endswith(pattern.exempt_name_suffix):
            continue
        if pattern.secret and marked:
            continue
        if _hits(pattern, line_text):
            found.append(pattern.pattern_id)
    return found


def is_binary_artifact_name(path_text):
    return _basename(path_text).endswith(BINARY_ARTIFACT_SUFFIXES)
