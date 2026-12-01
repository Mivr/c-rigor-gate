# rigor: the gate decision kernel

`gate/rigor` is a small Python 3.12 (standard library only) program that decides pass/fail.
Everything fails closed. Run its tests with `selftest/gate.sh`.

## Exit codes and result files
| Exit | Meaning |
|---|---|
| 0 | PASS |
| 1 | FAIL |
| 2 | internal error (unreadable input, unknown field, tool failure, any exception). Counts as FAIL. |

Each gate subcommand takes `--out FILE` and writes
`{"gate": id, "status": "PASS"|"FAIL", "findings": [...], "metadata": {...}}` as canonical JSON
(sorted keys, compact separators, trailing newline). Findings carry `rule`, `severity`
(`error` or `info`) and rule specific fields; they are sorted and byte-identical on rerun. Anything
volatile (shas of the run, counts, error text) lives only in `metadata`. A result is `FAIL` if
any finding has severity `error`; `info` findings never fail a gate.

On exit 2 with `--out`, the file is replaced by a `FAIL` result with the single finding
`internal-error` (the error text goes in `metadata.error`), so a stale `PASS` can never survive.
`verdict` removes its stale `--out` file instead.

Git is run with no user or system config, `GIT_NO_REPLACE_OBJECTS=1` and `GIT_GRAFT_FILE=/dev/null`
(so `refs/replace/*` and `info/grafts` in the agent's repo cannot rewrite the trees or ancestry
being judged), `-c core.fsmonitor=false -c core.hooksPath=/dev/null`, `--no-ext-diff --no-textconv`, `--ignore-submodules=none`,
`--literal-pathspecs`, and `-z` output, and paths are handled as raw bytes. The graded repository
must be a clone assembled by the gate driver; its own config is not a trusted input.

## Subcommands
### `contract --repo R --base B --head H --contract T.toml [--out F]`
Contract keys: `id` (string), `allowed` (globs, required), `protected` (globs, wins over allowed),
`max_files` (non-negative integer). Unknown keys, wrong types and bad globs are exit 2.
Checked: every path in `git diff merge-base(B,H)..H` (renames are two paths: old and new).
Rules: `outside-allowed`, `protected`, `symlink` (any symlink added, changed or removed),
`submodule` (any gitlink), `unsupported-mode`, `bad-path` (`..`, empty or absolute),
`too-many-files`, `approval-in-repo`.

Globs are relative POSIX paths. `*` matches within one segment. `**` must be a whole segment: in
front or in the middle it matches zero or more directories, at the end it matches one or more
path segments. Every other character is literal (no `?`, no `[...]`). Matching is case sensitive.

### `suppressions --repo R --base B --head H [--approvals DIR] [--allowed-signers F] [--out F]`
Scans every **added** line (zero-context patch, files forced to text so attributes cannot hide
them) of every non-deleted changed path against the table in `gate/rigor_lib/patterns.py`; that
file is the only place patterns live. Rules: `forbidden-pattern` (path, line, pattern id),
`binary-artifact` (added or changed `*.o *.a *.so *.profdata *.profraw`, anywhere in the repo),
plus `approval-in-repo` and `forged-approval`.
An approval of kind `suppression` and scope `<path>:<line>-<pattern id>` covers one violation.

**Secrets (#215, SEC-09).** Four of the patterns find credentials, in any file type, on every added line and on
every line of every graded file (`forbidden-pattern-in-tree` at grade time), like the others:

| Pattern id | What it finds |
|---|---|
| `private-key` | a PEM private-key BEGIN line (`PRIVATE KEY`, with any key type word in front: RSA, EC, DSA, OPENSSH, ENCRYPTED, PGP `... BLOCK`), and a PuTTY key file header |
| `bearer-token` | `Bearer <token>` (any of three spellings of the scheme) whose token looks random: at least 20 characters of the token alphabet, not a placeholder, and a Shannon entropy of at least the floor for its length (below) |
| `cloud-api-key` | provider key formats with a fixed prefix: AWS access key ids, GitHub, GitLab, Slack and npm tokens, Google API keys, Stripe live keys, Anthropic and OpenAI project keys, Azure storage account keys |
| `password-assignment` | a name ending in `password` or `passwd` given a literal: quoted (`password = "<V>"`, `"password": "<V>"`, `:=`, `=>`, `char password[] = "<V>"`), a `#define`, or an unquoted env or shell line (`DB_PASSWORD=<V>`); a value starting with `$ < { % * . (` is a placeholder or an expansion, not a literal, and a value that is a single identifier equal, ignoring case, to the whole name or to its last `_` segment is the name of a field (`#define LN_userPassword "userPassword"`, #318) |

**The entropy floor (#318).** A token of hex digits only is judged as drawn from 16 symbols, any other as drawn from
62 (base62; base64 and the rest of the token alphabet are larger, so their random tokens clear the floor more
easily). A fixed floor misses short random tokens: about 3% of random 20-character hex tokens have less than
3.0 bits per character, and about 0.1% of base62 ones less than 3.5. So the floor depends on the length: it is
3.5 bits (3.0 for hex), lowered to the entropy below which at most one in ten million (`RANDOM_MISS_RATE`) of
uniformly random tokens of that length falls. That share is computed exactly, from the probability of each
multiset of character counts (`patterns.exact_entropy_floor`), and not estimated by sampling or by a normal or
chi-square approximation, which are poor for short tokens. The floor rises from 2.08 bits at 20 hex characters
and 2.97 at 20 others to the fixed floor at 45 hex and 29 other characters; from there on the fixed floor already
misses less than that share. A length-dependent floor was chosen over a character-class test because a random
token can lack any one class (a random 20-character hex token has no letter about once in 12,000 draws), while the
entropy floor keeps every token the #215 floors flagged and only adds the short ones they missed. It is checked by
10,000 seeded tokens at every length from 20 to 64, hex and base62, with no miss.

A **placeholder** is a token of segments separated by `-` or `_` that are all words of a small fixed list
(`patterns.PLACEHOLDER_WORDS`: lower case, three letters or more), such as `your-access-token-goes-here`. It is
never a `bearer-token` hit, whatever its entropy.

A hit fails unless a signed `suppression` approval names it, or the line itself or the line directly above it holds
the **test-key marker** `THROWAWAY TEST KEY` (`patterns.TEST_KEY_MARKER`). That is the comment every key of the
gate's own test PKI already carries (`third_party/tls_peer/pki/*.key.pem`, see `docs/third-party.md`), so a test
fixture is a key with the marker comment on the line above its BEGIN line. The diff scan reads that line from the
file at head when the line itself was not added. The marker accepts only the four secret patterns, never a
suppression pattern. Canaries: `secret-private-key`, `secret-bearer-token`, and the green control
`secret-test-key-green`.

What it still does not show: it is pattern based, so an encoded, split, concatenated or low-entropy secret passes,
as does an unquoted value in an INI or YAML file (`password: <V>`) and a key format not in the list; a password
that equals the name it is assigned to, or a token made only of listed words, passes; a random token from an
alphabet smaller than 62 symbols other than hex (base32, lower-case base36) may fall under the floor more often
than one in ten million; a real key under the marker passes by design (the marker is a declaration, and a reviewer
reads it); secrets in deployed configuration outside the repository are not seen.

### `tests --results DIR --expected E.json [--previous P.json] [--approvals DIR --repo R --head H]`
Results are `*.jsonl` files in DIR (not recursive): one `{"id","status","asserts"}` object (plus an optional `reason` string of at most 1024
characters) per test and one final `{"summary":{"total","passed"}}` per file. `E.json` and `P.json` are
`{"ids": ["suite/name", ...]}` (gate-owned input; a defect is exit 2). Ids match
`[A-Za-z0-9_.+:-]+/[A-Za-z0-9_.+:-]+`.
Rules: `missing-test`, `duplicate-test`, `test-not-pass`, `no-assertions`,
`unexpected-failing-test`, `malformed-line` (with `reason`), `missing-summary`,
`summary-mismatch`, `no-results`, `expected-empty`, `test-removed` (id in `--previous` but not in
`--expected`; covered by a `test-removal` approval whose scope is the test id), and the
informational `unexpected-test`.

### `ratchet --old O.toml --new N.toml --spec S.toml [--approvals DIR --repo R --head H]`
Old and new are flat TOML: a number or a list of strings per key. The spec has one table per key
with `direction = "down" | "up" | "shrink"`. Rules: `ratchet-regressed`, `missing-key`,
`unspecified-key` (key in new but not in spec), `bad-value`; `new-key` (no baseline yet) is
informational. An approval of kind `ratchet` and scope `<file name of --new>:<key>` covers a
`ratchet-regressed` finding only. The same kind, with the scope
`<product>:baselines/<check>.toml:sha256:<sha256>`, signs one version of a product's shrink-only baseline in
`rigor grade` ([baselines.md](baselines.md), #35). The kind is shared, so an approval counts for whichever command reads
its exact scope text.

### `baseline seed --product P/product.toml --check C --result R.json [--repo-sha SHA --key KEY --approvals DIR]`
Writes the shrink-only baseline `P/baselines/C.toml` for a gate result `R.json` of check `C` (a grade's
`<work>/results/C.json`), with the measure of every entry, and its copy `P/baselines/C.versions/<sha256>.toml`; prints
the sha256 and the scope of the `ratchet` approval that signs it. With `--key` it writes that approval (signed by the
agent role) and prints the `countersign` command the human runs ([baselines.md](baselines.md)).

### `baseline digest --product P/product.toml`
Prints the `baselines_sha256` a grade of the product binds (the files of `P/baselines/`), or `none` when there is no
`baselines/`; the value for `rigor verify --expect-baselines-sha` ([baselines.md](baselines.md)).

### `verdict --order O.txt --results DIR --out verdict.json`
`O.txt` lists gate ids (one per line, `[a-z0-9][a-z0-9_.-]*`). The result of gate `X` is
`DIR/X.json`; absent means `NOT_RUN`. Overall `PASS` needs a non-empty list with every gate
`PASS`. A result file that is malformed, names another gate, or whose status disagrees with its
findings is exit 2. Output: `{"core": {...}, "core_sha256": ..., "metadata": {...}}`. `core`
holds, per gate, id, status, findings count and the sha256 of its canonical findings, so the
hash commits to the findings. `metadata` (gate metadata, paths, unlisted result files) is not
hashed.

### `sim --results DIR --policy P.toml --facts DIR [--salt FILE] [--salt-id H] [--spec S.toml] [--applicability T.json] [--regressions R.json] [--tier merge|nightly] [--out F]`
The verdict on the whole-app simulation runs of a product (T2G2, P330 §1.8; run by `rigor grade` as the gate `sim`). It
recomputes what it can (seeds from the salt and the world hash, the budget from the policy and the tier, what each
invariant, fault, screen and counter must show from the spec) and trusts nothing the runner says about itself. Findings,
fields and the malformed-input rules (exit 2) are in [sim.md](sim.md) "The judge: `rigor sim`".

### `oracle --bundle DIR --results DIR [--policy P.toml] [--normalise N.toml] [--excluded E.toml] [--out F]`
The verdict on the byte-identical replay of the hidden Rust traces (T2G7, P330 §3.4; run by `rigor grade` as the gate `oracle`).
`--bundle` is the oracle bundle (`oracle.toml` + `files/`, the witness bundle's format family), `--results` the replayer's output,
one `<trace id>.trace` per replayed trace. It parses the output itself and finds the first difference itself (`trace_first_diff`):
`oracle-divergence` (trace, step, line, byte), `oracle-no-settle`, `oracle-bundle-missing`, `oracle-count-short`,
`oracle-excluded-grew`. Findings carry ids and positions only, never trace text. A malformed bundle, trace, table or result is
exit 2; keys, formats and the exact semantics are in [oracle.md](oracle.md).

### `gitfacts --repo R --base B --head H [--product P/product.toml] --dir D`
What a grade learns from the product's history, read once into the new directory D (`gitfacts.json` and `blobs/`;
`docs/grade.md`, "Git facts and resolved approvals"). With `--product`, also the blobs of every file its layout copies
and the merge-base files of its frozen interfaces. Exit 0, or 2 on any git error.

### `approvals resolve --repo R --head H --approvals DIR [--allowed-signers F] [--human-signers F] [--signer-roles F] [--ledger DIR] --out F`
Verifies the approvals for head H once and writes `approvals.resolved.json` (`valid`, the `forged-approval`
`problems`, `error`). Exit 0; exit 2 when verifying raised an internal error, which the written document then holds.

### `judge GATE --inputs MANIFEST --out RESULT [--root DIR] [--output NAME=PATH]`
One gate's judge over a manifest of its input files (#359, [judges.md](judges.md)): `contract`, `suppressions`,
`buckfiles`, `semantic-suppressions`, `symbols`, `layering`, `decoupling`, `build`, `structure`, `mode-divergence`,
`applicability`, `tests-*` and `tests-stub`. The manifest names a path (or null) for each role of the judge; relative
paths are taken from `--root`. `--output table=PATH` writes the applicability table. Exit 0 PASS, 1 FAIL (and 1 with no
result file for NOT_RUN), 2 internal error (an `internal-error` result for the gate). `rigor grade` writes every
manifest it judged under `<work>/judges/`, so a gate can be judged again from them.

### `approve --kind K --scope S --reason TEXT --repo-sha SHA --key KEYFILE --out DIR`
Writes `DIR/<sha256>.json` (canonical JSON of kind, scope, reason, repo_sha; named by the hash of
its bytes) and `DIR/<sha256>.json.sig` made with `ssh-keygen -Y sign -n c-rigor-gate`.

### `countersign --approval DIR/<sha256>.json --key KEYFILE`
Writes `DIR/<sha256>.json.human.sig`, the human countersignature (#270): `ssh-keygen -Y sign -n c-rigor-gate-human`
over the approval's exact bytes. Run by the owner with the key listed in `gate/human_signers`. It refuses a file that is
not named by the sha256 of its bytes (exit 2) and writes nothing when ssh-keygen fails.

## Approvals
Kinds: `suppression`, `test-removal`, `ratchet`, `equivalent-mutant`, `witness-equivalent-mutant`; each loosens a check,
so each also needs a human countersignature (below). Approvals live in a directory outside the
product repo (`--approvals`); `--allowed-signers` defaults to `gate/allowed_signers`, which the
owner fills with `<principal> namespaces="c-rigor-gate" <public key>` lines. The driver must never
point `--allowed-signers` or `--approvals` at anything the product controls.

An approval counts only if all hold: the file name is the sha256 of its bytes; its signature
verifies (`ssh-keygen -Y find-principals` then `-Y verify`, namespace `c-rigor-gate`) against
`allowed_signers`; the JSON has exactly the four keys with valid values; a kind that loosens a check has a valid
human countersignature (below); `repo_sha` exists and is an ancestor of (or equal to) the graded head; and kind and
scope match exactly.

Anything else in the approvals directory (unsigned, badly signed, wrong namespace or signer,
tampered, malformed, orphan signature, stray file) is a `forged-approval` error finding (with a
`reason`), whether or not it was needed. An approval that is validly signed but for a commit that
is not an ancestor is simply not applicable, and the violation it was meant to cover still fails.
A file named like an approval (`<64 hex>.json` or `.json.sig`) anywhere in the graded tree is an
`approval-in-repo` finding.
Gates that take `--approvals` need `--repo` and `--head` (for the ancestry check); the run is exit 2
without them. Existence of ssh-keygen is only required when the approvals directory is non-empty.

### Human signatures (`gate/human_signers`, #270)
An approval of a kind that loosens a check needs, besides its signature, a **human countersignature**
`<sha256>.json.human.sig`: an SSH signature over the same bytes in the namespace `c-rigor-gate-human` by a principal of
the human signers file. Every kind that exists loosens a check (`suppression`, `test-removal`, `ratchet`,
`equivalent-mutant`, `witness-equivalent-mutant`); `approvals.TIGHTENING_KINDS` lists the kinds that tighten one, and it
is empty, so a kind added later needs a human until it is listed there. Agent roles (the principals of
`allowed_signers`) sign tightening only. The rule is always on, in every gate that reads approvals and in `rigor grade`.

The file has the `allowed_signers` format, one human per line, `<principal> namespaces="c-rigor-gate-human" ssh-ed25519
<base64 key>`, and `#` comment lines. `--human-signers FILE` (accepted wherever `--approvals` is) defaults to
`gate/human_signers`; `rigor grade` has no such flag and always reads the gate's own file: it copies it to
`<work>/inputs/human_signers` before any gate runs, like `allowed_signers` (T071, docs/grade.md), and every step that
loads approvals reads only the copy. `gate_sha` and `gate_clean` bind its content; the verdict has no key of its own
for it. The shipped file lists one **interim** principal, `interim-claude`: a key the owner authorised the lead Claude session
to hold (2026-11-30) until he reviews its signatures and replaces it with his own. Its private half is never in the repository. A standalone gate reads the file only when the approvals directory is non-empty
(`rigor grade` always copies it); it is exit 2 if it is missing, if a line has another form or another namespace, or if one of its keys is also in `allowed_signers` (a human
key is distinct from every agent identity).

An approval that passed every check above is still a `forged-approval` finding when:

| `reason` | the countersignature |
|---|---|
| `human-signature-missing` | does not exist (the approval is signed only by the agent role) |
| `signer-role-insufficient` | is a valid `c-rigor-gate-human` signature over the approval, made by a key of `allowed_signers`: the agent role signed both |
| `human-signature-rejected` | verifies for no principal of the human signers file: an unknown key, another namespace, other bytes, garbage |

A `.human.sig` without its `.json` is an `orphan-signature`, and a file named like one in the graded tree is an
`approval-in-repo` finding. The check shows that a listed human key signed, not that the human reviewed the change, nor
that the approval was right.

**Adding the owner's key.** From the public half of an ed25519 key (`~/.ssh/id_ed25519.pub`, the line
`ssh-ed25519 AAAA... comment`), append one line to `gate/human_signers`:
`printf 'owner namespaces="c-rigor-gate-human" %s\n' "$(cut -d' ' -f1,2 ~/.ssh/id_ed25519.pub)" >> gate/human_signers`.
The key must not also be in `gate/allowed_signers`. Countersign an approval with
`gate/rigor countersign --approval DIR/<sha256>.json --key ~/.ssh/id_ed25519`; for a key with a passphrase it asks for
the passphrase on the terminal (it does not use `ssh-agent`). The plain form
`ssh-keygen -Y sign -n c-rigor-gate-human -f ~/.ssh/id_ed25519 < DIR/<sha256>.json > DIR/<sha256>.json.human.sig`
works only with a key without a passphrase or one loaded in `ssh-agent`: ssh-keygen reads the approval from standard
input, so it cannot ask, fails, and leaves an empty `.human.sig` (which then counts as `human-signature-rejected`).
Never sign with the approval as a file argument: ssh-keygen would write `<sha256>.json.sig` and replace the agent's
signature.

### Signer roles (`gate/signer_roles.toml`, T132)
`[principal.<name>] kinds = [...]` lists the approval kinds a signer may sign; the name is the principal of
`allowed_signers` as `ssh-keygen -Y find-principals` reports it. With `--signer-roles FILE` an approval counts only
if its signer's principal is listed with the approval's kind; otherwise it is a `forged-approval` finding with
reason `kind-not-allowed-for-signer`. A principal in `allowed_signers` that the file does not list may sign nothing.
The shipped file gives `orchestrator` the five kinds that exist (`suppression`, `test-removal`, `ratchet`,
`equivalent-mutant`, `witness-equivalent-mutant`), so it reproduces today's rule. **The flag is off by default and no
gate passes it yet** (a later task wires it); `approvals_resolve.load_approvals(..., roles_path=None, ledger=None)` is
the library surface. `--ledger DIR` likewise switches on the tighten-only rule of `docs/trust.md`
(reason `tighten-only`). Both are accepted wherever `--approvals` is.

### `ledger append|verify|claims`
`ledger append --ledger DIR --kind K --subject S [--evidence FILE] --at N`, `ledger verify --ledger DIR [--head SHA]`
(prints the head; exit 1 if the chain is broken), `ledger claims --ledger DIR`. See `docs/trust.md`.

## Known limits
- Pattern scanning is a line regex. Line splices (a backslash-newline inside a token) and macro
  token-pasting still evade it. A semantic scan over the preprocessed source and the object
  symbols is planned for a later task; do not try to solve that with more regexes.
- `symlink` and `submodule` changes are refused outright rather than judged by target.
- Scope strings for `suppression` approvals pin a line number, so they go stale when lines move.

## Hygiene: why `-B` and `PYTHONDONTWRITEBYTECODE`
Python would otherwise write `__pycache__/*.pyc` next to the sources, which dirties the worktree
(and the contract gate would see the files) and lets a stale compiled module outlive its source.
`selftest/gate.sh` runs `python3 -I -B`, and `gate/rigor` sets `sys.dont_write_bytecode` before any
import. `-I` ignores `PYTHON*` variables, so the `-B` flag (not `PYTHONDONTWRITEBYTECODE`) is what
works under isolated mode; the test helper also launches `rigor` with `-I -B`. Nothing here
depends on `.gitignore`.

## Running the tests
`selftest/gate.sh` runs the unit tests through `gate/tests/run_parallel.py`: the same discovery as
`unittest discover -s gate/tests -t gate`, but each test module runs in its own subprocess with its own
`TMPDIR`, `--jobs` at a time (default: twice the effective CPUs, from the cgroup `cpu.max` quota and affinity, clamped to 2..16; `--timeout` kills a hung module after 900 s).
It prints one line per module, the full output of failed modules, and `Ran N tests in S s`. It exits 1 on any
failure, import error, missing test count, or when tests run differs from tests discovered, and 2 on a runner
error. Module durations are kept in `$TMPDIR/gate-test-durations.json` to start the longest modules first (a
scheduling hint only). `GATE_SERIAL=1 selftest/gate.sh` runs the old single-process command.
