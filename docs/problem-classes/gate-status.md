# Gate status per problem class

Version 0.1, 2026-11-28. One row for each of the 538 classes in [catalog.md](catalog.md): how far the gate on `main` (`b100f9c`) goes for it, and which backlog issues close what is left. The rating comes from reading the gate's code and configuration. Nothing was built or run for it.

Backlog: [260 check issues under the roadmap](https://github.com/Mivr/c-rigor-gate/issues/6). Classes no code gate can decide: [#30](https://github.com/Mivr/c-rigor-gate/issues/30).

## Status

| Code | Meaning |
|---|---|
| C | Covered. The gate meets the catalog's tier for the class over all graded code: it removes or proves a `T0`/`T1` class, exercises a `T2` class for every relevant module, or judges a `T3` budget. |
| P | Partial. A capability addresses the class but falls short: it detects where the class is removable, covers only some modules, is opt-in, or covers part of the mechanism. |
| G | Gap. No capability addresses the class, and a gate could. |
| N | Outside the gate. A code gate cannot decide it: human judgement, operations, or physical properties that need hardware or field data. |

The rating is strict. Sanitizers and tests detect; they never make a removable class covered. It assumes a product that uses every capability the gate offers.

A gate's claim on a class in `gate/check-classes.toml` can be scoped (#722): it holds only where its `scope` text says, such as "event records in listed
catalogs". In a verdict such a class carries the `scope` beside its label ([grade.md](../grade.md),
"The checks and the classes they cover"). In this table and in `gate-status.csv`, a class that only scoped claims reach is at most P, never C.

## Kinds of gap

| Kind | What closes it |
|---|---|
| rule | A design rule, lint, link-map check or compiler flag (stages S0–S1) |
| analysis | Sound static analysis or proof (S2) |
| test | A unit, fuzz, simulation or fault-injection harness (S3–S4) |
| measure | A load, soak, hardware or telemetry budget (S5–S6) |
| adopt | The gate already has the capability, but only for a product that declares it; the listed issues make it apply by computed fact and close what is left |

## What the table shows

1. The gate fully covers 28 of 538 classes.
2. Of the 263 classes the catalog rates removable or provable (`T0`, `T1`), the gate covers 25, addresses 138 partially and leaves 99 open.
3. 177 of those removable classes lack only a cheap rule: a lint, a link-map check or a compiler flag.
4. 42 need sound analysis or proof, which the gate does not have yet.
5. 85 classes stay outside any code gate.

## Counts

| Tier | Classes | Covered | Partial | Gap | Outside |
|---|---:|---:|---:|---:|---:|
| T0 | 213 | 25 | 100 | 87 | 1 |
| T1 | 50 | 0 | 38 | 12 | 0 |
| T2 | 162 | 3 | 76 | 78 | 5 |
| T3 | 80 | 0 | 8 | 23 | 49 |
| T4 | 33 | 0 | 3 | 0 | 30 |
| All | 538 | 28 | 225 | 200 | 85 |

| Family | Classes | Covered | Partial | Gap | Outside |
|---|---:|---:|---:|---:|---:|
| [MEM](#mem) Memory and object lifetime | 21 | 0 | 16 | 5 | 0 |
| [UB](#ub) Undefined, unspecified and implementation-defined behaviour | 36 | 10 | 22 | 4 | 0 |
| [NUM](#num) Numeric | 21 | 1 | 11 | 9 | 0 |
| [CON](#con) Concurrency inside one process | 18 | 3 | 9 | 6 | 0 |
| [ERR](#err) Error handling and local fault handling | 20 | 2 | 12 | 5 | 1 |
| [INP](#inp) Input handling and parsing | 15 | 1 | 11 | 3 | 0 |
| [TXT](#txt) Text, encoding and locale | 15 | 2 | 1 | 11 | 1 |
| [TIM](#tim) Time and calendar | 13 | 1 | 4 | 6 | 2 |
| [PORT](#port) Portability, compatibility and interoperability | 16 | 2 | 4 | 7 | 3 |
| [BLD](#bld) Build, toolchain and supply chain | 10 | 3 | 7 | 0 | 0 |
| [PERF](#perf) Time behaviour and efficiency | 17 | 0 | 7 | 7 | 3 |
| [RES](#res) Resource bounds and exhaustion (non-heap) | 13 | 0 | 8 | 4 | 1 |
| [CAP](#cap) Load, capacity and scalability | 21 | 0 | 2 | 17 | 2 |
| [DIS](#dis) Distributed-system correctness under faults | 27 | 0 | 10 | 15 | 2 |
| [DUR](#dur) Data integrity and durability | 18 | 0 | 5 | 7 | 6 |
| [REC](#rec) Recovery, restart and availability mechanics | 12 | 0 | 6 | 4 | 2 |
| [OPS](#ops) Configuration, deployment, upgrade and operations | 15 | 0 | 4 | 7 | 4 |
| [OBS](#obs) Observability and diagnosability | 12 | 0 | 4 | 7 | 1 |
| [SEC](#sec) Security (beyond memory safety and input parsing) | 23 | 0 | 9 | 10 | 4 |
| [PRV](#prv) Privacy, compliance and audit | 11 | 0 | 2 | 5 | 4 |
| [COST](#cost) Cost and sustainability | 9 | 0 | 3 | 1 | 5 |
| [UI](#ui) UI responsiveness and rendering | 19 | 0 | 7 | 8 | 4 |
| [LIF](#lif) Client lifecycle, state and connectivity | 21 | 0 | 13 | 5 | 3 |
| [ENG](#eng) Energy and thermal | 13 | 0 | 4 | 5 | 4 |
| [A11Y](#a11y) Accessibility and inclusivity | 17 | 0 | 4 | 10 | 3 |
| [USE](#use) Usability and interaction quality (not accessibility) | 15 | 0 | 6 | 5 | 4 |
| [RT](#rt) Real-time behaviour | 15 | 0 | 5 | 6 | 4 |
| [HW](#hw) Hardware interaction and physical faults | 24 | 1 | 4 | 10 | 9 |
| [SAF](#saf) Safety and hazard control | 17 | 0 | 3 | 7 | 7 |
| [MNT](#mnt) Maintainability, evolvability and analysability | 15 | 2 | 8 | 4 | 1 |
| [VER](#ver) Failures of the verification process itself | 19 | 0 | 14 | 0 | 5 |

# Part A — Code and language level

<a name="mem"></a>
## MEM — Memory and object lifetime

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="mem-01"></a>[MEM-01](catalog.md#mem-01) | Out-of-bounds write | T1 | P partial | analysis | [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="mem-02"></a>[MEM-02](catalog.md#mem-02) | Out-of-bounds read / over-read | T1 | P partial | analysis | [#53](https://github.com/Mivr/c-rigor-gate/issues/53), [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="mem-03"></a>[MEM-03](catalog.md#mem-03) | Sub-object (intra-struct) overflow | T1 | P partial | analysis | [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="mem-04"></a>[MEM-04](catalog.md#mem-04) | Use after free (heap) | T0 | P partial | rule | [#59](https://github.com/Mivr/c-rigor-gate/issues/59) |
| <a name="mem-05"></a>[MEM-05](catalog.md#mem-05) | Double free / invalid free | T0 | P partial | rule | [#59](https://github.com/Mivr/c-rigor-gate/issues/59) |
| <a name="mem-06"></a>[MEM-06](catalog.md#mem-06) | Dangling pointer to an expired stack or scope object | T1 | P partial | analysis | [#64](https://github.com/Mivr/c-rigor-gate/issues/64), [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="mem-07"></a>[MEM-07](catalog.md#mem-07) | Stale handle to a reused pool slot | T2 | G gap | test | [#62](https://github.com/Mivr/c-rigor-gate/issues/62), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="mem-08"></a>[MEM-08](catalog.md#mem-08) | Generation-counter exhaustion retires pool slots | T0 | G gap | rule | [#62](https://github.com/Mivr/c-rigor-gate/issues/62), [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| <a name="mem-09"></a>[MEM-09](catalog.md#mem-09) | Uninitialised read | T1 | P partial | adopt | [#65](https://github.com/Mivr/c-rigor-gate/issues/65), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="mem-10"></a>[MEM-10](catalog.md#mem-10) | Residual-data leak (padding, reused slot) | T1 | P partial | adopt | [#65](https://github.com/Mivr/c-rigor-gate/issues/65), [#105](https://github.com/Mivr/c-rigor-gate/issues/105), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="mem-11"></a>[MEM-11](catalog.md#mem-11) | Secret scrub removed by the optimiser | T0 | G gap | rule | [#204](https://github.com/Mivr/c-rigor-gate/issues/204) |
| <a name="mem-12"></a>[MEM-12](catalog.md#mem-12) | NULL pointer dereference | T1 | P partial | analysis | [#42](https://github.com/Mivr/c-rigor-gate/issues/42), [#50](https://github.com/Mivr/c-rigor-gate/issues/50), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="mem-13"></a>[MEM-13](catalog.md#mem-13) | Heap exhaustion at run time | T0 | P partial | rule | [#58](https://github.com/Mivr/c-rigor-gate/issues/58) |
| <a name="mem-14"></a>[MEM-14](catalog.md#mem-14) | Heap fragmentation | T0 | P partial | rule | [#58](https://github.com/Mivr/c-rigor-gate/issues/58), [#59](https://github.com/Mivr/c-rigor-gate/issues/59) |
| <a name="mem-15"></a>[MEM-15](catalog.md#mem-15) | Heap memory leak | T0 | P partial | rule | [#58](https://github.com/Mivr/c-rigor-gate/issues/58), [#59](https://github.com/Mivr/c-rigor-gate/issues/59), [#61](https://github.com/Mivr/c-rigor-gate/issues/61) |
| <a name="mem-16"></a>[MEM-16](catalog.md#mem-16) | Pool-slot leak and pool exhaustion | T2 | P partial | adopt | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#61](https://github.com/Mivr/c-rigor-gate/issues/61), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="mem-17"></a>[MEM-17](catalog.md#mem-17) | Static capacity below real demand | T3 | G gap | measure | [#58](https://github.com/Mivr/c-rigor-gate/issues/58), [#60](https://github.com/Mivr/c-rigor-gate/issues/60) |
| <a name="mem-18"></a>[MEM-18](catalog.md#mem-18) | Stack overflow | T1 | P partial | analysis | [#32](https://github.com/Mivr/c-rigor-gate/issues/32), [#56](https://github.com/Mivr/c-rigor-gate/issues/56) |
| <a name="mem-19"></a>[MEM-19](catalog.md#mem-19) | Misaligned access | T0 | P partial | rule | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#45](https://github.com/Mivr/c-rigor-gate/issues/45) |
| <a name="mem-20"></a>[MEM-20](catalog.md#mem-20) | Wrong size in copy or fill | T0 | P partial | rule | [#54](https://github.com/Mivr/c-rigor-gate/issues/54) |
| <a name="mem-21"></a>[MEM-21](catalog.md#mem-21) | Retained RAM trusted or lost across reset | T2 | G gap | test | [#166](https://github.com/Mivr/c-rigor-gate/issues/166) |

<a name="ub"></a>
## UB — Undefined, unspecified and implementation-defined behaviour

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="ub-01"></a>[UB-01](catalog.md#ub-01) | Translation and environment UB | T1 | P partial | analysis | [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| <a name="ub-02"></a>[UB-02](catalog.md#ub-02) | Data race (language level) | T0 | P partial | adopt | [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| <a name="ub-03"></a>[UB-03](catalog.md#ub-03) | Linkage and declaration incompatibility | T0 | G gap | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#38](https://github.com/Mivr/c-rigor-gate/issues/38) |
| <a name="ub-04"></a>[UB-04](catalog.md#ub-04) | Lifetime and indeterminate values | T1 | P partial | analysis | [#64](https://github.com/Mivr/c-rigor-gate/issues/64), [#65](https://github.com/Mivr/c-rigor-gate/issues/65), [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-05"></a>[UB-05](catalog.md#ub-05) | Non-value (trap) representations | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#41](https://github.com/Mivr/c-rigor-gate/issues/41), [#69](https://github.com/Mivr/c-rigor-gate/issues/69), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-06"></a>[UB-06](catalog.md#ub-06) | Out-of-range conversions and function-type mismatch | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#69](https://github.com/Mivr/c-rigor-gate/issues/69), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-07"></a>[UB-07](catalog.md#ub-07) | lvalue and object-access misuse | T0 | P partial | rule | [#45](https://github.com/Mivr/c-rigor-gate/issues/45) |
| <a name="ub-08"></a>[UB-08](catalog.md#ub-08) | Lexical UB | T0 | P partial | rule | [#44](https://github.com/Mivr/c-rigor-gate/issues/44) |
| <a name="ub-09"></a>[UB-09](catalog.md#ub-09) | Modifying a string literal | T0 | G gap | rule | [#37](https://github.com/Mivr/c-rigor-gate/issues/37) |
| <a name="ub-10"></a>[UB-10](catalog.md#ub-10) | Unsequenced side effects | T0 | P partial | rule | [#43](https://github.com/Mivr/c-rigor-gate/issues/43) |
| <a name="ub-11"></a>[UB-11](catalog.md#ub-11) | Strict-aliasing (effective-type) violation | T0 | G gap | rule | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#41](https://github.com/Mivr/c-rigor-gate/issues/41), [#42](https://github.com/Mivr/c-rigor-gate/issues/42) |
| <a name="ub-12"></a>[UB-12](catalog.md#ub-12) | Exceptional condition during evaluation | T1 | P partial | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-13"></a>[UB-13](catalog.md#ub-13) | Bad function type, atomic member access, invalid dereference | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#90](https://github.com/Mivr/c-rigor-gate/issues/90), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-14"></a>[UB-14](catalog.md#ub-14) | Division and shift UB | T1 | P partial | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#70](https://github.com/Mivr/c-rigor-gate/issues/70), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-15"></a>[UB-15](catalog.md#ub-15) | Pointer arithmetic and comparison UB | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-16"></a>[UB-16](catalog.md#ub-16) | Overlapping assignment | T0 | G gap | rule | [#41](https://github.com/Mivr/c-rigor-gate/issues/41) |
| <a name="ub-17"></a>[UB-17](catalog.md#ub-17) | Constant-expression errors | T0 | C covered | — | — |
| <a name="ub-18"></a>[UB-18](catalog.md#ub-18) | Declarations, qualifiers, restrict, inline, alignment, initialisers | T1 | P partial | analysis | [#45](https://github.com/Mivr/c-rigor-gate/issues/45), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="ub-19"></a>[UB-19](catalog.md#ub-19) | Functions, external definitions, missing return | T0 | P partial | rule | [#38](https://github.com/Mivr/c-rigor-gate/issues/38), [#39](https://github.com/Mivr/c-rigor-gate/issues/39) |
| <a name="ub-20"></a>[UB-20](catalog.md#ub-20) | Preprocessor UB | T0 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#46](https://github.com/Mivr/c-rigor-gate/issues/46) |
| <a name="ub-21"></a>[UB-21](catalog.md#ub-21) | Library-general contract UB | T1 | P partial | analysis | [#53](https://github.com/Mivr/c-rigor-gate/issues/53), [#54](https://github.com/Mivr/c-rigor-gate/issues/54), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="ub-22"></a>[UB-22](catalog.md#ub-22) | assert, fenv, ctype, errno, integer functions, locale, math | T1 | P partial | rule | [#55](https://github.com/Mivr/c-rigor-gate/issues/55) |
| <a name="ub-23"></a>[UB-23](catalog.md#ub-23) | setjmp / longjmp | T0 | C covered | — | — |
| <a name="ub-24"></a>[UB-24](catalog.md#ub-24) | Signals | T0 | C covered | — | — |
| <a name="ub-25"></a>[UB-25](catalog.md#ub-25) | Variable arguments | T0 | P partial | rule | [#39](https://github.com/Mivr/c-rigor-gate/issues/39) |
| <a name="ub-26"></a>[UB-26](catalog.md#ub-26) | offsetof, unreachable(), nullptr_t, integer-constant macros | T0 | C covered | — | — |
| <a name="ub-27"></a>[UB-27](catalog.md#ub-27) | stdio | T0 | C covered | — | — |
| <a name="ub-28"></a>[UB-28](catalog.md#ub-28) | stdlib memory and process control | T0 | C covered | — | — |
| <a name="ub-29"></a>[UB-29](catalog.md#ub-29) | bsearch / qsort | T0 | C covered | — | — |
| <a name="ub-30"></a>[UB-30](catalog.md#ub-30) | Multibyte state, string utilities, strtok, strerror | T0 | P partial | rule | [#53](https://github.com/Mivr/c-rigor-gate/issues/53) |
| <a name="ub-31"></a>[UB-31](catalog.md#ub-31) | Type-generic math macros | T0 | C covered | — | — |
| <a name="ub-32"></a>[UB-32](catalog.md#ub-32) | Threads and time library | T0 | C covered | — | — |
| <a name="ub-33"></a>[UB-33](catalog.md#ub-33) | Wide characters | T0 | C covered | — | — |
| <a name="ub-34"></a>[UB-34](catalog.md#ub-34) | Reliance on unspecified behaviour | T2 | P partial | test | [#43](https://github.com/Mivr/c-rigor-gate/issues/43), [#54](https://github.com/Mivr/c-rigor-gate/issues/54), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| <a name="ub-35"></a>[UB-35](catalog.md#ub-35) | Optimisation-unstable code | T1 | P partial | rule | [#42](https://github.com/Mivr/c-rigor-gate/issues/42), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| <a name="ub-36"></a>[UB-36](catalog.md#ub-36) | Compiler miscompilation | T2 | P partial | test | [#227](https://github.com/Mivr/c-rigor-gate/issues/227), [#228](https://github.com/Mivr/c-rigor-gate/issues/228) |

<a name="num"></a>
## NUM — Numeric

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="num-01"></a>[NUM-01](catalog.md#num-01) | Signed integer overflow | T1 | P partial | analysis | [#42](https://github.com/Mivr/c-rigor-gate/issues/42), [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="num-02"></a>[NUM-02](catalog.md#num-02) | Unsigned wraparound and size underflow | T1 | G gap | analysis | [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="num-03"></a>[NUM-03](catalog.md#num-03) | Bounds check defeated by overflow | T1 | P partial | analysis | [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="num-04"></a>[NUM-04](catalog.md#num-04) | Lossy narrowing conversion | T0 | P partial | rule | [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#69](https://github.com/Mivr/c-rigor-gate/issues/69) |
| <a name="num-05"></a>[NUM-05](catalog.md#num-05) | Signedness confusion | T0 | C covered | — | — |
| <a name="num-06"></a>[NUM-06](catalog.md#num-06) | Integer promotion surprises | T0 | P partial | rule | [#70](https://github.com/Mivr/c-rigor-gate/issues/70) |
| <a name="num-07"></a>[NUM-07](catalog.md#num-07) | Invalid shift | T1 | P partial | analysis | [#70](https://github.com/Mivr/c-rigor-gate/issues/70), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="num-08"></a>[NUM-08](catalog.md#num-08) | Division by zero and INT_MIN / -1 | T1 | P partial | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="num-09"></a>[NUM-09](catalog.md#num-09) | Off-by-one and index/count/size/scale confusion | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#73](https://github.com/Mivr/c-rigor-gate/issues/73) |
| <a name="num-10"></a>[NUM-10](catalog.md#num-10) | Floating-point special values | T1 | P partial | rule | [#55](https://github.com/Mivr/c-rigor-gate/issues/55), [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| <a name="num-11"></a>[NUM-11](catalog.md#num-11) | Floating-point accuracy loss | T3 | G gap | measure | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| <a name="num-12"></a>[NUM-12](catalog.md#num-12) | Float equality and float loop counters | T0 | G gap | rule | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| <a name="num-13"></a>[NUM-13](catalog.md#num-13) | Float-to-int overflow and int-to-float precision loss | T1 | P partial | analysis | [#69](https://github.com/Mivr/c-rigor-gate/issues/69), [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="num-14"></a>[NUM-14](catalog.md#num-14) | Cross-platform floating-point non-determinism | T0 | G gap | rule | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| <a name="num-15"></a>[NUM-15](catalog.md#num-15) | Non-converging iterative numerics | T3 | P partial | measure | [#57](https://github.com/Mivr/c-rigor-gate/issues/57) |
| <a name="num-16"></a>[NUM-16](catalog.md#num-16) | Error accumulated over uptime | T2 | P partial | adopt | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="num-17"></a>[NUM-17](catalog.md#num-17) | Counter exhaustion or saturation within service life | T0 | G gap | rule | [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| <a name="num-18"></a>[NUM-18](catalog.md#num-18) | Counter or state variable doubling as a flag | T0 | G gap | rule | [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#70](https://github.com/Mivr/c-rigor-gate/issues/70) |
| <a name="num-19"></a>[NUM-19](catalog.md#num-19) | Unit and dimension mixing | T0 | G gap | rule | [#73](https://github.com/Mivr/c-rigor-gate/issues/73) |
| <a name="num-20"></a>[NUM-20](catalog.md#num-20) | Fixed-point scaling errors | T1 | G gap | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="num-21"></a>[NUM-21](catalog.md#num-21) | Money in binary floating point or with ad-hoc rounding | T0 | G gap | rule | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#74](https://github.com/Mivr/c-rigor-gate/issues/74) |

<a name="con"></a>
## CON — Concurrency inside one process

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="con-01"></a>[CON-01](catalog.md#con-01) | Data race | T0 | P partial | adopt | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| <a name="con-02"></a>[CON-02](catalog.md#con-02) | Atomicity violation | T0 | P partial | test | [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| <a name="con-03"></a>[CON-03](catalog.md#con-03) | Order violation | T0 | P partial | adopt | [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="con-04"></a>[CON-04](catalog.md#con-04) | Stale state across an asynchronous continuation | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="con-05"></a>[CON-05](catalog.md#con-05) | Deadlock | T0 | P partial | adopt | [#88](https://github.com/Mivr/c-rigor-gate/issues/88), [#178](https://github.com/Mivr/c-rigor-gate/issues/178), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| <a name="con-06"></a>[CON-06](catalog.md#con-06) | Blocking in atomic, ISR or critical context | T1 | G gap | analysis | [#89](https://github.com/Mivr/c-rigor-gate/issues/89) |
| <a name="con-07"></a>[CON-07](catalog.md#con-07) | Priority inversion | T0 | G gap | analysis | [#88](https://github.com/Mivr/c-rigor-gate/issues/88) |
| <a name="con-08"></a>[CON-08](catalog.md#con-08) | ISR-to-task shared-data race | T1 | G gap | rule | [#120](https://github.com/Mivr/c-rigor-gate/issues/120), [#164](https://github.com/Mivr/c-rigor-gate/issues/164) |
| <a name="con-09"></a>[CON-09](catalog.md#con-09) | Interrupt sequencing and aberrant interrupts | T2 | G gap | test | [#165](https://github.com/Mivr/c-rigor-gate/issues/165) |
| <a name="con-10"></a>[CON-10](catalog.md#con-10) | Missing volatile on MMIO or ISR-shared flags | T0 | G gap | rule | [#164](https://github.com/Mivr/c-rigor-gate/issues/164) |
| <a name="con-11"></a>[CON-11](catalog.md#con-11) | Non-reentrant code and hidden static state | T0 | C covered | — | — |
| <a name="con-12"></a>[CON-12](catalog.md#con-12) | Signal-handler re-entrancy | T0 | C covered | — | — |
| <a name="con-13"></a>[CON-13](catalog.md#con-13) | Memory-ordering and atomics misuse | T2 | P partial | test | [#90](https://github.com/Mivr/c-rigor-gate/issues/90) |
| <a name="con-14"></a>[CON-14](catalog.md#con-14) | Synchronisation-primitive misuse | T0 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#88](https://github.com/Mivr/c-rigor-gate/issues/88), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| <a name="con-15"></a>[CON-15](catalog.md#con-15) | Timing-based synchronisation | T0 | P partial | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| <a name="con-16"></a>[CON-16](catalog.md#con-16) | Starvation and livelock | T2 | P partial | adopt | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="con-17"></a>[CON-17](catalog.md#con-17) | Contention on shared locks or queues | T3 | G gap | measure | [#248](https://github.com/Mivr/c-rigor-gate/issues/248) |
| <a name="con-18"></a>[CON-18](catalog.md#con-18) | Pipe or IPC deadlock with a child process | T2 | C covered | — | — |

<a name="err"></a>
## ERR — Error handling and local fault handling

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="err-01"></a>[ERR-01](catalog.md#err-01) | Unchecked return value | T0 | G gap | rule | [#76](https://github.com/Mivr/c-rigor-gate/issues/76) |
| <a name="err-02"></a>[ERR-02](catalog.md#err-02) | Inconsistent error protocol | T0 | G gap | rule | [#77](https://github.com/Mivr/c-rigor-gate/issues/77) |
| <a name="err-03"></a>[ERR-03](catalog.md#err-03) | Error lost in propagation | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#76](https://github.com/Mivr/c-rigor-gate/issues/76), [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| <a name="err-04"></a>[ERR-04](catalog.md#err-04) | Mishandled non-fatal error | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81) |
| <a name="err-05"></a>[ERR-05](catalog.md#err-05) | Untested error path | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81) |
| <a name="err-06"></a>[ERR-06](catalog.md#err-06) | Incomplete cleanup on an error path | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#61](https://github.com/Mivr/c-rigor-gate/issues/61), [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| <a name="err-07"></a>[ERR-07](catalog.md#err-07) | Non-memory OS-resource leak or exhaustion | T2 | P partial | test | [#61](https://github.com/Mivr/c-rigor-gate/issues/61), [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| <a name="err-08"></a>[ERR-08](catalog.md#err-08) | Compound failure during recovery | T2 | P partial | adopt | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="err-09"></a>[ERR-09](catalog.md#err-09) | errno misuse | T0 | C covered | — | — |
| <a name="err-10"></a>[ERR-10](catalog.md#err-10) | Short or interrupted I/O treated as complete | T0 | P partial | test | [#79](https://github.com/Mivr/c-rigor-gate/issues/79) |
| <a name="err-11"></a>[ERR-11](catalog.md#err-11) | Missing timeout on a local wait | T0 | P partial | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| <a name="err-12"></a>[ERR-12](catalog.md#err-12) | Wrong timeout value | T3 | G gap | measure | [#84](https://github.com/Mivr/c-rigor-gate/issues/84) |
| <a name="err-13"></a>[ERR-13](catalog.md#err-13) | Unbounded local retry loop | T0 | P partial | rule | [#57](https://github.com/Mivr/c-rigor-gate/issues/57) |
| <a name="err-14"></a>[ERR-14](catalog.md#err-14) | Assertion policy defects | T2 | P partial | rule | [#82](https://github.com/Mivr/c-rigor-gate/issues/82) |
| <a name="err-15"></a>[ERR-15](catalog.md#err-15) | Wrong crash-versus-continue decision | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="err-16"></a>[ERR-16](catalog.md#err-16) | Fail-open on error | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#83](https://github.com/Mivr/c-rigor-gate/issues/83) |
| <a name="err-17"></a>[ERR-17](catalog.md#err-17) | Termination from library code | T0 | C covered | — | — |
| <a name="err-18"></a>[ERR-18](catalog.md#err-18) | Hung or dead task not detected | T0 | G gap | rule | [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| <a name="err-19"></a>[ERR-19](catalog.md#err-19) | No defined safe state on fatal error | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#168](https://github.com/Mivr/c-rigor-gate/issues/168), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="err-20"></a>[ERR-20](catalog.md#err-20) | Error reported without usable diagnostics | T2 | G gap | test | [#80](https://github.com/Mivr/c-rigor-gate/issues/80) |

<a name="inp"></a>
## INP — Input handling and parsing

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="inp-01"></a>[INP-01](catalog.md#inp-01) | Unvalidated input reaches processing (shotgun parsing) | T0 | P partial | rule | [#102](https://github.com/Mivr/c-rigor-gate/issues/102) |
| <a name="inp-02"></a>[INP-02](catalog.md#inp-02) | Parser crash or memory error on malformed input | T1 | P partial | adopt | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="inp-03"></a>[INP-03](catalog.md#inp-03) | Trusted length or count field | T1 | P partial | adopt | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#102](https://github.com/Mivr/c-rigor-gate/issues/102), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="inp-04"></a>[INP-04](catalog.md#inp-04) | Injection into a downstream interpreter | T0 | P partial | rule | [#104](https://github.com/Mivr/c-rigor-gate/issues/104) |
| <a name="inp-05"></a>[INP-05](catalog.md#inp-05) | Format-string injection | T0 | C covered | — | — |
| <a name="inp-06"></a>[INP-06](catalog.md#inp-06) | Decompression and amplification bombs | T1 | P partial | analysis | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#99](https://github.com/Mivr/c-rigor-gate/issues/99) |
| <a name="inp-07"></a>[INP-07](catalog.md#inp-07) | Algorithmic-complexity attack | T2 | P partial | test | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#99](https://github.com/Mivr/c-rigor-gate/issues/99) |
| <a name="inp-08"></a>[INP-08](catalog.md#inp-08) | Excessive nesting depth | T0 | P partial | rule | [#32](https://github.com/Mivr/c-rigor-gate/issues/32) |
| <a name="inp-09"></a>[INP-09](catalog.md#inp-09) | Unchecked numeric-field parsing | T1 | P partial | analysis | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#102](https://github.com/Mivr/c-rigor-gate/issues/102), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="inp-10"></a>[INP-10](catalog.md#inp-10) | Parser differential | T2 | G gap | test | [#100](https://github.com/Mivr/c-rigor-gate/issues/100) |
| <a name="inp-11"></a>[INP-11](catalog.md#inp-11) | Canonicalisation failure | T2 | G gap | test | [#101](https://github.com/Mivr/c-rigor-gate/issues/101) |
| <a name="inp-12"></a>[INP-12](catalog.md#inp-12) | Path traversal | T0 | P partial | rule | [#103](https://github.com/Mivr/c-rigor-gate/issues/103) |
| <a name="inp-13"></a>[INP-13](catalog.md#inp-13) | File-system TOCTOU and symlink race | T2 | P partial | test | [#103](https://github.com/Mivr/c-rigor-gate/issues/103) |
| <a name="inp-14"></a>[INP-14](catalog.md#inp-14) | Struct overlay and native deserialisation | T0 | G gap | rule | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#105](https://github.com/Mivr/c-rigor-gate/issues/105) |
| <a name="inp-15"></a>[INP-15](catalog.md#inp-15) | Embedded NUL and terminator confusion | T0 | P partial | rule | [#53](https://github.com/Mivr/c-rigor-gate/issues/53) |

<a name="txt"></a>
## TXT — Text, encoding and locale

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="txt-01"></a>[TXT-01](catalog.md#txt-01) | Encoding mismatch at a boundary | T2 | G gap | test | [#109](https://github.com/Mivr/c-rigor-gate/issues/109) |
| <a name="txt-02"></a>[TXT-02](catalog.md#txt-02) | Ill-formed UTF-8 accepted | T1 | P partial | analysis | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#109](https://github.com/Mivr/c-rigor-gate/issues/109), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| <a name="txt-03"></a>[TXT-03](catalog.md#txt-03) | Byte, code-point and grapheme length confusion | T2 | G gap | test | [#110](https://github.com/Mivr/c-rigor-gate/issues/110) |
| <a name="txt-04"></a>[TXT-04](catalog.md#txt-04) | Fixed text buffer too small for translated strings | T0 | G gap | rule | [#107](https://github.com/Mivr/c-rigor-gate/issues/107) |
| <a name="txt-05"></a>[TXT-05](catalog.md#txt-05) | Unicode normalisation mismatch | T2 | G gap | test | [#101](https://github.com/Mivr/c-rigor-gate/issues/101) |
| <a name="txt-06"></a>[TXT-06](catalog.md#txt-06) | Locale-dependent case mapping | T0 | C covered | — | — |
| <a name="txt-07"></a>[TXT-07](catalog.md#txt-07) | Locale-dependent number and date formatting | T0 | C covered | — | — |
| <a name="txt-08"></a>[TXT-08](catalog.md#txt-08) | Code-point collation shown to users | T2 | G gap | test | [#110](https://github.com/Mivr/c-rigor-gate/issues/110) |
| <a name="txt-09"></a>[TXT-09](catalog.md#txt-09) | Segmentation and display width | T2 | G gap | test | [#110](https://github.com/Mivr/c-rigor-gate/issues/110) |
| <a name="txt-10"></a>[TXT-10](catalog.md#txt-10) | Bidirectional text and bidi-control spoofing | T2 | G gap | rule | [#111](https://github.com/Mivr/c-rigor-gate/issues/111) |
| <a name="txt-11"></a>[TXT-11](catalog.md#txt-11) | Confusable identifiers | T2 | G gap | test | [#111](https://github.com/Mivr/c-rigor-gate/issues/111) |
| <a name="txt-12"></a>[TXT-12](catalog.md#txt-12) | Missing glyphs in fixed fonts or code pages | T0 | G gap | rule | [#108](https://github.com/Mivr/c-rigor-gate/issues/108) |
| <a name="txt-13"></a>[TXT-13](catalog.md#txt-13) | Lossy transcoding to legacy code pages | T1 | G gap | test | [#112](https://github.com/Mivr/c-rigor-gate/issues/112) |
| <a name="txt-14"></a>[TXT-14](catalog.md#txt-14) | Translated text overflowing UI layout | T2 | G gap | test | [#113](https://github.com/Mivr/c-rigor-gate/issues/113) |
| <a name="txt-15"></a>[TXT-15](catalog.md#txt-15) | Name and address model too narrow | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="tim"></a>
## TIM — Time and calendar

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="tim-01"></a>[TIM-01](catalog.md#tim-01) | Wall clock used for intervals | T0 | P partial | rule | [#114](https://github.com/Mivr/c-rigor-gate/issues/114), [#126](https://github.com/Mivr/c-rigor-gate/issues/126) |
| <a name="tim-02"></a>[TIM-02](catalog.md#tim-02) | Tick counter rollover | T0 | G gap | rule | [#73](https://github.com/Mivr/c-rigor-gate/issues/73), [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| <a name="tim-03"></a>[TIM-03](catalog.md#tim-03) | Epoch overflow (Y2038 and others) | T0 | P partial | rule | [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| <a name="tim-04"></a>[TIM-04](catalog.md#tim-04) | Time-zone mishandling | T2 | G gap | test | [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| <a name="tim-05"></a>[TIM-05](catalog.md#tim-05) | DST gaps and overlaps | T2 | G gap | test | [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| <a name="tim-06"></a>[TIM-06](catalog.md#tim-06) | Calendar arithmetic edge cases | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| <a name="tim-07"></a>[TIM-07](catalog.md#tim-07) | Timestamp parsing, formatting and precision | T2 | G gap | test | [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| <a name="tim-08"></a>[TIM-08](catalog.md#tim-08) | Duration unit confusion | T0 | G gap | rule | [#73](https://github.com/Mivr/c-rigor-gate/issues/73) |
| <a name="tim-09"></a>[TIM-09](catalog.md#tim-09) | Leap seconds | T2 | P partial | adopt | [#126](https://github.com/Mivr/c-rigor-gate/issues/126), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="tim-10"></a>[TIM-10](catalog.md#tim-10) | Clock drift on one node | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="tim-11"></a>[TIM-11](catalog.md#tim-11) | Wall clock not yet valid | T2 | G gap | test | [#126](https://github.com/Mivr/c-rigor-gate/issues/126) |
| <a name="tim-12"></a>[TIM-12](catalog.md#tim-12) | Timer granularity and sleep precision | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="tim-13"></a>[TIM-13](catalog.md#tim-13) | Direct clock access blocks deterministic testing | T0 | C covered | — | — |

<a name="port"></a>
## PORT — Portability, compatibility and interoperability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="port-01"></a>[PORT-01](catalog.md#port-01) | Implementation-defined integer widths | T0 | G gap | rule | [#47](https://github.com/Mivr/c-rigor-gate/issues/47) |
| <a name="port-02"></a>[PORT-02](catalog.md#port-02) | Plain char signedness | T0 | P partial | rule | [#48](https://github.com/Mivr/c-rigor-gate/issues/48), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| <a name="port-03"></a>[PORT-03](catalog.md#port-03) | Endianness in external formats | T0 | G gap | rule | [#105](https://github.com/Mivr/c-rigor-gate/issues/105) |
| <a name="port-04"></a>[PORT-04](catalog.md#port-04) | Layout, padding and bit-fields in external formats | T0 | G gap | rule | [#105](https://github.com/Mivr/c-rigor-gate/issues/105) |
| <a name="port-05"></a>[PORT-05](catalog.md#port-05) | Implementation-defined language behaviour | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#70](https://github.com/Mivr/c-rigor-gate/issues/70), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="port-06"></a>[PORT-06](catalog.md#port-06) | Reliance on compiler extensions | T0 | P partial | rule | [#45](https://github.com/Mivr/c-rigor-gate/issues/45) |
| <a name="port-07"></a>[PORT-07](catalog.md#port-07) | Compiler-to-compiler behaviour differences | T2 | G gap | test | [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| <a name="port-08"></a>[PORT-08](catalog.md#port-08) | libc differences | T0 | C covered | — | — |
| <a name="port-09"></a>[PORT-09](catalog.md#port-09) | OS API differences | T2 | P partial | test | [#49](https://github.com/Mivr/c-rigor-gate/issues/49) |
| <a name="port-10"></a>[PORT-10](catalog.md#port-10) | ABI and toolchain mismatch | T0 | C covered | — | — |
| <a name="port-11"></a>[PORT-11](catalog.md#port-11) | Persistent-format incompatibility | T2 | G gap | test | [#192](https://github.com/Mivr/c-rigor-gate/issues/192) |
| <a name="port-12"></a>[PORT-12](catalog.md#port-12) | Protocol version skew | T2 | G gap | test | [#192](https://github.com/Mivr/c-rigor-gate/issues/192) |
| <a name="port-13"></a>[PORT-13](catalog.md#port-13) | CPU and hardware variation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="port-14"></a>[PORT-14](catalog.md#port-14) | Device and OS-version fragmentation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="port-15"></a>[PORT-15](catalog.md#port-15) | GPU driver and shader-compiler variation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="port-16"></a>[PORT-16](catalog.md#port-16) | File-name portability | T2 | G gap | test | [#103](https://github.com/Mivr/c-rigor-gate/issues/103) |

<a name="bld"></a>
## BLD — Build, toolchain and supply chain

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="bld-01"></a>[BLD-01](catalog.md#bld-01) | Non-reproducible build | T2 | P partial | rule | [#229](https://github.com/Mivr/c-rigor-gate/issues/229), [#230](https://github.com/Mivr/c-rigor-gate/issues/230) |
| <a name="bld-02"></a>[BLD-02](catalog.md#bld-02) | Toolchain or flag drift; tested build differs from shipped build | T2 | P partial | test | [#228](https://github.com/Mivr/c-rigor-gate/issues/228) |
| <a name="bld-03"></a>[BLD-03](catalog.md#bld-03) | Compiler crash or compile-time blowup | T2 | C covered | — | — |
| <a name="bld-04"></a>[BLD-04](catalog.md#bld-04) | Weakened diagnostics or run-time checks | T0 | C covered | — | — |
| <a name="bld-05"></a>[BLD-05](catalog.md#bld-05) | Third-party dependency risk | T2 | P partial | rule | [#231](https://github.com/Mivr/c-rigor-gate/issues/231) |
| <a name="bld-06"></a>[BLD-06](catalog.md#bld-06) | Build tampering and provenance gap | T2 | P partial | rule | [#230](https://github.com/Mivr/c-rigor-gate/issues/230) |
| <a name="bld-07"></a>[BLD-07](catalog.md#bld-07) | Link-time conflicts | T0 | C covered | — | — |
| <a name="bld-08"></a>[BLD-08](catalog.md#bld-08) | Generated-code drift | T0 | P partial | rule | [#232](https://github.com/Mivr/c-rigor-gate/issues/232) |
| <a name="bld-09"></a>[BLD-09](catalog.md#bld-09) | Compliance edits that introduce defects | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#270](https://github.com/Mivr/c-rigor-gate/issues/270) |
| <a name="bld-10"></a>[BLD-10](catalog.md#bld-10) | Configuration-variant code never built | T2 | P partial | test | [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#233](https://github.com/Mivr/c-rigor-gate/issues/233) |

# Part B — Backend, data, distributed, operations, security

<a name="perf"></a>
## PERF — Time behaviour and efficiency

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="perf-01"></a>[PERF-01](catalog.md#perf-01) | Algorithmic complexity blow-up | T1 | P partial | analysis | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#121](https://github.com/Mivr/c-rigor-gate/issues/121), [#252](https://github.com/Mivr/c-rigor-gate/issues/252) |
| <a name="perf-02"></a>[PERF-02](catalog.md#perf-02) | Unnecessary or skippable work | T3 | P partial | measure | [#253](https://github.com/Mivr/c-rigor-gate/issues/253) |
| <a name="perf-03"></a>[PERF-03](catalog.md#perf-03) | Chatty I/O and uncoordinated calls | T2 | G gap | test | [#249](https://github.com/Mivr/c-rigor-gate/issues/249), [#254](https://github.com/Mivr/c-rigor-gate/issues/254) |
| <a name="perf-04"></a>[PERF-04](catalog.md#perf-04) | Extraneous fetching and unbounded result sets | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#252](https://github.com/Mivr/c-rigor-gate/issues/252) |
| <a name="perf-05"></a>[PERF-05](catalog.md#perf-05) | Memory-hierarchy inefficiency | T3 | G gap | measure | [#255](https://github.com/Mivr/c-rigor-gate/issues/255) |
| <a name="perf-06"></a>[PERF-06](catalog.md#perf-06) | Lock contention and convoys | T0 | P partial | rule | [#92](https://github.com/Mivr/c-rigor-gate/issues/92), [#93](https://github.com/Mivr/c-rigor-gate/issues/93), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| <a name="perf-07"></a>[PERF-07](catalog.md#perf-07) | Blocking call on the request path | T0 | P partial | rule | [#92](https://github.com/Mivr/c-rigor-gate/issues/92), [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| <a name="perf-08"></a>[PERF-08](catalog.md#perf-08) | Head-of-line blocking | T3 | G gap | measure | [#180](https://github.com/Mivr/c-rigor-gate/issues/180), [#251](https://github.com/Mivr/c-rigor-gate/issues/251) |
| <a name="perf-09"></a>[PERF-09](catalog.md#perf-09) | Tail-latency amplification by fan-out | T3 | G gap | measure | [#249](https://github.com/Mivr/c-rigor-gate/issues/249), [#251](https://github.com/Mivr/c-rigor-gate/issues/251) |
| <a name="perf-10"></a>[PERF-10](catalog.md#perf-10) | Background-work interference | T3 | G gap | measure | [#251](https://github.com/Mivr/c-rigor-gate/issues/251) |
| <a name="perf-11"></a>[PERF-11](catalog.md#perf-11) | Slow process start | T3 | G gap | measure | [#250](https://github.com/Mivr/c-rigor-gate/issues/250) |
| <a name="perf-12"></a>[PERF-12](catalog.md#perf-12) | Performance regression across releases | T2 | P partial | test | [#252](https://github.com/Mivr/c-rigor-gate/issues/252), [#253](https://github.com/Mivr/c-rigor-gate/issues/253) |
| <a name="perf-13"></a>[PERF-13](catalog.md#perf-13) | Mis-sized tuning constants | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="perf-14"></a>[PERF-14](catalog.md#perf-14) | Workload mismatch | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="perf-15"></a>[PERF-15](catalog.md#perf-15) | Per-request setup overhead | T2 | G gap | test | [#91](https://github.com/Mivr/c-rigor-gate/issues/91), [#254](https://github.com/Mivr/c-rigor-gate/issues/254) |
| <a name="perf-16"></a>[PERF-16](catalog.md#perf-16) | Platform-induced latency variance | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="perf-17"></a>[PERF-17](catalog.md#perf-17) | Excess copying and serialisation cost | T3 | P partial | measure | [#253](https://github.com/Mivr/c-rigor-gate/issues/253) |

<a name="res"></a>
## RES — Resource bounds and exhaustion (non-heap)

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="res-01"></a>[RES-01](catalog.md#res-01) | File-descriptor and socket exhaustion | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| <a name="res-02"></a>[RES-02](catalog.md#res-02) | Handle leaks on error paths | T2 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| <a name="res-03"></a>[RES-03](catalog.md#res-03) | Thread and process exhaustion | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#91](https://github.com/Mivr/c-rigor-gate/issues/91), [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| <a name="res-04"></a>[RES-04](catalog.md#res-04) | Slot hoarding by slow or stuck operations | T0 | G gap | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178), [#181](https://github.com/Mivr/c-rigor-gate/issues/181) |
| <a name="res-05"></a>[RES-05](catalog.md#res-05) | Disk exhaustion from data growth | T3 | G gap | measure | [#256](https://github.com/Mivr/c-rigor-gate/issues/256) |
| <a name="res-06"></a>[RES-06](catalog.md#res-06) | Unbounded log, WAL and temp growth | T0 | G gap | rule | [#194](https://github.com/Mivr/c-rigor-gate/issues/194), [#240](https://github.com/Mivr/c-rigor-gate/issues/240), [#256](https://github.com/Mivr/c-rigor-gate/issues/256) |
| <a name="res-07"></a>[RES-07](catalog.md#res-07) | Unbounded queue and buffer growth | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#179](https://github.com/Mivr/c-rigor-gate/issues/179), [#194](https://github.com/Mivr/c-rigor-gate/issues/194) |
| <a name="res-08"></a>[RES-08](catalog.md#res-08) | Inode exhaustion | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#194](https://github.com/Mivr/c-rigor-gate/issues/194), [#256](https://github.com/Mivr/c-rigor-gate/issues/256) |
| <a name="res-09"></a>[RES-09](catalog.md#res-09) | ID and counter exhaustion and wraparound | T0 | P partial | rule | [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| <a name="res-10"></a>[RES-10](catalog.md#res-10) | Software aging | T3 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#256](https://github.com/Mivr/c-rigor-gate/issues/256), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="res-11"></a>[RES-11](catalog.md#res-11) | Kernel table and limit exhaustion | T2 | G gap | rule | [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| <a name="res-12"></a>[RES-12](catalog.md#res-12) | External quota exhaustion | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="res-13"></a>[RES-13](catalog.md#res-13) | Mishandled exhaustion errors | T2 | P partial | adopt | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |

<a name="cap"></a>
## CAP — Load, capacity and scalability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="cap-01"></a>[CAP-01](catalog.md#cap-01) | Unbounded admission | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#179](https://github.com/Mivr/c-rigor-gate/issues/179), [#182](https://github.com/Mivr/c-rigor-gate/issues/182) |
| <a name="cap-02"></a>[CAP-02](catalog.md#cap-02) | Goodput collapse from shedding cost | T3 | G gap | measure | [#182](https://github.com/Mivr/c-rigor-gate/issues/182), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| <a name="cap-03"></a>[CAP-03](catalog.md#cap-03) | Insurmountable backlog | T0 | G gap | rule | [#180](https://github.com/Mivr/c-rigor-gate/issues/180) |
| <a name="cap-04"></a>[CAP-04](catalog.md#cap-04) | Retry amplification and retry storms | T0 | G gap | rule | [#183](https://github.com/Mivr/c-rigor-gate/issues/183) |
| <a name="cap-05"></a>[CAP-05](catalog.md#cap-05) | Metastable failure | T3 | G gap | measure | [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| <a name="cap-06"></a>[CAP-06](catalog.md#cap-06) | Vicious cycles from recovery work | T3 | G gap | measure | [#183](https://github.com/Mivr/c-rigor-gate/issues/183), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| <a name="cap-07"></a>[CAP-07](catalog.md#cap-07) | Synchronised timers and thundering herd | T0 | G gap | rule | [#184](https://github.com/Mivr/c-rigor-gate/issues/184) |
| <a name="cap-08"></a>[CAP-08](catalog.md#cap-08) | Post-outage reconnect and re-replication storm | T3 | G gap | measure | [#184](https://github.com/Mivr/c-rigor-gate/issues/184), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| <a name="cap-09"></a>[CAP-09](catalog.md#cap-09) | Cache stampede on one key | T0 | G gap | rule | [#185](https://github.com/Mivr/c-rigor-gate/issues/185) |
| <a name="cap-10"></a>[CAP-10](catalog.md#cap-10) | Capacity-cache dependence and cold start | T3 | G gap | measure | [#185](https://github.com/Mivr/c-rigor-gate/issues/185), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| <a name="cap-11"></a>[CAP-11](catalog.md#cap-11) | Subsequent overload from inconsistent shedding | T2 | G gap | test | [#186](https://github.com/Mivr/c-rigor-gate/issues/186) |
| <a name="cap-12"></a>[CAP-12](catalog.md#cap-12) | Failover load concentration | T3 | G gap | measure | [#188](https://github.com/Mivr/c-rigor-gate/issues/188) |
| <a name="cap-13"></a>[CAP-13](catalog.md#cap-13) | Health-check-driven cascade | T3 | G gap | measure | [#188](https://github.com/Mivr/c-rigor-gate/issues/188) |
| <a name="cap-14"></a>[CAP-14](catalog.md#cap-14) | Scale-dependent loops | T2 | P partial | test | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#121](https://github.com/Mivr/c-rigor-gate/issues/121), [#249](https://github.com/Mivr/c-rigor-gate/issues/249), [#252](https://github.com/Mivr/c-rigor-gate/issues/252) |
| <a name="cap-15"></a>[CAP-15](catalog.md#cap-15) | Membership-change failures | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130) |
| <a name="cap-16"></a>[CAP-16](catalog.md#cap-16) | Failure-detector flapping under load | T3 | G gap | measure | [#188](https://github.com/Mivr/c-rigor-gate/issues/188) |
| <a name="cap-17"></a>[CAP-17](catalog.md#cap-17) | Hot keys and skew | T3 | G gap | measure | [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| <a name="cap-18"></a>[CAP-18](catalog.md#cap-18) | Noisy neighbour inside the service | T0 | G gap | rule | [#181](https://github.com/Mivr/c-rigor-gate/issues/181) |
| <a name="cap-19"></a>[CAP-19](catalog.md#cap-19) | Self-inflicted incast | T0 | G gap | rule | [#249](https://github.com/Mivr/c-rigor-gate/issues/249) |
| <a name="cap-20"></a>[CAP-20](catalog.md#cap-20) | Autoscaling failure | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="cap-21"></a>[CAP-21](catalog.md#cap-21) | Capacity-planning and risk-assessment error | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="dis"></a>
## DIS — Distributed-system correctness under faults

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="dis-01"></a>[DIS-01](catalog.md#dis-01) | Complete network partition mishandled | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="dis-02"></a>[DIS-02](catalog.md#dis-02) | Partial and asymmetric partition | T2 | G gap | test | [#127](https://github.com/Mivr/c-rigor-gate/issues/127) |
| <a name="dis-03"></a>[DIS-03](catalog.md#dis-03) | Leader election flaws and split brain | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130) |
| <a name="dis-04"></a>[DIS-04](catalog.md#dis-04) | Lease or lock used past expiry | T0 | G gap | rule | [#191](https://github.com/Mivr/c-rigor-gate/issues/191) |
| <a name="dis-05"></a>[DIS-05](catalog.md#dis-05) | Unhandled message in protocol state | T0 | P partial | rule | [#51](https://github.com/Mivr/c-rigor-gate/issues/51) |
| <a name="dis-06"></a>[DIS-06](catalog.md#dis-06) | Message-ordering and atomicity races | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#128](https://github.com/Mivr/c-rigor-gate/issues/128), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="dis-07"></a>[DIS-07](catalog.md#dis-07) | Duplicate delivery without idempotency | T0 | G gap | rule | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#190](https://github.com/Mivr/c-rigor-gate/issues/190) |
| <a name="dis-08"></a>[DIS-08](catalog.md#dis-08) | Crash window between external effect and record | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#190](https://github.com/Mivr/c-rigor-gate/issues/190), [#193](https://github.com/Mivr/c-rigor-gate/issues/193), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="dis-09"></a>[DIS-09](catalog.md#dis-09) | Missing timeout | T0 | P partial | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| <a name="dis-10"></a>[DIS-10](catalog.md#dis-10) | Misused timeout value | T2 | G gap | test | [#189](https://github.com/Mivr/c-rigor-gate/issues/189) |
| <a name="dis-11"></a>[DIS-11](catalog.md#dis-11) | Deadline not propagated | T0 | G gap | rule | [#186](https://github.com/Mivr/c-rigor-gate/issues/186) |
| <a name="dis-12"></a>[DIS-12](catalog.md#dis-12) | Retry semantic errors | T2 | G gap | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#183](https://github.com/Mivr/c-rigor-gate/issues/183) |
| <a name="dis-13"></a>[DIS-13](catalog.md#dis-13) | Gray failure | T2 | G gap | test | [#94](https://github.com/Mivr/c-rigor-gate/issues/94), [#127](https://github.com/Mivr/c-rigor-gate/issues/127) |
| <a name="dis-14"></a>[DIS-14](catalog.md#dis-14) | Partial failure inside a live process | T2 | P partial | adopt | [#94](https://github.com/Mivr/c-rigor-gate/issues/94), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#178](https://github.com/Mivr/c-rigor-gate/issues/178), [#181](https://github.com/Mivr/c-rigor-gate/issues/181), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="dis-15"></a>[DIS-15](catalog.md#dis-15) | Fail-slow components and limplock | T2 | G gap | test | [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#189](https://github.com/Mivr/c-rigor-gate/issues/189) |
| <a name="dis-16"></a>[DIS-16](catalog.md#dis-16) | Silent non-fail-stop failure | T2 | P partial | adopt | [#85](https://github.com/Mivr/c-rigor-gate/issues/85), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285), [#286](https://github.com/Mivr/c-rigor-gate/issues/286) |
| <a name="dis-17"></a>[DIS-17](catalog.md#dis-17) | Weak-isolation anomalies | T0 | G gap | rule | [#93](https://github.com/Mivr/c-rigor-gate/issues/93) |
| <a name="dis-18"></a>[DIS-18](catalog.md#dis-18) | Feral invariant races | T0 | G gap | rule | [#93](https://github.com/Mivr/c-rigor-gate/issues/93) |
| <a name="dis-19"></a>[DIS-19](catalog.md#dis-19) | Dependency violates its claimed consistency | T2 | G gap | test | [#131](https://github.com/Mivr/c-rigor-gate/issues/131) |
| <a name="dis-20"></a>[DIS-20](catalog.md#dis-20) | Stale or non-linearisable reads | T2 | G gap | test | [#131](https://github.com/Mivr/c-rigor-gate/issues/131) |
| <a name="dis-21"></a>[DIS-21](catalog.md#dis-21) | Resurrected deleted data | T2 | G gap | test | [#131](https://github.com/Mivr/c-rigor-gate/issues/131) |
| <a name="dis-22"></a>[DIS-22](catalog.md#dis-22) | Promised guarantee the fault model forbids | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="dis-23"></a>[DIS-23](catalog.md#dis-23) | Ordering by cross-node wall clock | T0 | G gap | rule | [#116](https://github.com/Mivr/c-rigor-gate/issues/116) |
| <a name="dis-24"></a>[DIS-24](catalog.md#dis-24) | Cross-system interaction failure | T2 | P partial | adopt | [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#287](https://github.com/Mivr/c-rigor-gate/issues/287) |
| <a name="dis-25"></a>[DIS-25](catalog.md#dis-25) | Integration-point failure | T2 | P partial | adopt | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="dis-26"></a>[DIS-26](catalog.md#dis-26) | Layer cycles and distributed deadlock | T0 | P partial | rule | [#261](https://github.com/Mivr/c-rigor-gate/issues/261) |
| <a name="dis-27"></a>[DIS-27](catalog.md#dis-27) | Byzantine behaviour outside the fault model | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="dur"></a>
## DUR — Data integrity and durability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="dur-01"></a>[DUR-01](catalog.md#dur-01) | Crash-consistency protocol error | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#197](https://github.com/Mivr/c-rigor-gate/issues/197), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="dur-02"></a>[DUR-02](catalog.md#dur-02) | Acknowledged before durable | T0 | P partial | rule | [#193](https://github.com/Mivr/c-rigor-gate/issues/193), [#195](https://github.com/Mivr/c-rigor-gate/issues/195) |
| <a name="dur-03"></a>[DUR-03](catalog.md#dur-03) | Retried fsync or write failure | T0 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#195](https://github.com/Mivr/c-rigor-gate/issues/195) |
| <a name="dur-04"></a>[DUR-04](catalog.md#dur-04) | Torn or partial write accepted | T0 | G gap | rule | [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#197](https://github.com/Mivr/c-rigor-gate/issues/197) |
| <a name="dur-05"></a>[DUR-05](catalog.md#dur-05) | Silent storage corruption accepted | T0 | G gap | rule | [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| <a name="dur-06"></a>[DUR-06](catalog.md#dur-06) | Latent errors found only at reconstruction | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="dur-07"></a>[DUR-07](catalog.md#dur-07) | DRAM errors corrupting data | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="dur-08"></a>[DUR-08](catalog.md#dur-08) | Silent CPU computation errors | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="dur-09"></a>[DUR-09](catalog.md#dur-09) | Unchecksummed hop | T2 | P partial | test | [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| <a name="dur-10"></a>[DUR-10](catalog.md#dur-10) | Corruption handling defeats redundancy | T2 | G gap | test | [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| <a name="dur-11"></a>[DUR-11](catalog.md#dur-11) | Lost acknowledged write on failover | T0 | G gap | rule | [#131](https://github.com/Mivr/c-rigor-gate/issues/131), [#193](https://github.com/Mivr/c-rigor-gate/issues/193) |
| <a name="dur-12"></a>[DUR-12](catalog.md#dur-12) | Replica divergence from nondeterminism | T0 | P partial | rule | [#132](https://github.com/Mivr/c-rigor-gate/issues/132), [#199](https://github.com/Mivr/c-rigor-gate/issues/199) |
| <a name="dur-13"></a>[DUR-13](catalog.md#dur-13) | Replica inconsistency from operational protocols | T2 | G gap | test | [#132](https://github.com/Mivr/c-rigor-gate/issues/132) |
| <a name="dur-14"></a>[DUR-14](catalog.md#dur-14) | Persisted format incompatibility | T2 | G gap | test | [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#200](https://github.com/Mivr/c-rigor-gate/issues/200) |
| <a name="dur-15"></a>[DUR-15](catalog.md#dur-15) | Data migration failure | T2 | G gap | test | [#201](https://github.com/Mivr/c-rigor-gate/issues/201) |
| <a name="dur-16"></a>[DUR-16](catalog.md#dur-16) | Backup not restorable in time | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="dur-17"></a>[DUR-17](catalog.md#dur-17) | Creeping data loss from bugs or bulk operations | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="dur-18"></a>[DUR-18](catalog.md#dur-18) | Correlated device failures | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="rec"></a>
## REC — Recovery, restart and availability mechanics

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="rec-01"></a>[REC-01](catalog.md#rec-01) | Crash-recovery logic error | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#128](https://github.com/Mivr/c-rigor-gate/issues/128), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="rec-02"></a>[REC-02](catalog.md#rec-02) | Fault during recovery | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#128](https://github.com/Mivr/c-rigor-gate/issues/128), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="rec-03"></a>[REC-03](catalog.md#rec-03) | Leftover state after crash | T0 | P partial | rule | [#194](https://github.com/Mivr/c-rigor-gate/issues/194) |
| <a name="rec-04"></a>[REC-04](catalog.md#rec-04) | Restart loop on poison input or state | T2 | P partial | adopt | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#133](https://github.com/Mivr/c-rigor-gate/issues/133), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="rec-05"></a>[REC-05](catalog.md#rec-05) | Common-mode bug after failover | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130), [#132](https://github.com/Mivr/c-rigor-gate/issues/132) |
| <a name="rec-06"></a>[REC-06](catalog.md#rec-06) | Failover never or wrongly triggers | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130) |
| <a name="rec-07"></a>[REC-07](catalog.md#rec-07) | Untested fallback or degraded path | T2 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81) |
| <a name="rec-08"></a>[REC-08](catalog.md#rec-08) | Slow recovery and state rebuild | T3 | G gap | measure | [#250](https://github.com/Mivr/c-rigor-gate/issues/250) |
| <a name="rec-09"></a>[REC-09](catalog.md#rec-09) | Single point of failure | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="rec-10"></a>[REC-10](catalog.md#rec-10) | Shared fate and large blast radius | T0 | G gap | rule | [#261](https://github.com/Mivr/c-rigor-gate/issues/261) |
| <a name="rec-11"></a>[REC-11](catalog.md#rec-11) | Shutdown-path bugs and dropped in-flight work | T0 | P partial | rule | [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#190](https://github.com/Mivr/c-rigor-gate/issues/190) |
| <a name="rec-12"></a>[REC-12](catalog.md#rec-12) | No defined degraded mode | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="ops"></a>
## OPS — Configuration, deployment, upgrade and operations

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="ops-01"></a>[OPS-01](catalog.md#ops-01) | Misconfiguration silently accepted | T0 | G gap | rule | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#243](https://github.com/Mivr/c-rigor-gate/issues/243) |
| <a name="ops-02"></a>[OPS-02](catalog.md#ops-02) | Valid but wrong configuration change | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ops-03"></a>[OPS-03](catalog.md#ops-03) | Unsafe operational defaults | T0 | G gap | rule | [#243](https://github.com/Mivr/c-rigor-gate/issues/243) |
| <a name="ops-04"></a>[OPS-04](catalog.md#ops-04) | Mixed-version wire incompatibility | T2 | G gap | test | [#200](https://github.com/Mivr/c-rigor-gate/issues/200) |
| <a name="ops-05"></a>[OPS-05](catalog.md#ops-05) | Broken upgrade procedure | T2 | G gap | test | [#201](https://github.com/Mivr/c-rigor-gate/issues/201) |
| <a name="ops-06"></a>[OPS-06](catalog.md#ops-06) | Rollback impossible after format change | T2 | G gap | test | [#200](https://github.com/Mivr/c-rigor-gate/issues/200) |
| <a name="ops-07"></a>[OPS-07](catalog.md#ops-07) | Config and code version skew, flag reuse | T0 | P partial | rule | [#244](https://github.com/Mivr/c-rigor-gate/issues/244) |
| <a name="ops-08"></a>[OPS-08](catalog.md#ops-08) | Untested flag combinations and stale flags | T2 | P partial | test | [#206](https://github.com/Mivr/c-rigor-gate/issues/206), [#245](https://github.com/Mivr/c-rigor-gate/issues/245) |
| <a name="ops-09"></a>[OPS-09](catalog.md#ops-09) | Control-plane dependence | T0 | P partial | rule | [#261](https://github.com/Mivr/c-rigor-gate/issues/261) |
| <a name="ops-10"></a>[OPS-10](catalog.md#ops-10) | Simultaneous global rollout | T0 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ops-11"></a>[OPS-11](catalog.md#ops-11) | Certificate and credential expiry | T2 | G gap | test | [#207](https://github.com/Mivr/c-rigor-gate/issues/207) |
| <a name="ops-12"></a>[OPS-12](catalog.md#ops-12) | Operator error | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ops-13"></a>[OPS-13](catalog.md#ops-13) | Maintenance operation failure | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ops-14"></a>[OPS-14](catalog.md#ops-14) | Environment drift and hidden host dependence | T2 | P partial | rule | [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| <a name="ops-15"></a>[OPS-15](catalog.md#ops-15) | Cross-system configuration incoherence | T2 | G gap | test | [#246](https://github.com/Mivr/c-rigor-gate/issues/246) |

<a name="obs"></a>
## OBS — Observability and diagnosability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="obs-01"></a>[OBS-01](catalog.md#obs-01) | Missing alert | T2 | G gap | test | [#85](https://github.com/Mivr/c-rigor-gate/issues/85) |
| <a name="obs-02"></a>[OBS-02](catalog.md#obs-02) | Saturation and metrics gaps | T0 | G gap | rule | [#238](https://github.com/Mivr/c-rigor-gate/issues/238) |
| <a name="obs-03"></a>[OBS-03](catalog.md#obs-03) | Missing or misleading error message | T2 | P partial | test | [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#85](https://github.com/Mivr/c-rigor-gate/issues/85) |
| <a name="obs-04"></a>[OBS-04](catalog.md#obs-04) | Health check that lies | T2 | G gap | test | [#94](https://github.com/Mivr/c-rigor-gate/issues/94) |
| <a name="obs-05"></a>[OBS-05](catalog.md#obs-05) | No request correlation | T0 | G gap | rule | [#186](https://github.com/Mivr/c-rigor-gate/issues/186) |
| <a name="obs-06"></a>[OBS-06](catalog.md#obs-06) | Non-reproducible failure | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#239](https://github.com/Mivr/c-rigor-gate/issues/239), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="obs-07"></a>[OBS-07](catalog.md#obs-07) | Log storm | T0 | P partial | rule | [#240](https://github.com/Mivr/c-rigor-gate/issues/240) |
| <a name="obs-08"></a>[OBS-08](catalog.md#obs-08) | Log injection and unparseable logs | T0 | P partial | rule | [#241](https://github.com/Mivr/c-rigor-gate/issues/241) |
| <a name="obs-09"></a>[OBS-09](catalog.md#obs-09) | Missing audit trail | T2 | G gap | test | [#208](https://github.com/Mivr/c-rigor-gate/issues/208), [#226](https://github.com/Mivr/c-rigor-gate/issues/226) |
| <a name="obs-10"></a>[OBS-10](catalog.md#obs-10) | Missing crash diagnostics | T2 | G gap | test | [#242](https://github.com/Mivr/c-rigor-gate/issues/242) |
| <a name="obs-11"></a>[OBS-11](catalog.md#obs-11) | Metric cardinality explosion | T0 | G gap | rule | [#238](https://github.com/Mivr/c-rigor-gate/issues/238) |
| <a name="obs-12"></a>[OBS-12](catalog.md#obs-12) | Alert fatigue | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="sec"></a>
## SEC — Security (beyond memory safety and input parsing)

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="sec-01"></a>[SEC-01](catalog.md#sec-01) | Missing authentication | T0 | G gap | rule | [#208](https://github.com/Mivr/c-rigor-gate/issues/208) |
| <a name="sec-02"></a>[SEC-02](catalog.md#sec-02) | Weak authentication mechanics | T2 | G gap | test | [#210](https://github.com/Mivr/c-rigor-gate/issues/210) |
| <a name="sec-03"></a>[SEC-03](catalog.md#sec-03) | Missing authorisation check | T0 | G gap | rule | [#209](https://github.com/Mivr/c-rigor-gate/issues/209) |
| <a name="sec-04"></a>[SEC-04](catalog.md#sec-04) | Incorrect authorisation policy | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="sec-05"></a>[SEC-05](catalog.md#sec-05) | Session management errors | T2 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#211](https://github.com/Mivr/c-rigor-gate/issues/211) |
| <a name="sec-06"></a>[SEC-06](catalog.md#sec-06) | Token validation errors | T2 | G gap | test | [#212](https://github.com/Mivr/c-rigor-gate/issues/212) |
| <a name="sec-07"></a>[SEC-07](catalog.md#sec-07) | Cryptographic algorithm and mode misuse | T0 | P partial | rule | [#213](https://github.com/Mivr/c-rigor-gate/issues/213) |
| <a name="sec-08"></a>[SEC-08](catalog.md#sec-08) | Insufficient randomness | T0 | P partial | rule | [#214](https://github.com/Mivr/c-rigor-gate/issues/214) |
| <a name="sec-09"></a>[SEC-09](catalog.md#sec-09) | Hard-coded or mishandled secrets | T2 | G gap | rule | [#215](https://github.com/Mivr/c-rigor-gate/issues/215), [#216](https://github.com/Mivr/c-rigor-gate/issues/216) |
| <a name="sec-10"></a>[SEC-10](catalog.md#sec-10) | Secrets in logs and error messages | T0 | G gap | rule | [#216](https://github.com/Mivr/c-rigor-gate/issues/216), [#217](https://github.com/Mivr/c-rigor-gate/issues/217) |
| <a name="sec-11"></a>[SEC-11](catalog.md#sec-11) | Timing side channels | T1 | G gap | analysis | [#218](https://github.com/Mivr/c-rigor-gate/issues/218) |
| <a name="sec-12"></a>[SEC-12](catalog.md#sec-12) | Microarchitectural and transient-execution leakage | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="sec-13"></a>[SEC-13](catalog.md#sec-13) | Excess privilege and no sandbox | T0 | G gap | rule | [#219](https://github.com/Mivr/c-rigor-gate/issues/219) |
| <a name="sec-14"></a>[SEC-14](catalog.md#sec-14) | Incorrect file permissions | T0 | P partial | rule | [#205](https://github.com/Mivr/c-rigor-gate/issues/205) |
| <a name="sec-15"></a>[SEC-15](catalog.md#sec-15) | Path traversal and SSRF | T0 | P partial | rule | [#205](https://github.com/Mivr/c-rigor-gate/issues/205), [#219](https://github.com/Mivr/c-rigor-gate/issues/219) |
| <a name="sec-16"></a>[SEC-16](catalog.md#sec-16) | Client-driven resource exhaustion | T0 | P partial | rule | [#121](https://github.com/Mivr/c-rigor-gate/issues/121), [#181](https://github.com/Mivr/c-rigor-gate/issues/181), [#182](https://github.com/Mivr/c-rigor-gate/issues/182) |
| <a name="sec-17"></a>[SEC-17](catalog.md#sec-17) | Volumetric DDoS | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="sec-18"></a>[SEC-18](catalog.md#sec-18) | Insecure defaults and non-release config | T0 | P partial | rule | [#206](https://github.com/Mivr/c-rigor-gate/issues/206), [#243](https://github.com/Mivr/c-rigor-gate/issues/243) |
| <a name="sec-19"></a>[SEC-19](catalog.md#sec-19) | Missing TLS verification | T0 | P partial | rule | [#220](https://github.com/Mivr/c-rigor-gate/issues/220) |
| <a name="sec-20"></a>[SEC-20](catalog.md#sec-20) | Run-time trust in unsigned code or content | T0 | P partial | rule | [#221](https://github.com/Mivr/c-rigor-gate/issues/221) |
| <a name="sec-21"></a>[SEC-21](catalog.md#sec-21) | Fail-open security decision | T0 | P partial | rule | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#222](https://github.com/Mivr/c-rigor-gate/issues/222) |
| <a name="sec-22"></a>[SEC-22](catalog.md#sec-22) | Abuse of sensitive business flows | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="sec-23"></a>[SEC-23](catalog.md#sec-23) | Stale or undocumented endpoints | T2 | G gap | test | [#208](https://github.com/Mivr/c-rigor-gate/issues/208) |

<a name="prv"></a>
## PRV — Privacy, compliance and audit

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="prv-01"></a>[PRV-01](catalog.md#prv-01) | Over-exposure in responses | T0 | G gap | rule | [#223](https://github.com/Mivr/c-rigor-gate/issues/223) |
| <a name="prv-02"></a>[PRV-02](catalog.md#prv-02) | Personal data in logs, traces and dumps | T0 | G gap | rule | [#216](https://github.com/Mivr/c-rigor-gate/issues/216), [#217](https://github.com/Mivr/c-rigor-gate/issues/217) |
| <a name="prv-03"></a>[PRV-03](catalog.md#prv-03) | Retention exceeded | T2 | G gap | test | [#224](https://github.com/Mivr/c-rigor-gate/issues/224) |
| <a name="prv-04"></a>[PRV-04](catalog.md#prv-04) | Incomplete erasure | T0 | G gap | rule | [#225](https://github.com/Mivr/c-rigor-gate/issues/225) |
| <a name="prv-05"></a>[PRV-05](catalog.md#prv-05) | Purpose and consent not enforced | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="prv-06"></a>[PRV-06](catalog.md#prv-06) | Tamperable audit trail | T0 | G gap | rule | [#226](https://github.com/Mivr/c-rigor-gate/issues/226) |
| <a name="prv-07"></a>[PRV-07](catalog.md#prv-07) | Regulatory record-keeping failure | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#193](https://github.com/Mivr/c-rigor-gate/issues/193), [#226](https://github.com/Mivr/c-rigor-gate/issues/226), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| <a name="prv-08"></a>[PRV-08](catalog.md#prv-08) | Data residency violation | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="prv-09"></a>[PRV-09](catalog.md#prv-09) | Licence non-compliance | T0 | P partial | rule | [#234](https://github.com/Mivr/c-rigor-gate/issues/234) |
| <a name="prv-10"></a>[PRV-10](catalog.md#prv-10) | Re-identification | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="prv-11"></a>[PRV-11](catalog.md#prv-11) | Production personal data in non-production | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="cost"></a>
## COST — Cost and sustainability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="cost-01"></a>[COST-01](catalog.md#cost-01) | Per-request cost regression | T2 | P partial | test | [#253](https://github.com/Mivr/c-rigor-gate/issues/253), [#254](https://github.com/Mivr/c-rigor-gate/issues/254) |
| <a name="cost-02"></a>[COST-02](catalog.md#cost-02) | Worst-case over-provisioning | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="cost-03"></a>[COST-03](catalog.md#cost-03) | Idle burn from polling and spinning | T0 | P partial | test | [#257](https://github.com/Mivr/c-rigor-gate/issues/257) |
| <a name="cost-04"></a>[COST-04](catalog.md#cost-04) | Unbudgeted resilience overhead | T3 | G gap | measure | [#258](https://github.com/Mivr/c-rigor-gate/issues/258) |
| <a name="cost-05"></a>[COST-05](catalog.md#cost-05) | Super-linear cost growth | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="cost-06"></a>[COST-06](catalog.md#cost-06) | Energy and carbon unmeasured | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="cost-07"></a>[COST-07](catalog.md#cost-07) | Egress and cross-zone traffic cost | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="cost-08"></a>[COST-08](catalog.md#cost-08) | Orphaned cloud resources | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="cost-09"></a>[COST-09](catalog.md#cost-09) | Verification and CI cost growth | T3 | P partial | measure | [#271](https://github.com/Mivr/c-rigor-gate/issues/271) |

# Part C — Client, embedded, real-time, human-facing, verification process

<a name="ui"></a>
## UI — UI responsiveness and rendering

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="ui-01"></a>[UI-01](catalog.md#ui-01) | Blocking call on the UI thread | T0 | P partial | rule | [#95](https://github.com/Mivr/c-rigor-gate/issues/95) |
| <a name="ui-02"></a>[UI-02](catalog.md#ui-02) | Non-terminating or unbounded event handler | T0 | P partial | analysis | [#32](https://github.com/Mivr/c-rigor-gate/issues/32), [#57](https://github.com/Mivr/c-rigor-gate/issues/57) |
| <a name="ui-03"></a>[UI-03](catalog.md#ui-03) | Platform-induced UI stall | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ui-04"></a>[UI-04](catalog.md#ui-04) | Frame-budget overrun (slow and frozen frames) | T3 | G gap | measure | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| <a name="ui-05"></a>[UI-05](catalog.md#ui-05) | Allocation or page-fault pause in the frame path | T0 | P partial | rule | [#66](https://github.com/Mivr/c-rigor-gate/issues/66) |
| <a name="ui-06"></a>[UI-06](catalog.md#ui-06) | First-use stall (asset decode or shader compile inside a frame) | T2 | G gap | test | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| <a name="ui-07"></a>[UI-07](catalog.md#ui-07) | Input-to-display latency above perception threshold | T3 | G gap | measure | [#161](https://github.com/Mivr/c-rigor-gate/issues/161) |
| <a name="ui-08"></a>[UI-08](catalog.md#ui-08) | Input applied to a stale UI state | T2 | G gap | test | [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| <a name="ui-09"></a>[UI-09](catalog.md#ui-09) | Frame pacing and judder | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ui-10"></a>[UI-10](catalog.md#ui-10) | Tearing or partial-frame presentation | T0 | P partial | rule | [#162](https://github.com/Mivr/c-rigor-gate/issues/162) |
| <a name="ui-11"></a>[UI-11](catalog.md#ui-11) | Layout shift and instability | T0 | G gap | rule | [#163](https://github.com/Mivr/c-rigor-gate/issues/163) |
| <a name="ui-12"></a>[UI-12](catalog.md#ui-12) | Per-frame cost superlinear in content | T2 | P partial | adopt | [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#288](https://github.com/Mivr/c-rigor-gate/issues/288) |
| <a name="ui-13"></a>[UI-13](catalog.md#ui-13) | Overdraw and unnecessary redraw | T2 | G gap | test | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| <a name="ui-14"></a>[UI-14](catalog.md#ui-14) | GPU, driver and platform rendering variability | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ui-15"></a>[UI-15](catalog.md#ui-15) | Missing glyphs or wrong font fallback | T0 | G gap | rule | [#108](https://github.com/Mivr/c-rigor-gate/issues/108) |
| <a name="ui-16"></a>[UI-16](catalog.md#ui-16) | Text clipping, overflow and missing wrapping | T0 | P partial | rule | [#144](https://github.com/Mivr/c-rigor-gate/issues/144), [#159](https://github.com/Mivr/c-rigor-gate/issues/159) |
| <a name="ui-17"></a>[UI-17](catalog.md#ui-17) | No immediate acknowledgement of input | T0 | G gap | rule | [#147](https://github.com/Mivr/c-rigor-gate/issues/147), [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| <a name="ui-18"></a>[UI-18](catalog.md#ui-18) | No progress indication for long operations | T0 | P partial | rule | [#51](https://github.com/Mivr/c-rigor-gate/issues/51), [#52](https://github.com/Mivr/c-rigor-gate/issues/52), [#155](https://github.com/Mivr/c-rigor-gate/issues/155) |
| <a name="ui-19"></a>[UI-19](catalog.md#ui-19) | Slow start-up and time to interactive | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="lif"></a>
## LIF — Client lifecycle, state and connectivity

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="lif-01"></a>[LIF-01](catalog.md#lif-01) | Operation invalid for the current lifecycle state | T1 | P partial | analysis | [#51](https://github.com/Mivr/c-rigor-gate/issues/51), [#52](https://github.com/Mivr/c-rigor-gate/issues/52), [#122](https://github.com/Mivr/c-rigor-gate/issues/122) |
| <a name="lif-02"></a>[LIF-02](catalog.md#lif-02) | State loss across suspend, kill or restart | T2 | P partial | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129) |
| <a name="lif-03"></a>[LIF-03](catalog.md#lif-03) | Save or cleanup tied to a callback that may not run | T1 | P partial | rule | [#202](https://github.com/Mivr/c-rigor-gate/issues/202) |
| <a name="lif-04"></a>[LIF-04](catalog.md#lif-04) | Resources not released on background or not reacquired on foreground | T1 | G gap | analysis | [#122](https://github.com/Mivr/c-rigor-gate/issues/122) |
| <a name="lif-05"></a>[LIF-05](catalog.md#lif-05) | Persisted state not migrated or validated on upgrade | T2 | P partial | adopt | [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#289](https://github.com/Mivr/c-rigor-gate/issues/289) |
| <a name="lif-06"></a>[LIF-06](catalog.md#lif-06) | Termination by platform policy | T3 | P partial | measure | [#56](https://github.com/Mivr/c-rigor-gate/issues/56), [#139](https://github.com/Mivr/c-rigor-gate/issues/139) |
| <a name="lif-07"></a>[LIF-07](catalog.md#lif-07) | Permission or capability revoked mid-run | T2 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| <a name="lif-08"></a>[LIF-08](catalog.md#lif-08) | Wrong or silent behaviour on lost or flaky connectivity | T2 | P partial | test | [#134](https://github.com/Mivr/c-rigor-gate/issues/134) |
| <a name="lif-09"></a>[LIF-09](catalog.md#lif-09) | Unsynced local changes lost | T2 | P partial | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129) |
| <a name="lif-10"></a>[LIF-10](catalog.md#lif-10) | Sync conflict resolved by device clock | T2 | P partial | test | [#118](https://github.com/Mivr/c-rigor-gate/issues/118) |
| <a name="lif-11"></a>[LIF-11](catalog.md#lif-11) | Stale cache shown as current | T2 | G gap | test | [#140](https://github.com/Mivr/c-rigor-gate/issues/140) |
| <a name="lif-12"></a>[LIF-12](catalog.md#lif-12) | Device and OS fragmentation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="lif-13"></a>[LIF-13](catalog.md#lif-13) | Layout not verified for every display geometry | T0 | P partial | rule | [#142](https://github.com/Mivr/c-rigor-gate/issues/142), [#143](https://github.com/Mivr/c-rigor-gate/issues/143), [#144](https://github.com/Mivr/c-rigor-gate/issues/144), [#159](https://github.com/Mivr/c-rigor-gate/issues/159) |
| <a name="lif-14"></a>[LIF-14](catalog.md#lif-14) | Client install or update failure | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="lif-15"></a>[LIF-15](catalog.md#lif-15) | Long-uptime degradation | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#139](https://github.com/Mivr/c-rigor-gate/issues/139), [#173](https://github.com/Mivr/c-rigor-gate/issues/173), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| <a name="lif-16"></a>[LIF-16](catalog.md#lif-16) | Process alive but hung, and not recovered | T2 | G gap | test | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| <a name="lif-17"></a>[LIF-17](catalog.md#lif-17) | Wrong state after a power cut | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| <a name="lif-18"></a>[LIF-18](catalog.md#lif-18) | OS or other UI surfaces over the kiosk | T0 | G gap | rule | [#247](https://github.com/Mivr/c-rigor-gate/issues/247) |
| <a name="lif-19"></a>[LIF-19](catalog.md#lif-19) | Previous user's session visible to the next user | T0 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#137](https://github.com/Mivr/c-rigor-gate/issues/137) |
| <a name="lif-20"></a>[LIF-20](catalog.md#lif-20) | Screen burn-in and image retention | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="lif-21"></a>[LIF-21](catalog.md#lif-21) | Peripheral loss not handled | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |

<a name="eng"></a>
## ENG — Energy and thermal

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="eng-01"></a>[ENG-01](catalog.md#eng-01) | No-sleep bug (power hold never released) | T0 | G gap | rule | [#259](https://github.com/Mivr/c-rigor-gate/issues/259) |
| <a name="eng-02"></a>[ENG-02](catalog.md#eng-02) | Sleep conflict | T2 | G gap | test | [#138](https://github.com/Mivr/c-rigor-gate/issues/138) |
| <a name="eng-03"></a>[ENG-03](catalog.md#eng-03) | Polling and excessive wake-ups | T0 | P partial | rule | [#259](https://github.com/Mivr/c-rigor-gate/issues/259) |
| <a name="eng-04"></a>[ENG-04](catalog.md#eng-04) | Unnecessary workload | T2 | G gap | test | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| <a name="eng-05"></a>[ENG-05](catalog.md#eng-05) | Work continuing when nobody can observe it | T0 | G gap | rule | [#259](https://github.com/Mivr/c-rigor-gate/issues/259) |
| <a name="eng-06"></a>[ENG-06](catalog.md#eng-06) | Retry loops and respawn into the same failure | T0 | G gap | rule | [#167](https://github.com/Mivr/c-rigor-gate/issues/167), [#183](https://github.com/Mivr/c-rigor-gate/issues/183) |
| <a name="eng-07"></a>[ENG-07](catalog.md#eng-07) | Energy-greedy API or operation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="eng-08"></a>[ENG-08](catalog.md#eng-08) | Radio, GPS and sensor misuse | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="eng-09"></a>[ENG-09](catalog.md#eng-09) | Busy-wait loops | T0 | P partial | rule | [#97](https://github.com/Mivr/c-rigor-gate/issues/97) |
| <a name="eng-10"></a>[ENG-10](catalog.md#eng-10) | Thermal throttling and overheating | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="eng-11"></a>[ENG-11](catalog.md#eng-11) | Wrong behaviour at low or lost battery or supply | T2 | P partial | test | [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#138](https://github.com/Mivr/c-rigor-gate/issues/138) |
| <a name="eng-12"></a>[ENG-12](catalog.md#eng-12) | Drain caused by the environment | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="eng-13"></a>[ENG-13](catalog.md#eng-13) | Energy regression | T3 | P partial | measure | [#260](https://github.com/Mivr/c-rigor-gate/issues/260) |

<a name="a11y"></a>
## A11Y — Accessibility and inclusivity

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="a11y-01"></a>[A11Y-01](catalog.md#a11y-01) | No accessibility tree in a self-drawn UI | T0 | P partial | rule | [#142](https://github.com/Mivr/c-rigor-gate/issues/142), [#150](https://github.com/Mivr/c-rigor-gate/issues/150) |
| <a name="a11y-02"></a>[A11Y-02](catalog.md#a11y-02) | Missing or duplicate accessible name | T0 | P partial | rule | [#149](https://github.com/Mivr/c-rigor-gate/issues/149) |
| <a name="a11y-03"></a>[A11Y-03](catalog.md#a11y-03) | Insufficient contrast | T0 | G gap | rule | [#146](https://github.com/Mivr/c-rigor-gate/issues/146) |
| <a name="a11y-04"></a>[A11Y-04](catalog.md#a11y-04) | Touch targets too small or too close | T0 | P partial | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145) |
| <a name="a11y-05"></a>[A11Y-05](catalog.md#a11y-05) | Information carried by only one sense | T0 | G gap | rule | [#147](https://github.com/Mivr/c-rigor-gate/issues/147) |
| <a name="a11y-06"></a>[A11Y-06](catalog.md#a11y-06) | Text cannot be scaled | T0 | G gap | rule | [#143](https://github.com/Mivr/c-rigor-gate/issues/143), [#144](https://github.com/Mivr/c-rigor-gate/issues/144) |
| <a name="a11y-07"></a>[A11Y-07](catalog.md#a11y-07) | Not operable without touch, or focus order wrong | T2 | G gap | test | [#154](https://github.com/Mivr/c-rigor-gate/issues/154) |
| <a name="a11y-08"></a>[A11Y-08](catalog.md#a11y-08) | Focus indicator missing or obscured | T0 | G gap | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145), [#146](https://github.com/Mivr/c-rigor-gate/issues/146), [#147](https://github.com/Mivr/c-rigor-gate/issues/147), [#154](https://github.com/Mivr/c-rigor-gate/issues/154) |
| <a name="a11y-09"></a>[A11Y-09](catalog.md#a11y-09) | Time limits that cannot be extended | T0 | G gap | rule | [#151](https://github.com/Mivr/c-rigor-gate/issues/151) |
| <a name="a11y-10"></a>[A11Y-10](catalog.md#a11y-10) | Flashing and motion hazards | T0 | G gap | rule | [#152](https://github.com/Mivr/c-rigor-gate/issues/152) |
| <a name="a11y-11"></a>[A11Y-11](catalog.md#a11y-11) | Gesture-only operation | T0 | G gap | rule | [#153](https://github.com/Mivr/c-rigor-gate/issues/153) |
| <a name="a11y-12"></a>[A11Y-12](catalog.md#a11y-12) | Status messages not announced | T0 | G gap | rule | [#150](https://github.com/Mivr/c-rigor-gate/issues/150) |
| <a name="a11y-13"></a>[A11Y-13](catalog.md#a11y-13) | Content language not declared | T0 | P partial | rule | [#150](https://github.com/Mivr/c-rigor-gate/issues/150) |
| <a name="a11y-14"></a>[A11Y-14](catalog.md#a11y-14) | Controls out of reach or out of view | T0 | G gap | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145) |
| <a name="a11y-15"></a>[A11Y-15](catalog.md#a11y-15) | Assistive-technology incompatibility | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="a11y-16"></a>[A11Y-16](catalog.md#a11y-16) | Cognitive barriers: help, repeated entry, authentication | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="a11y-17"></a>[A11Y-17](catalog.md#a11y-17) | Language and cultural exclusion | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="use"></a>
## USE — Usability and interaction quality (not accessibility)

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="use-01"></a>[USE-01](catalog.md#use-01) | Transient message too short to read | T0 | G gap | rule | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#151](https://github.com/Mivr/c-rigor-gate/issues/151) |
| <a name="use-02"></a>[USE-02](catalog.md#use-02) | Overlay hides controls and takes the input | T0 | P partial | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145) |
| <a name="use-03"></a>[USE-03](catalog.md#use-03) | Interaction differs by language | T2 | P partial | test | [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| <a name="use-04"></a>[USE-04](catalog.md#use-04) | No visible selected or active state | T0 | G gap | rule | [#147](https://github.com/Mivr/c-rigor-gate/issues/147), [#148](https://github.com/Mivr/c-rigor-gate/issues/148), [#159](https://github.com/Mivr/c-rigor-gate/issues/159) |
| <a name="use-05"></a>[USE-05](catalog.md#use-05) | UI shows the commanded state instead of the actual state | T0 | P partial | test | [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#170](https://github.com/Mivr/c-rigor-gate/issues/170) |
| <a name="use-06"></a>[USE-06](catalog.md#use-06) | Silent action outcome | T0 | P partial | rule | [#51](https://github.com/Mivr/c-rigor-gate/issues/51), [#52](https://github.com/Mivr/c-rigor-gate/issues/52), [#155](https://github.com/Mivr/c-rigor-gate/issues/155) |
| <a name="use-07"></a>[USE-07](catalog.md#use-07) | Destructive action without confirmation or undo | T0 | G gap | rule | [#156](https://github.com/Mivr/c-rigor-gate/issues/156) |
| <a name="use-08"></a>[USE-08](catalog.md#use-08) | Repeated activation runs an action twice | T0 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#157](https://github.com/Mivr/c-rigor-gate/issues/157) |
| <a name="use-09"></a>[USE-09](catalog.md#use-09) | Dead-end or unreachable UI state | T1 | P partial | analysis | [#158](https://github.com/Mivr/c-rigor-gate/issues/158) |
| <a name="use-10"></a>[USE-10](catalog.md#use-10) | Invalid input accepted, then rejected late | T0 | G gap | rule | [#153](https://github.com/Mivr/c-rigor-gate/issues/153) |
| <a name="use-11"></a>[USE-11](catalog.md#use-11) | Unclear or wrong error messages | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="use-12"></a>[USE-12](catalog.md#use-12) | Inconsistent interaction conventions | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="use-13"></a>[USE-13](catalog.md#use-13) | Locale-specific formatting and layout breakage | T2 | P partial | test | [#144](https://github.com/Mivr/c-rigor-gate/issues/144), [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| <a name="use-14"></a>[USE-14](catalog.md#use-14) | Learnability and self-descriptiveness shortfall | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="use-15"></a>[USE-15](catalog.md#use-15) | Shortfall in quality in use | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="rt"></a>
## RT — Real-time behaviour

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="rt-01"></a>[RT-01](catalog.md#rt-01) | Missed deadline from unbounded or under-estimated WCET | T1 | G gap | analysis | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#172](https://github.com/Mivr/c-rigor-gate/issues/172), [#173](https://github.com/Mivr/c-rigor-gate/issues/173) |
| <a name="rt-02"></a>[RT-02](catalog.md#rt-02) | Timing validated only by measurement on complex hardware | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="rt-03"></a>[RT-03](catalog.md#rt-03) | Multicore and shared-resource interference | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="rt-04"></a>[RT-04](catalog.md#rt-04) | Unbounded priority inversion | T0 | G gap | rule | [#96](https://github.com/Mivr/c-rigor-gate/issues/96) |
| <a name="rt-05"></a>[RT-05](catalog.md#rt-05) | Non-deterministic operation on a deadline path | T0 | P partial | rule | [#66](https://github.com/Mivr/c-rigor-gate/issues/66), [#95](https://github.com/Mivr/c-rigor-gate/issues/95) |
| <a name="rt-06"></a>[RT-06](catalog.md#rt-06) | Unbounded blocking on shared resources or I/O | T1 | G gap | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| <a name="rt-07"></a>[RT-07](catalog.md#rt-07) | Schedulability never analysed, or overload | T1 | G gap | analysis | [#172](https://github.com/Mivr/c-rigor-gate/issues/172) |
| <a name="rt-08"></a>[RT-08](catalog.md#rt-08) | Release and output jitter | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="rt-09"></a>[RT-09](catalog.md#rt-09) | Interrupt latency and interrupt overload | T1 | G gap | analysis | [#175](https://github.com/Mivr/c-rigor-gate/issues/175) |
| <a name="rt-10"></a>[RT-10](catalog.md#rt-10) | Spurious or unexpected interrupt | T2 | G gap | test | [#175](https://github.com/Mivr/c-rigor-gate/issues/175) |
| <a name="rt-11"></a>[RT-11](catalog.md#rt-11) | Timing coupling between tasks, or between ISR and task | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| <a name="rt-12"></a>[RT-12](catalog.md#rt-12) | Event loss or growing latency under bursts | T2 | P partial | adopt | [#179](https://github.com/Mivr/c-rigor-gate/issues/179), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| <a name="rt-13"></a>[RT-13](catalog.md#rt-13) | Timer drift and accumulated time error | T0 | P partial | rule | [#117](https://github.com/Mivr/c-rigor-gate/issues/117) |
| <a name="rt-14"></a>[RT-14](catalog.md#rt-14) | Undefined response to a deadline overrun | T2 | P partial | test | [#171](https://github.com/Mivr/c-rigor-gate/issues/171) |
| <a name="rt-15"></a>[RT-15](catalog.md#rt-15) | General-purpose OS latency on a Linux controller | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="hw"></a>
## HW — Hardware interaction and physical faults

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="hw-01"></a>[HW-01](catalog.md#hw-01) | Soft error in logic or memory (bit flip) | T2 | G gap | test | [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| <a name="hw-02"></a>[HW-02](catalog.md#hw-02) | Undetected corruption of stored code or data | T2 | G gap | test | [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| <a name="hw-03"></a>[HW-03](catalog.md#hw-03) | Brown-out | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-04"></a>[HW-04](catalog.md#hw-04) | Unsafe output during reset, boot or brown-out | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-05"></a>[HW-05](catalog.md#hw-05) | Stuck or welded actuator contact | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-06"></a>[HW-06](catalog.md#hw-06) | Mismatch between commanded and actual state | T0 | P partial | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#170](https://github.com/Mivr/c-rigor-gate/issues/170) |
| <a name="hw-07"></a>[HW-07](catalog.md#hw-07) | Non-idempotent actuator commands over an unreliable link | T0 | P partial | rule | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#169](https://github.com/Mivr/c-rigor-gate/issues/169) |
| <a name="hw-08"></a>[HW-08](catalog.md#hw-08) | Sensor faults: saturation, spikes, missing correction | T2 | G gap | test | [#141](https://github.com/Mivr/c-rigor-gate/issues/141) |
| <a name="hw-09"></a>[HW-09](catalog.md#hw-09) | Peripheral timing and bus errors | T2 | P partial | adopt | [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| <a name="hw-10"></a>[HW-10](catalog.md#hw-10) | Register access compiled away (missing volatile) | T0 | G gap | rule | [#176](https://github.com/Mivr/c-rigor-gate/issues/176) |
| <a name="hw-11"></a>[HW-11](catalog.md#hw-11) | Hardware configuration or lock-bit errors | T2 | G gap | test | [#177](https://github.com/Mivr/c-rigor-gate/issues/177) |
| <a name="hw-12"></a>[HW-12](catalog.md#hw-12) | Uninitialised or wrongly retained RAM across reset | T2 | C covered | — | — |
| <a name="hw-13"></a>[HW-13](catalog.md#hw-13) | Watchdog blind to a hung task | T0 | G gap | rule | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| <a name="hw-14"></a>[HW-14](catalog.md#hw-14) | Watchdog absent, disabled, or with no defined bite | T0 | G gap | rule | [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| <a name="hw-15"></a>[HW-15](catalog.md#hw-15) | Reset loses diagnostics | T2 | G gap | test | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| <a name="hw-16"></a>[HW-16](catalog.md#hw-16) | Boot or reset loop | T2 | G gap | test | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| <a name="hw-17"></a>[HW-17](catalog.md#hw-17) | Firmware update bricking | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-18"></a>[HW-18](catalog.md#hw-18) | Flash wear-out | T0 | G gap | rule | [#203](https://github.com/Mivr/c-rigor-gate/issues/203) |
| <a name="hw-19"></a>[HW-19](catalog.md#hw-19) | Flash data retention loss | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-20"></a>[HW-20](catalog.md#hw-20) | Clock source faults | T3 | P partial | adopt | [#173](https://github.com/Mivr/c-rigor-gate/issues/173), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| <a name="hw-21"></a>[HW-21](catalog.md#hw-21) | Unit-to-unit hardware variation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-22"></a>[HW-22](catalog.md#hw-22) | Ageing components | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-23"></a>[HW-23](catalog.md#hw-23) | EMI, ESD and environmental stress | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="hw-24"></a>[HW-24](catalog.md#hw-24) | Driver or hardware-software assumption mismatch | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="saf"></a>
## SAF — Safety and hazard control

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="saf-01"></a>[SAF-01](catalog.md#saf-01) | No defined safe state | T1 | P partial | analysis | [#122](https://github.com/Mivr/c-rigor-gate/issues/122), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#168](https://github.com/Mivr/c-rigor-gate/issues/168) |
| <a name="saf-02"></a>[SAF-02](catalog.md#saf-02) | Fail-stop policy on a non-critical fault | T2 | G gap | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#86](https://github.com/Mivr/c-rigor-gate/issues/86) |
| <a name="saf-03"></a>[SAF-03](catalog.md#saf-03) | Missing degraded mode | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#136](https://github.com/Mivr/c-rigor-gate/issues/136), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| <a name="saf-04"></a>[SAF-04](catalog.md#saf-04) | Hazardous output without an independent interlock | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="saf-05"></a>[SAF-05](catalog.md#saf-05) | Single software event starts a hazard | T2 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#136](https://github.com/Mivr/c-rigor-gate/issues/136), [#169](https://github.com/Mivr/c-rigor-gate/issues/169) |
| <a name="saf-06"></a>[SAF-06](catalog.md#saf-06) | Out-of-sequence or stale command executes | T1 | G gap | analysis | [#122](https://github.com/Mivr/c-rigor-gate/issues/122), [#125](https://github.com/Mivr/c-rigor-gate/issues/125) |
| <a name="saf-07"></a>[SAF-07](catalog.md#saf-07) | Unsafe defaults at start-up or reset | T0 | G gap | rule | [#168](https://github.com/Mivr/c-rigor-gate/issues/168) |
| <a name="saf-08"></a>[SAF-08](catalog.md#saf-08) | Monitor in the same fault-containment region | T2 | G gap | test | [#136](https://github.com/Mivr/c-rigor-gate/issues/136) |
| <a name="saf-09"></a>[SAF-09](catalog.md#saf-09) | Common-mode failure of redundant channels | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="saf-10"></a>[SAF-10](catalog.md#saf-10) | Mode confusion | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="saf-11"></a>[SAF-11](catalog.md#saf-11) | Operator desensitisation and proceed-after-error | T2 | G gap | test | [#136](https://github.com/Mivr/c-rigor-gate/issues/136) |
| <a name="saf-12"></a>[SAF-12](catalog.md#saf-12) | Unsafe or missing human override | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="saf-13"></a>[SAF-13](catalog.md#saf-13) | Hazard warning or alarm failure | T2 | G gap | test | [#136](https://github.com/Mivr/c-rigor-gate/issues/136) |
| <a name="saf-14"></a>[SAF-14](catalog.md#saf-14) | Unsafe integration of components | T2 | P partial | rule | [#174](https://github.com/Mivr/c-rigor-gate/issues/174) |
| <a name="saf-15"></a>[SAF-15](catalog.md#saf-15) | Reuse without re-analysis | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="saf-16"></a>[SAF-16](catalog.md#saf-16) | Unidentified hazard | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="saf-17"></a>[SAF-17](catalog.md#saf-17) | Safety that depends on field patches | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="mnt"></a>
## MNT — Maintainability, evolvability and analysability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="mnt-01"></a>[MNT-01](catalog.md#mnt-01) | Excess size and complexity per unit | T0 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#262](https://github.com/Mivr/c-rigor-gate/issues/262) |
| <a name="mnt-02"></a>[MNT-02](catalog.md#mnt-02) | Coupling, fan-out and dependency cycles | T0 | C covered | — | — |
| <a name="mnt-03"></a>[MNT-03](catalog.md#mnt-03) | Duplication | T2 | G gap | analysis | [#264](https://github.com/Mivr/c-rigor-gate/issues/264) |
| <a name="mnt-04"></a>[MNT-04](catalog.md#mnt-04) | Dead, unreachable or unused code | T1 | P partial | analysis | [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#265](https://github.com/Mivr/c-rigor-gate/issues/265) |
| <a name="mnt-05"></a>[MNT-05](catalog.md#mnt-05) | Unclear ownership of mutable state | T0 | P partial | rule | [#93](https://github.com/Mivr/c-rigor-gate/issues/93), [#267](https://github.com/Mivr/c-rigor-gate/issues/267) |
| <a name="mnt-06"></a>[MNT-06](catalog.md#mnt-06) | Hidden control and data flow | T0 | P partial | rule | [#263](https://github.com/Mivr/c-rigor-gate/issues/263) |
| <a name="mnt-07"></a>[MNT-07](catalog.md#mnt-07) | Low analysability for static tools | T0 | P partial | analysis | [#32](https://github.com/Mivr/c-rigor-gate/issues/32), [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| <a name="mnt-08"></a>[MNT-08](catalog.md#mnt-08) | Low controllability | T0 | C covered | — | — |
| <a name="mnt-09"></a>[MNT-09](catalog.md#mnt-09) | Low observability | T0 | G gap | rule | [#266](https://github.com/Mivr/c-rigor-gate/issues/266) |
| <a name="mnt-10"></a>[MNT-10](catalog.md#mnt-10) | Misuse-prone API | T0 | G gap | rule | [#76](https://github.com/Mivr/c-rigor-gate/issues/76), [#267](https://github.com/Mivr/c-rigor-gate/issues/267) |
| <a name="mnt-11"></a>[MNT-11](catalog.md#mnt-11) | Dependency rot | T0 | P partial | rule | [#231](https://github.com/Mivr/c-rigor-gate/issues/231), [#235](https://github.com/Mivr/c-rigor-gate/issues/235) |
| <a name="mnt-12"></a>[MNT-12](catalog.md#mnt-12) | Missing traceability | T0 | G gap | rule | [#268](https://github.com/Mivr/c-rigor-gate/issues/268) |
| <a name="mnt-13"></a>[MNT-13](catalog.md#mnt-13) | Wrong or drifting documentation | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="mnt-14"></a>[MNT-14](catalog.md#mnt-14) | Erosion of quality budgets | T0 | P partial | rule | [#35](https://github.com/Mivr/c-rigor-gate/issues/35), [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#272](https://github.com/Mivr/c-rigor-gate/issues/272) |
| <a name="mnt-15"></a>[MNT-15](catalog.md#mnt-15) | Naming, shadowing and magic literals | T0 | P partial | rule | [#269](https://github.com/Mivr/c-rigor-gate/issues/269) |

<a name="ver"></a>
## VER — Failures of the verification process itself

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| <a name="ver-01"></a>[VER-01](catalog.md#ver-01) | Correlated errors between code and tests | T4 | P partial | test | [#281](https://github.com/Mivr/c-rigor-gate/issues/281) |
| <a name="ver-02"></a>[VER-02](catalog.md#ver-02) | Weak or missing oracle | T2 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#273](https://github.com/Mivr/c-rigor-gate/issues/273), [#274](https://github.com/Mivr/c-rigor-gate/issues/274) |
| <a name="ver-03"></a>[VER-03](catalog.md#ver-03) | Vacuous pass | T2 | P partial | test | [#276](https://github.com/Mivr/c-rigor-gate/issues/276) |
| <a name="ver-04"></a>[VER-04](catalog.md#ver-04) | Gate configuration weakened | T0 | P partial | rule | [#34](https://github.com/Mivr/c-rigor-gate/issues/34), [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#272](https://github.com/Mivr/c-rigor-gate/issues/272) |
| <a name="ver-05"></a>[VER-05](catalog.md#ver-05) | Metric overfitting by the author | T4 | P partial | rule | [#273](https://github.com/Mivr/c-rigor-gate/issues/273) |
| <a name="ver-06"></a>[VER-06](catalog.md#ver-06) | Equivalent and unkilled mutants mishandled | T4 | P partial | analysis | [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#275](https://github.com/Mivr/c-rigor-gate/issues/275) |
| <a name="ver-07"></a>[VER-07](catalog.md#ver-07) | Flaky gates | T0 | P partial | rule | [#277](https://github.com/Mivr/c-rigor-gate/issues/277), [#278](https://github.com/Mivr/c-rigor-gate/issues/278) |
| <a name="ver-08"></a>[VER-08](catalog.md#ver-08) | Unsound or misconfigured analyser | T2 | P partial | test | [#279](https://github.com/Mivr/c-rigor-gate/issues/279) |
| <a name="ver-09"></a>[VER-09](catalog.md#ver-09) | Dynamic checks read as proof of absence | T0 | P partial | rule | [#36](https://github.com/Mivr/c-rigor-gate/issues/36), [#280](https://github.com/Mivr/c-rigor-gate/issues/280) |
| <a name="ver-10"></a>[VER-10](catalog.md#ver-10) | Unreproducible or under-powered fuzzing | T2 | P partial | adopt | [#106](https://github.com/Mivr/c-rigor-gate/issues/106), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#289](https://github.com/Mivr/c-rigor-gate/issues/289) |
| <a name="ver-11"></a>[VER-11](catalog.md#ver-11) | Alarm fatigue and false-positive triage cost | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ver-12"></a>[VER-12](catalog.md#ver-12) | Coverage illusion | T2 | P partial | test | [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#274](https://github.com/Mivr/c-rigor-gate/issues/274) |
| <a name="ver-13"></a>[VER-13](catalog.md#ver-13) | Unverified toolchain | T2 | P partial | test | [#229](https://github.com/Mivr/c-rigor-gate/issues/229), [#236](https://github.com/Mivr/c-rigor-gate/issues/236) |
| <a name="ver-14"></a>[VER-14](catalog.md#ver-14) | Proof and model assumption gaps | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ver-15"></a>[VER-15](catalog.md#ver-15) | Specification errors and missing requirements | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ver-16"></a>[VER-16](catalog.md#ver-16) | Quality requirements dropped silently | T0 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#34](https://github.com/Mivr/c-rigor-gate/issues/34), [#35](https://github.com/Mivr/c-rigor-gate/issues/35), [#36](https://github.com/Mivr/c-rigor-gate/issues/36), [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#272](https://github.com/Mivr/c-rigor-gate/issues/272) |
| <a name="ver-17"></a>[VER-17](catalog.md#ver-17) | Quality requirements misunderstood or unmeasurable | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ver-18"></a>[VER-18](catalog.md#ver-18) | Test environment differs from target | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| <a name="ver-19"></a>[VER-19](catalog.md#ver-19) | Regression reintroduced | T0 | P partial | rule | [#282](https://github.com/Mivr/c-rigor-gate/issues/282) |

# Limits

- A reading, not a run: no product was graded to produce this table.
- It describes `main` at `b100f9c`. It is not regenerated when a check lands; the issues are the live state.
- Tiers are the catalog builders' judgement. A class rated removable may turn out to need a test.
- The per-class notes on what is missing are not published here; each issue states what its check adds and what it still does not show.
