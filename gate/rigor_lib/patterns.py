"""The forbidden-pattern table. This is the ONLY place patterns are defined.

Every pattern is case-sensitive and is searched for in each ADDED line of any file type.
Each id needs a red sample in tests/test_suppressions.py (a test checks the two agree).
"""

import collections
import functools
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
    skip_own_name: bool = False   # a match that assigns a name its own name (`_assigns_own_name`) is no hit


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
# which is why these examples, and the ones in the docs, say `<V>`. The groups `name<N>` and `value<N>` of each form
# are read by `_assigns_own_name` (#318).
_PASSWORD_NAME = r"(?:[Pp]ass(?:word|wd)|PASS(?:WORD|WD))"
_PASSWORD_VALUE = r"[^\"'\s$<{%*.(][^\"'\s]*"
_PASSWORD_ASSIGNMENTS = (r"(?P<name1>" + _PASSWORD_NAME + r")(?:\[\w*\])?[\"']?\s*(?:=>|:=|[:=])\s*[\"']"
                         r"(?P<value1>" + _PASSWORD_VALUE + r")[\"']"
                         r"|#\s*define\s+(?P<name2>\w*" + _PASSWORD_NAME + r")\s+\""
                         r"(?P<value2>" + _PASSWORD_VALUE + r")\""
                         r"|^\s*(?:export\s+)?(?P<name3>[A-Z0-9_]*PASS(?:WORD|WD))=(?P<value3>" + _PASSWORD_VALUE
                         + r")\s*$")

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
    ForbiddenPattern("password-assignment", re.compile(_PASSWORD_ASSIGNMENTS), secret=True, skip_own_name=True),
)

# File names that look like build products; adding or changing one is always a finding.
BINARY_ARTIFACT_SUFFIXES = (".o", ".a", ".so", ".profdata", ".profraw")


def _basename(path_text):
    return path_text.rsplit("/", 1)[-1]


# The declared test-key marker (#215). It is the comment every key of the gate's own test PKI already carries
# (`third_party/tls_peer/pki/*.key.pem`, docs/third-party.md "The test PKI").
TEST_KEY_MARKER = "THROWAWAY TEST KEY"

# What `looks_random` asks of a token (#215, #318): at least RANDOM_MIN_LENGTH characters, not a placeholder made of
# listed words (`is_placeholder`), and a Shannon entropy in bits per character of at least `entropy_floor`. A token of
# hex digits only is judged as drawn from 16 symbols, any other as drawn from 62 (base62; base64 and the rest of the
# token alphabet are larger, so their random tokens clear the same floor more easily).
RANDOM_MIN_LENGTH = 20
RANDOM_MIN_ENTROPY = 3.5       # the floor of a long token of 62 symbols
RANDOM_MIN_ENTROPY_HEX = 3.0   # the floor of a long token of hex digits only (at most 4 bits per character)
# The largest share of uniformly random tokens of one length and alphabet that may fall under the floor: one in ten
# million. A random 20-character hex token falls under 3.0 bits about 3% of the time, so short tokens get a lower
# floor (see `entropy_floor`). A smaller share would lower the floor further and flag more repeated or lopsided
# strings that are not credentials.
RANDOM_MISS_RATE = 1e-7
# From these lengths on the fixed floor already misses at most RANDOM_MISS_RATE of random tokens, and the share only
# falls with the length (a test checks the exact computation agrees for the first lengths), so `entropy_floor` only
# computes for shorter tokens.
FIXED_FLOOR_FROM = {16: 45, 62: 29}
_HEX = re.compile(r"[0-9A-Fa-f]+")

# The words a placeholder token is made of (#318), such as `your-access-token-goes-here`: a small fixed list, lower
# case, three letters or more. A token is a placeholder when it has a `-` or `_` and every segment is in the list.
PLACEHOLDER_WORDS = frozenset("""
    access account actual add api app application auth authorization bearer change client code copy credential
    credentials demo dummy enter example fake fill for generated get goes here insert jwt key local long lived new
    oauth own paste personal placeholder put real replace sample secret service some string temp test testing tests
    the this token tokens user valid value with your
""".split())
_SEGMENT_SEPARATORS = re.compile(r"[-_]")
_IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def shannon_entropy(text):
    """Bits per character of the character distribution of `text` (0.0 for empty text)."""
    if not text:
        return 0.0
    size = len(text)
    return -sum(count / size * math.log2(count / size) for count in collections.Counter(text).values())


def is_placeholder(token):
    """Is `token` words from PLACEHOLDER_WORDS joined by `-` or `_`, like `insert_token_here`?"""
    segments = _SEGMENT_SEPARATORS.split(token)
    return len(segments) > 1 and all(segment in PLACEHOLDER_WORDS for segment in segments)


def _sum_c_log2_c(count):
    return count * math.log2(count) if count > 1 else 0.0


def _low_entropy_count_sets(length, symbols, cap):
    """(entropy, probability) of each multiset of character counts below `cap` bits, for a uniform random token.

    A token of `length` characters drawn uniformly from `symbols` symbols has the entropy
    log2(length) - sum(c * log2(c)) / length over its character counts c, so the multiset of counts decides it.
    The probability of a multiset with parts c_1..c_l, of which m_j are equal to each other, is
    length! / prod(c_i!) * symbols! / ((symbols - l)! * prod(m_j!)) / symbols ** length. The walk lists multisets
    largest part first and drops a branch once even its most concentrated completion stays at or above `cap`.
    """
    bound = length * (math.log2(length) - cap)  # entropy < cap  <=>  sum(c * log2(c)) > bound
    log_base = math.lgamma(length + 1) + math.lgamma(symbols + 1) - length * math.log(symbols)
    found = []
    stack = [(length, length, (), 0.0)]
    while stack:
        rest, largest, counts, total = stack.pop()
        if rest == 0:
            if total > bound:
                found.append(counts)
            continue
        full, part = divmod(rest, largest)
        most = total + full * _sum_c_log2_c(largest) + _sum_c_log2_c(part)
        if (symbols - len(counts)) * largest < rest or most <= bound:
            continue
        for count in range(min(rest, largest), 0, -1):
            stack.append((rest - count, count, counts + (count,), total + _sum_c_log2_c(count)))
    for counts in found:
        log_p = (log_base - math.lgamma(symbols - len(counts) + 1) - sum(math.lgamma(c + 1) for c in counts)
                 - sum(math.lgamma(m + 1) for m in collections.Counter(counts).values()))
        yield math.log2(length) - sum(_sum_c_log2_c(c) for c in counts) / length, math.exp(log_p)


@functools.lru_cache(maxsize=None)
def exact_entropy_floor(length, symbols):
    """The fixed floor for `symbols` (16 or 62), lowered so that at most RANDOM_MISS_RATE of uniformly random tokens of
    `length` characters fall under it. Exact, from the distribution of character counts; cached per length."""
    cap = RANDOM_MIN_ENTROPY_HEX if symbols == 16 else RANDOM_MIN_ENTROPY
    missed = 0.0
    for entropy, probability in sorted(_low_entropy_count_sets(length, symbols, cap)):
        if missed + probability > RANDOM_MISS_RATE:
            return entropy - 1e-9  # a token of exactly this entropy is flagged, whatever the rounding
        missed += probability
    return cap


def entropy_floor(length, symbols):
    """The entropy in bits per character a token of `length` characters from `symbols` symbols needs to look random."""
    if length >= FIXED_FLOOR_FROM[symbols]:
        return RANDOM_MIN_ENTROPY_HEX if symbols == 16 else RANDOM_MIN_ENTROPY
    return exact_entropy_floor(length, symbols)


def looks_random(token):
    """Is `token` long and varied enough to be a generated credential rather than a word or a placeholder?"""
    if len(token) < RANDOM_MIN_LENGTH or is_placeholder(token):
        return False
    symbols = 16 if _HEX.fullmatch(token) else 62
    return shannon_entropy(token) >= entropy_floor(len(token), symbols)


def _assigns_own_name(match, line_text):
    """Does a password-assignment match give its name a single identifier equal, ignoring case, to that name or to
    its last `_` segment (`#define LN_userPassword "userPassword"`)? That is a field name, not a password (#318)."""
    form = next(n for n in "123" if match.group("name" + n) is not None)
    value = match.group("value" + form)
    if not _IDENTIFIER.fullmatch(value):
        return False
    start = match.start("name" + form)
    while start > 0 and (line_text[start - 1].isalnum() or line_text[start - 1] == "_"):
        start -= 1  # the whole name: `db_password`, not only its `password` end
    name = line_text[start:match.end("name" + form)].lower()
    return value.lower() in (name, name.rsplit("_", 1)[-1])


def _hits(pattern, line_text):
    if pattern.random_group:
        return any(looks_random(match.group(pattern.random_group)) for match in pattern.regex.finditer(line_text))
    if pattern.skip_own_name:
        return any(not _assigns_own_name(match, line_text) for match in pattern.regex.finditer(line_text))
    return pattern.regex.search(line_text) is not None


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
