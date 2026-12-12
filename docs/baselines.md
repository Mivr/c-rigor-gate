# Shrink-only baselines: land a check with the violations it finds today (#35)

A new check usually finds violations in code that was written before it existed. Stopping every product until they are
all fixed is not an option, and an exemption that nobody reviews again is how quality requirements get dropped
silently. A baseline does both jobs: when a check lands, the violations it finds in a product's head are written to a
gate-owned file, the human signs that file, those violations are tolerated, nothing new gets in, and the list only
shrinks.

Owner decisions (2026-11-29, 2026-11-30): entries never expire. A product's baseline for a check starts as the
violations found when the check lands and may only shrink. Each entry records its measured value, and a baselined
violation may shrink but never grow. The human signs each baseline version with the key of #270, once when the check
lands and again whenever an entry has to grow. Nothing depends on git history: not commits, the merge method or the
clone depth. Removing an entry or lowering a measure needs nothing. A fixed entry is `stale-baseline` and must be
removed. #343 (owner decision 2026-11-30): the approvals directory holds at most one signed version per product and
check; a second one is an error, not a union. To shrink for good, the owner signs the smaller version and removes the
old approval.

This generalises the decoupling baseline ([decoupling.md](decoupling.md), G-decoupling-05) and the `rigor ratchet`
tool ([gate.md](gate.md), G-process-12). The decoupling gate keeps its own file and format for now (below, "Not done").

## The files
Gate-owned, beside `product.toml`, one set per product and check (`<check>` is the gate id of `gate/order.txt`):
```
products/<p>/baselines/structure.toml                       the baseline: what is tolerated now
products/<p>/baselines/structure.versions/<sha256>.toml     the versions the human signed (and any not yet signed)
```
```toml
# products/<p>/baselines/structure.toml
[function-length."//util:util"]
util_long = 94

[statement-count."//util:util"]
util_long = 92
```
A table per rule and path, one `symbol = measure` line per violation. An entry is keyed by check (the file), rule, path
and symbol, never by line, so an unrelated edit that moves code does not churn it. The measure is the quantity the
rule's limit applies to: the finding's `value` (the body lines for `function-length`, the statements for
`statement-count`, and so on). In findings an entry is written `<rule> <path> <symbol>`
(`function-length //util:util util_long`).

The gate (`native/command/baselines.c`) says which rules of which check can be baselined and which fields of their findings
are the path, the symbol and the measure:

| Check | Rules | Path | Symbol | Measure |
|---|---|---|---|---|
| `structure` | `function-length`, `statement-count`, `parameter-count`, `nesting-depth`, `cyclomatic-complexity` | `module` (the module's label) | `function` | `value` |
| `structure` | `file-length`, `line-length` | `module` | `file` | `value` |
| `structure` | `magic-literal` | `module` | `file` | count |
| `layering` | `undeclared-edge`, `upward-edge`, `edge-kind-violation` | `target` | `dep` | count |
| `layering` | `os-header-outside-adapter` | `target` | `header` | count |
| `symbols` | `denied-symbol`, `undeclared-symbol`, `symbol-collision`, `weak-symbol`, `unexpected-export`, `mutable-global-export`, `mutable-data`, `third-party-lifetime-call`, `third-party-pointer-stored` | `target` | `symbol` | count |
| `symbols` | `test-only-dep` | `target` | `dep` | count |
| `symbols` | `module-imports-outside-allowlist`, `module-has-state`, `library-has-state`, `module-called-directly` (#483) | `target` | `symbol` | count |
| `symbols` | `driver-reached-from-module`, `host-only-reached`, `sim-only-reached`, `system-reaches-other-system`, `generic-module-reaches-outside` (#483) | `target` | `dep` | count |

A check that lands with a baseline adds its row here and there; no gate reads a baseline by itself.

**Count (#456).** A `layering` or `symbols` finding has no number of its own, and several findings share one key: an
edge has one `edge-kind-violation` per unit and symbol it uses, a module one `undeclared-symbol` per unit that
references the symbol. For these rules the measure is a **count**: the number of error findings of the gate's result
with the entry's key. All findings of a counted key are judged together, so an entry tolerates up to its count of
them, and the row stays put when files are split or renamed. In the file a counted entry looks like any other:
```toml
# products/<p>/baselines/layering.toml
[edge-kind-violation."//systems/club/books/booktool:booktool"]
"//systems/club/money/ledger:ledger" = 10
```
Not baselinable, on purpose:
- findings that say a gate-owned file is wrong or incomplete, which get fixed in that file:
  `ungoverned-module` and `contract-stale` of `layering`; `module-not-in-policy`, `policy-module-without-facts`,
  `trusted-module-without-facts`, `policy-level-key`, `exports-missing`, `system-lib-not-allowed`,
  `system-lib-not-declared`, `third-party-not-permitted`, `ram-over-budget`, `ram-unbudgeted`,
  `threads-undeclared` and `threads-vacuous` of `symbols`;
- a fact the gate could not read: `missing-dep-facts`;
- `test-only-reached` of `symbols` (#483): no product had one when it landed, so none may start;
- a finding with no stable key: `stack-address-escape` has no symbol, and its `callee` is empty for `return` and
  `store`.

Any defect is exit 2, before `clone`:
- a file for another check, or a rule that is not listed;
- an entry that is not `symbol = <integer >= 0>`, or a path or symbol with whitespace;
- a version whose name is not the sha256 of its bytes;
- anything else in `baselines/`: another extension, a symlink.

## Signed versions
A **version** is the exact bytes of a baseline file, kept as `<check>.versions/<sha256 of the bytes>.toml`. The human
signs it with an approval of kind `ratchet`, the approval file plus its human countersignature, in the grade's
`--approvals` directory. Its scope is
```
<product>:baselines/<check>.toml:sha256:<sha256 of the version's bytes>
```
for example `selftest:baselines/structure.toml:sha256:6d0a...`. The `repo_sha` of the approval is a product commit that
is an ancestor of the graded head. The kind needs a human countersignature by a key of `gate/human_signers` (#270), so
the agent alone can never sign a version. The `rigor ratchet` tool uses the same kind with the scope
`<file name of --new>:<key>`. A top-level key may contain `/`, so a ratchet file named `<product>` with the key
`baselines/<check>.toml:sha256:<sha256>` gives the same text: one approval then counts for both. The human
countersigns exactly that text, which names the product, the check and the version's hash, whichever command reads it.
The approval binds the version's hash, and the gate checks the stored bytes against that hash, so every
byte that counts is bound by the signature.

The current file is accepted **entry by entry**. An entry (key, measure) is covered when the signed version of the
same product and check holds the same key with a measure at least as large. Hence:
- **The seed:** signed once when the check lands, it covers every entry in it.
- **Shrinking passes with nothing new.** Removing an entry or lowering its measure stays covered by the signed version.
  Until the smaller version is signed, though, the shrink is not recorded (below).
- **Growth needs a new signed version.** That means a new entry, or a measure raised past the signed one. Otherwise
  the entry is `baseline-unsigned`. The new version replaces the old one: its approval goes, as for a shrink.
- **A file without any signed version tolerates nothing.**

### One signed version per product and check (#343)
The approvals directory names at most one version of a product's baseline for a check. Signed versions do not combine:
a grade is judged against that one version, which stays the latest because the old approval is removed whenever a new
one is signed.

**What counts.** Every approval in the grade's `--approvals` directory whose `scope` is
`<product>:baselines/<check>.toml:sha256:<64 hex>` for the graded product and the check. It is counted **before any
signature check**: its kind, its agent signature, its human countersignature and its `repo_sha` do not matter, and a
`<sha256>.json` file that is not valid JSON names nothing. Two approvals of the same version are one version. A
version file in `<check>.versions/` that no approval names is not counted: it is harmless, as before, since it signs
nothing.

Why every approval and not only the validly signed ones: it is stricter. An approval the agent adds as noise, without a
human countersignature, cannot sit beside the signed version unnoticed; it makes the grade fail, and the agent cannot
win anything by adding one. It also lets a canary, which carries no human key, show the rule.

**Two or more versions named** is the error `baseline-version-conflict` on that gate (fields `check`, `versions`, the
sorted sha256s, and `approvals`, the sorted stems of the approvals that name them). The grade then judges against **no**
version: every listed entry that is found is `baseline-unsigned` and its finding stays an error. The error is reported
whether or not the product has a `<check>.toml`, for every check of the table above, of a product with `baselines/`.

**How to shrink so it is recorded.** Run `rigor baseline seed` on a grade that has the smaller list; it writes the new
file and version and prints what to sign. The owner countersigns the new approval and removes the approval of the
previous version (its `<sha256>.json`, `.json.sig` and `.json.human.sig`). From then on the old, larger measures are
gone: an entry raised back past the new version is `baseline-unsigned`. Growth works the same way: sign the larger
version, remove the old approval.

A version is just a file until it is signed. An unsigned version, a version of another product or check, an approval of
another kind, an approval without its human countersignature, and one countersigned by an agent key (a key of
`gate/allowed_signers`) cover nothing. Approvals that fail verification are reported by the gates that read approvals
as `forged-approval`.

## What a grade does
`rigor grade` copies `baselines/`, each `<check>.toml` and each `<check>.versions/` file, to `<work>/inputs/baselines/`
before any gate runs. It binds them into the verdict as `core.inputs.baselines_sha256`, the sha256 of the sorted list of
names and content hashes, or `null` when the product has no `baselines/`. The approvals and `gate/human_signers` are
read from their own snapshots (`approvals_sha256`, #270). Every gate result then passes through the baselines, at the one
place every gate's result goes through. For a gate with a file:

| Finding | Severity | When |
|---|---|---|
| `baselined` | info | An error finding whose entry is covered and whose measure is at most the recorded one. It keeps the original fields, plus `violation` (the original rule) and `entry`. |
| the original rule | error | Any other error finding: one the file does not list; for a rule with a field measure, a second finding with a listed key (two static functions of one name in one module), since such an entry tolerates one violation; one whose measure grew past the recorded one (it carries `baseline_measure`, the recorded value); for a counted rule, every finding of a key whose count grew past the recorded one (each carries `baseline_measure` and `measure`, the count found); one whose entry is not covered. |
| `stale-baseline` | error | An entry the gate did not find (fields `check`, `entry`, `measure`): the fix lands with a file that drops it. |
| `baseline-unsigned` | error | A found entry that no signed version covers (fields `check`, `entry`, `measure`). A stale entry is only `stale-baseline`. |
| `baseline-version-conflict` | error | The approvals name two or more versions for the product and the gate (fields `check`, `versions`, `approvals`). Nothing is then covered. |

`metadata.baseline` counts `listed`, `baselined`, `stale`, `unsigned` and `signed_versions`. The stems of the approvals
whose versions covered something go into `metadata.approvals_used`, so the verdict's `unused-approval` report sees
them. A gate without a file is unchanged, and so is every grade of a product without `baselines/`. A gate that did not
run (NOT_RUN) is not judged.

**BASELINED in the verdict.** A gate result that is PASS and holds a `baselined` finding is `BASELINED` in
`core.gates[].status`, not `PASS`. `overall` is PASS when every gate is PASS or BASELINED. The gate's
own result file keeps `status: PASS`, so later gates that wait for it run. This is the per-check status of #36's
verdict record (PASS, FAIL, BASELINED). `rigor verify` prints `rigor verify: BASELINED <gate>` for every such gate, so
an accepted PASS that tolerates listed violations never reads as a plain one.

**Pinning the baselines.** `gate/rigor baseline digest --product products/<p>/product.toml` prints the
`baselines_sha256` a grade of that product binds, or `none` without `baselines/`. `rigor verify --expect-baselines-sha
<digest|none>` accepts only a verdict graded with exactly those files, the way `--expect-policy-sha` pins the policy.

## Seeding: `rigor baseline seed`
Run once by the gate maintainer when the check lands, for each product:
```sh
gate/rigor grade ... --work WORK --out verdict.json          # grade the product's main branch with the new check
gate/rigor baseline seed --product products/<p>/product.toml --check structure \
    --result WORK/results/structure.json --repo-sha <the graded commit> --key <agent key> --approvals <approvals dir>
gate/rigor countersign --approval <approvals dir>/<sha256>.json --key <the human key of gate/human_signers>   # the owner
```
`seed` does the following:
1. It writes `baselines/structure.toml`. The file lists every error finding of the result whose rule can be baselined,
   and every finding that is already `baselined`, each with its measure. For two findings of one key it takes the
   larger; for a counted rule (`layering`, `symbols`) the measure is the number of findings of the key. The output is
   sorted, so every run gives the same bytes.
2. It writes the copy `baselines/structure.versions/<sha256>.toml`.
3. It prints the sha256 and the scope.
4. With `--key` it also writes the approval, signed by the agent role, and prints the `countersign` command. Without
   `--key` it prints the `approve` command instead.
5. It says that the approval of the previous version for that product and check must be removed. With `--approvals`
   it names each approval file there that names another version of the same product and check (`remove: <path>`).

Running `seed` on a later grade gives the current, smaller list. Commit it as the new baseline: it passes with no new
signature as long as every entry stays within the signed version. To record the shrink, the owner signs the new version
and removes the old approval (above). A grown entry needs that new version signed, and the old approval removed.

## Canaries
Canaries carry no human key (the private half of the key in `gate/human_signers` is never in the repository), so no canary has a signed version. The red
cases are canaries:

| Canary | Head | Baseline | Expected |
|---|---|---|---|
| `baseline-new-violation` | adds `util_long`, `util_other` | no entry | `structure`: function-length, statement-count |
| `baseline-unsigned` | adds `util_long` | lists it, version stored, never signed | `structure`: baseline-unsigned, function-length, statement-count |
| `baseline-measure-grew` | adds `util_long` (about 90) | records it at 81 | the same, and the findings carry `baseline_measure` 81 |
| `baseline-stale` | no change | lists `util_long` | `structure`: stale-baseline |
| `baseline-two-versions` | adds `util_long` | lists it; two versions each hold one of its entries, and `approvals/` holds an approval naming each | `structure`: baseline-unsigned, baseline-version-conflict, function-length, statement-count; the gates that read approvals: forged-approval |
| `baseline-layering-grew` | `util` also calls `core_sign` across the `data` edge (2 findings) | counts 1 `edge-kind-violation` for `//util:util` -> `//core:core` | `layering`: baseline-unsigned, edge-kind-violation; the findings carry `baseline_measure` 1 |
| `baseline-layering-stale` | no change; the edge is `pure` | the same entry | `layering`: stale-baseline |
| `baseline-symbols-grew` | adds `util/util_more.c`, a second unit that calls `calloc`, which the policy does not allow | counts 1 `undeclared-symbol` `calloc` in `//util:util` | `symbols`: baseline-unsigned, undeclared-symbol; the findings carry `baseline_measure` 1 |
| `baseline-symbols-stale` | no change | counts 1 `denied-symbol` `kill` in `//util:util` | `symbols`: stale-baseline |

`baseline-two-versions` is graded with its own `approvals/` (the runner passes `--approvals` for a canary that has one).
Its approvals carry no signature, so `suppressions`, `tests-release`, `tests-san`, `tests-msan`
report them as `forged-approval` and the gates that need green tests are NOT_RUN; `structure` still counts them.

What holds with signatures, and so has no canary:
- a signed seed is tolerated, and its approval is used;
- shrinking is tolerated;
- growth without a new signed version fails, and passes with one once the old approval is removed;
- one version (#343): a seed signed at 90, then a version signed at 40 with the 90 approval removed, cannot grow back
  to 90; two signed versions are `baseline-version-conflict` whatever entries they cover; an approval of any kind or
  none counts; two versions named without a file still conflict; a single newly signed version that raises a measure
  passes; one version named twice, an unsigned version file and other products or checks do not conflict;
- a signature by the agent key alone, or by the agent key standing in for the human one, signs nothing;
- a signed version of another product, check or kind does not cover;
- tampered signed content (edited in place, or renamed to its new hash) fails;
- the baseline applies to every gate, and the verdict shows BASELINED;
- the seeding command, including the line that names the previous approval to remove;
- for counted rules (#456, command cases `apply-layering-covered`, `apply-symbols-covered`, `apply-counted-shrunk`,
  `apply-counted-grown`, `apply-counted-stale`, `seed-counted`): a signed count covers that many findings of its key,
  a lower count is covered, a higher one leaves every finding of the key an error, an entry without findings is
  stale, and seeding counts the findings of a key.

## Not done, and what it still does not show
* **The decoupling baseline is not migrated.** Its file is `products/<p>/decoupling-baseline.toml`, one list per rule
  of `<target> -> <dep>` keys, with no measure and no signature. Moving it here changes its behaviour (every
  product with one would need a signed version) and edits `products/**` and the decoupling canaries. That is left to a
  change that does it on purpose.
* **Three checks use a baseline.** The `structure` limit rules are listed because they are what #31 and #262 make
  apply to all graded code; `layering` and `symbols` (#456) so a product can adopt them with the violations it has
  (gate-events step 0). The checks of #53 and #65 add their rows when they land.
* **A count does not say which finding is new.** When a counted key grows, every finding of it stays an error, since
  the file records how many and not which; the fix is to remove one, or to sign the larger count.
* A baseline tolerates known violations indefinitely. It shows only that they do not grow. A debt deadline would need
  an owner policy.
* The signature shows that a listed human key signed those bytes, not that the human reviewed the violations, nor that
  the seed was everything the check found.
* **Substitution (accepted limit, #343).** The approvals directory is supplied by whoever runs the grade. A party that
  keeps the old approval and drops the newer one is judged against the larger signed version, and its entries may
  grow back up to it with no new signature. The one-version rule closes combining (two versions are an error) and
  accidental regrowth (the owner removes the old approval), not that substitution. Closing it needs an append-only,
  gate-owned record of each baseline.
* **An unsigned shrink is not recorded.** Lowering or removing an entry passes against the signed version without a
  new signature, and until the owner signs the smaller version the entry may come back up to the signed measure.
* **The product name is the one in `product.toml`.** It is gate-owned, bound by `product_toml_sha256`, and the
  verdict records it as `inputs.product`. A product directory that takes another product's name, with that product's
  versions and approvals, is graded as that product; the approvals still need a `repo_sha` in the graded repository.
