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
| [MEM-01](catalog.md#mem-01) | Out-of-bounds write | T1 | P partial | analysis | [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [MEM-02](catalog.md#mem-02) | Out-of-bounds read / over-read | T1 | P partial | analysis | [#53](https://github.com/Mivr/c-rigor-gate/issues/53), [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [MEM-03](catalog.md#mem-03) | Sub-object (intra-struct) overflow | T1 | P partial | analysis | [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [MEM-04](catalog.md#mem-04) | Use after free (heap) | T0 | P partial | rule | [#59](https://github.com/Mivr/c-rigor-gate/issues/59) |
| [MEM-05](catalog.md#mem-05) | Double free / invalid free | T0 | P partial | rule | [#59](https://github.com/Mivr/c-rigor-gate/issues/59) |
| [MEM-06](catalog.md#mem-06) | Dangling pointer to an expired stack or scope object | T1 | P partial | analysis | [#64](https://github.com/Mivr/c-rigor-gate/issues/64), [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [MEM-07](catalog.md#mem-07) | Stale handle to a reused pool slot | T2 | G gap | test | [#62](https://github.com/Mivr/c-rigor-gate/issues/62), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [MEM-08](catalog.md#mem-08) | Generation-counter exhaustion retires pool slots | T0 | G gap | rule | [#62](https://github.com/Mivr/c-rigor-gate/issues/62), [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| [MEM-09](catalog.md#mem-09) | Uninitialised read | T1 | P partial | adopt | [#65](https://github.com/Mivr/c-rigor-gate/issues/65), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [MEM-10](catalog.md#mem-10) | Residual-data leak (padding, reused slot) | T1 | P partial | adopt | [#65](https://github.com/Mivr/c-rigor-gate/issues/65), [#105](https://github.com/Mivr/c-rigor-gate/issues/105), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [MEM-11](catalog.md#mem-11) | Secret scrub removed by the optimiser | T0 | G gap | rule | [#204](https://github.com/Mivr/c-rigor-gate/issues/204) |
| [MEM-12](catalog.md#mem-12) | NULL pointer dereference | T1 | P partial | analysis | [#42](https://github.com/Mivr/c-rigor-gate/issues/42), [#50](https://github.com/Mivr/c-rigor-gate/issues/50), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [MEM-13](catalog.md#mem-13) | Heap exhaustion at run time | T0 | P partial | rule | [#58](https://github.com/Mivr/c-rigor-gate/issues/58) |
| [MEM-14](catalog.md#mem-14) | Heap fragmentation | T0 | P partial | rule | [#58](https://github.com/Mivr/c-rigor-gate/issues/58), [#59](https://github.com/Mivr/c-rigor-gate/issues/59) |
| [MEM-15](catalog.md#mem-15) | Heap memory leak | T0 | P partial | rule | [#58](https://github.com/Mivr/c-rigor-gate/issues/58), [#59](https://github.com/Mivr/c-rigor-gate/issues/59), [#61](https://github.com/Mivr/c-rigor-gate/issues/61) |
| [MEM-16](catalog.md#mem-16) | Pool-slot leak and pool exhaustion | T2 | P partial | adopt | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#61](https://github.com/Mivr/c-rigor-gate/issues/61), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [MEM-17](catalog.md#mem-17) | Static capacity below real demand | T3 | G gap | measure | [#58](https://github.com/Mivr/c-rigor-gate/issues/58), [#60](https://github.com/Mivr/c-rigor-gate/issues/60) |
| [MEM-18](catalog.md#mem-18) | Stack overflow | T1 | P partial | analysis | [#32](https://github.com/Mivr/c-rigor-gate/issues/32), [#56](https://github.com/Mivr/c-rigor-gate/issues/56) |
| [MEM-19](catalog.md#mem-19) | Misaligned access | T0 | P partial | rule | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#45](https://github.com/Mivr/c-rigor-gate/issues/45) |
| [MEM-20](catalog.md#mem-20) | Wrong size in copy or fill | T0 | P partial | rule | [#54](https://github.com/Mivr/c-rigor-gate/issues/54) |
| [MEM-21](catalog.md#mem-21) | Retained RAM trusted or lost across reset | T2 | G gap | test | [#166](https://github.com/Mivr/c-rigor-gate/issues/166) |

<a name="ub"></a>
## UB — Undefined, unspecified and implementation-defined behaviour

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [UB-01](catalog.md#ub-01) | Translation and environment UB | T1 | P partial | analysis | [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| [UB-02](catalog.md#ub-02) | Data race (language level) | T0 | P partial | adopt | [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| [UB-03](catalog.md#ub-03) | Linkage and declaration incompatibility | T0 | G gap | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#38](https://github.com/Mivr/c-rigor-gate/issues/38) |
| [UB-04](catalog.md#ub-04) | Lifetime and indeterminate values | T1 | P partial | analysis | [#64](https://github.com/Mivr/c-rigor-gate/issues/64), [#65](https://github.com/Mivr/c-rigor-gate/issues/65), [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-05](catalog.md#ub-05) | Non-value (trap) representations | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#41](https://github.com/Mivr/c-rigor-gate/issues/41), [#69](https://github.com/Mivr/c-rigor-gate/issues/69), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-06](catalog.md#ub-06) | Out-of-range conversions and function-type mismatch | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#69](https://github.com/Mivr/c-rigor-gate/issues/69), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-07](catalog.md#ub-07) | lvalue and object-access misuse | T0 | P partial | rule | [#45](https://github.com/Mivr/c-rigor-gate/issues/45) |
| [UB-08](catalog.md#ub-08) | Lexical UB | T0 | P partial | rule | [#44](https://github.com/Mivr/c-rigor-gate/issues/44) |
| [UB-09](catalog.md#ub-09) | Modifying a string literal | T0 | G gap | rule | [#37](https://github.com/Mivr/c-rigor-gate/issues/37) |
| [UB-10](catalog.md#ub-10) | Unsequenced side effects | T0 | P partial | rule | [#43](https://github.com/Mivr/c-rigor-gate/issues/43) |
| [UB-11](catalog.md#ub-11) | Strict-aliasing (effective-type) violation | T0 | G gap | rule | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#41](https://github.com/Mivr/c-rigor-gate/issues/41), [#42](https://github.com/Mivr/c-rigor-gate/issues/42) |
| [UB-12](catalog.md#ub-12) | Exceptional condition during evaluation | T1 | P partial | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-13](catalog.md#ub-13) | Bad function type, atomic member access, invalid dereference | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#90](https://github.com/Mivr/c-rigor-gate/issues/90), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-14](catalog.md#ub-14) | Division and shift UB | T1 | P partial | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#70](https://github.com/Mivr/c-rigor-gate/issues/70), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-15](catalog.md#ub-15) | Pointer arithmetic and comparison UB | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-16](catalog.md#ub-16) | Overlapping assignment | T0 | G gap | rule | [#41](https://github.com/Mivr/c-rigor-gate/issues/41) |
| [UB-17](catalog.md#ub-17) | Constant-expression errors | T0 | C covered | — | — |
| [UB-18](catalog.md#ub-18) | Declarations, qualifiers, restrict, inline, alignment, initialisers | T1 | P partial | analysis | [#45](https://github.com/Mivr/c-rigor-gate/issues/45), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [UB-19](catalog.md#ub-19) | Functions, external definitions, missing return | T0 | P partial | rule | [#38](https://github.com/Mivr/c-rigor-gate/issues/38), [#39](https://github.com/Mivr/c-rigor-gate/issues/39) |
| [UB-20](catalog.md#ub-20) | Preprocessor UB | T0 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#46](https://github.com/Mivr/c-rigor-gate/issues/46) |
| [UB-21](catalog.md#ub-21) | Library-general contract UB | T1 | P partial | analysis | [#53](https://github.com/Mivr/c-rigor-gate/issues/53), [#54](https://github.com/Mivr/c-rigor-gate/issues/54), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [UB-22](catalog.md#ub-22) | assert, fenv, ctype, errno, integer functions, locale, math | T1 | P partial | rule | [#55](https://github.com/Mivr/c-rigor-gate/issues/55) |
| [UB-23](catalog.md#ub-23) | setjmp / longjmp | T0 | C covered | — | — |
| [UB-24](catalog.md#ub-24) | Signals | T0 | C covered | — | — |
| [UB-25](catalog.md#ub-25) | Variable arguments | T0 | P partial | rule | [#39](https://github.com/Mivr/c-rigor-gate/issues/39) |
| [UB-26](catalog.md#ub-26) | offsetof, unreachable(), nullptr_t, integer-constant macros | T0 | C covered | — | — |
| [UB-27](catalog.md#ub-27) | stdio | T0 | C covered | — | — |
| [UB-28](catalog.md#ub-28) | stdlib memory and process control | T0 | C covered | — | — |
| [UB-29](catalog.md#ub-29) | bsearch / qsort | T0 | C covered | — | — |
| [UB-30](catalog.md#ub-30) | Multibyte state, string utilities, strtok, strerror | T0 | P partial | rule | [#53](https://github.com/Mivr/c-rigor-gate/issues/53) |
| [UB-31](catalog.md#ub-31) | Type-generic math macros | T0 | C covered | — | — |
| [UB-32](catalog.md#ub-32) | Threads and time library | T0 | C covered | — | — |
| [UB-33](catalog.md#ub-33) | Wide characters | T0 | C covered | — | — |
| [UB-34](catalog.md#ub-34) | Reliance on unspecified behaviour | T2 | P partial | test | [#43](https://github.com/Mivr/c-rigor-gate/issues/43), [#54](https://github.com/Mivr/c-rigor-gate/issues/54), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| [UB-35](catalog.md#ub-35) | Optimisation-unstable code | T1 | P partial | rule | [#42](https://github.com/Mivr/c-rigor-gate/issues/42), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| [UB-36](catalog.md#ub-36) | Compiler miscompilation | T2 | P partial | test | [#227](https://github.com/Mivr/c-rigor-gate/issues/227), [#228](https://github.com/Mivr/c-rigor-gate/issues/228) |

<a name="num"></a>
## NUM — Numeric

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [NUM-01](catalog.md#num-01) | Signed integer overflow | T1 | P partial | analysis | [#42](https://github.com/Mivr/c-rigor-gate/issues/42), [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [NUM-02](catalog.md#num-02) | Unsigned wraparound and size underflow | T1 | G gap | analysis | [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [NUM-03](catalog.md#num-03) | Bounds check defeated by overflow | T1 | P partial | analysis | [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [NUM-04](catalog.md#num-04) | Lossy narrowing conversion | T0 | P partial | rule | [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#69](https://github.com/Mivr/c-rigor-gate/issues/69) |
| [NUM-05](catalog.md#num-05) | Signedness confusion | T0 | C covered | — | — |
| [NUM-06](catalog.md#num-06) | Integer promotion surprises | T0 | P partial | rule | [#70](https://github.com/Mivr/c-rigor-gate/issues/70) |
| [NUM-07](catalog.md#num-07) | Invalid shift | T1 | P partial | analysis | [#70](https://github.com/Mivr/c-rigor-gate/issues/70), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [NUM-08](catalog.md#num-08) | Division by zero and INT_MIN / -1 | T1 | P partial | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [NUM-09](catalog.md#num-09) | Off-by-one and index/count/size/scale confusion | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#63](https://github.com/Mivr/c-rigor-gate/issues/63), [#73](https://github.com/Mivr/c-rigor-gate/issues/73) |
| [NUM-10](catalog.md#num-10) | Floating-point special values | T1 | P partial | rule | [#55](https://github.com/Mivr/c-rigor-gate/issues/55), [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| [NUM-11](catalog.md#num-11) | Floating-point accuracy loss | T3 | G gap | measure | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| [NUM-12](catalog.md#num-12) | Float equality and float loop counters | T0 | G gap | rule | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| [NUM-13](catalog.md#num-13) | Float-to-int overflow and int-to-float precision loss | T1 | P partial | analysis | [#69](https://github.com/Mivr/c-rigor-gate/issues/69), [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [NUM-14](catalog.md#num-14) | Cross-platform floating-point non-determinism | T0 | G gap | rule | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#72](https://github.com/Mivr/c-rigor-gate/issues/72) |
| [NUM-15](catalog.md#num-15) | Non-converging iterative numerics | T3 | P partial | measure | [#57](https://github.com/Mivr/c-rigor-gate/issues/57) |
| [NUM-16](catalog.md#num-16) | Error accumulated over uptime | T2 | P partial | adopt | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [NUM-17](catalog.md#num-17) | Counter exhaustion or saturation within service life | T0 | G gap | rule | [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| [NUM-18](catalog.md#num-18) | Counter or state variable doubling as a flag | T0 | G gap | rule | [#67](https://github.com/Mivr/c-rigor-gate/issues/67), [#70](https://github.com/Mivr/c-rigor-gate/issues/70) |
| [NUM-19](catalog.md#num-19) | Unit and dimension mixing | T0 | G gap | rule | [#73](https://github.com/Mivr/c-rigor-gate/issues/73) |
| [NUM-20](catalog.md#num-20) | Fixed-point scaling errors | T1 | G gap | analysis | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [NUM-21](catalog.md#num-21) | Money in binary floating point or with ad-hoc rounding | T0 | G gap | rule | [#71](https://github.com/Mivr/c-rigor-gate/issues/71), [#74](https://github.com/Mivr/c-rigor-gate/issues/74) |

<a name="con"></a>
## CON — Concurrency inside one process

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [CON-01](catalog.md#con-01) | Data race | T0 | P partial | adopt | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| [CON-02](catalog.md#con-02) | Atomicity violation | T0 | P partial | test | [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| [CON-03](catalog.md#con-03) | Order violation | T0 | P partial | adopt | [#87](https://github.com/Mivr/c-rigor-gate/issues/87), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [CON-04](catalog.md#con-04) | Stale state across an asynchronous continuation | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [CON-05](catalog.md#con-05) | Deadlock | T0 | P partial | adopt | [#88](https://github.com/Mivr/c-rigor-gate/issues/88), [#178](https://github.com/Mivr/c-rigor-gate/issues/178), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| [CON-06](catalog.md#con-06) | Blocking in atomic, ISR or critical context | T1 | G gap | analysis | [#89](https://github.com/Mivr/c-rigor-gate/issues/89) |
| [CON-07](catalog.md#con-07) | Priority inversion | T0 | G gap | analysis | [#88](https://github.com/Mivr/c-rigor-gate/issues/88) |
| [CON-08](catalog.md#con-08) | ISR-to-task shared-data race | T1 | G gap | rule | [#120](https://github.com/Mivr/c-rigor-gate/issues/120), [#164](https://github.com/Mivr/c-rigor-gate/issues/164) |
| [CON-09](catalog.md#con-09) | Interrupt sequencing and aberrant interrupts | T2 | G gap | test | [#165](https://github.com/Mivr/c-rigor-gate/issues/165) |
| [CON-10](catalog.md#con-10) | Missing volatile on MMIO or ISR-shared flags | T0 | G gap | rule | [#164](https://github.com/Mivr/c-rigor-gate/issues/164) |
| [CON-11](catalog.md#con-11) | Non-reentrant code and hidden static state | T0 | C covered | — | — |
| [CON-12](catalog.md#con-12) | Signal-handler re-entrancy | T0 | C covered | — | — |
| [CON-13](catalog.md#con-13) | Memory-ordering and atomics misuse | T2 | P partial | test | [#90](https://github.com/Mivr/c-rigor-gate/issues/90) |
| [CON-14](catalog.md#con-14) | Synchronisation-primitive misuse | T0 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#88](https://github.com/Mivr/c-rigor-gate/issues/88), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| [CON-15](catalog.md#con-15) | Timing-based synchronisation | T0 | P partial | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| [CON-16](catalog.md#con-16) | Starvation and livelock | T2 | P partial | adopt | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#124](https://github.com/Mivr/c-rigor-gate/issues/124), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [CON-17](catalog.md#con-17) | Contention on shared locks or queues | T3 | G gap | measure | [#248](https://github.com/Mivr/c-rigor-gate/issues/248) |
| [CON-18](catalog.md#con-18) | Pipe or IPC deadlock with a child process | T2 | C covered | — | — |

<a name="err"></a>
## ERR — Error handling and local fault handling

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [ERR-01](catalog.md#err-01) | Unchecked return value | T0 | G gap | rule | [#76](https://github.com/Mivr/c-rigor-gate/issues/76) |
| [ERR-02](catalog.md#err-02) | Inconsistent error protocol | T0 | G gap | rule | [#77](https://github.com/Mivr/c-rigor-gate/issues/77) |
| [ERR-03](catalog.md#err-03) | Error lost in propagation | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#76](https://github.com/Mivr/c-rigor-gate/issues/76), [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| [ERR-04](catalog.md#err-04) | Mishandled non-fatal error | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81) |
| [ERR-05](catalog.md#err-05) | Untested error path | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81) |
| [ERR-06](catalog.md#err-06) | Incomplete cleanup on an error path | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#61](https://github.com/Mivr/c-rigor-gate/issues/61), [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| [ERR-07](catalog.md#err-07) | Non-memory OS-resource leak or exhaustion | T2 | P partial | test | [#61](https://github.com/Mivr/c-rigor-gate/issues/61), [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| [ERR-08](catalog.md#err-08) | Compound failure during recovery | T2 | P partial | adopt | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [ERR-09](catalog.md#err-09) | errno misuse | T0 | C covered | — | — |
| [ERR-10](catalog.md#err-10) | Short or interrupted I/O treated as complete | T0 | P partial | test | [#79](https://github.com/Mivr/c-rigor-gate/issues/79) |
| [ERR-11](catalog.md#err-11) | Missing timeout on a local wait | T0 | P partial | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| [ERR-12](catalog.md#err-12) | Wrong timeout value | T3 | G gap | measure | [#84](https://github.com/Mivr/c-rigor-gate/issues/84) |
| [ERR-13](catalog.md#err-13) | Unbounded local retry loop | T0 | P partial | rule | [#57](https://github.com/Mivr/c-rigor-gate/issues/57) |
| [ERR-14](catalog.md#err-14) | Assertion policy defects | T2 | P partial | rule | [#82](https://github.com/Mivr/c-rigor-gate/issues/82) |
| [ERR-15](catalog.md#err-15) | Wrong crash-versus-continue decision | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [ERR-16](catalog.md#err-16) | Fail-open on error | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#83](https://github.com/Mivr/c-rigor-gate/issues/83) |
| [ERR-17](catalog.md#err-17) | Termination from library code | T0 | C covered | — | — |
| [ERR-18](catalog.md#err-18) | Hung or dead task not detected | T0 | G gap | rule | [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| [ERR-19](catalog.md#err-19) | No defined safe state on fatal error | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#168](https://github.com/Mivr/c-rigor-gate/issues/168), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [ERR-20](catalog.md#err-20) | Error reported without usable diagnostics | T2 | G gap | test | [#80](https://github.com/Mivr/c-rigor-gate/issues/80) |

<a name="inp"></a>
## INP — Input handling and parsing

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [INP-01](catalog.md#inp-01) | Unvalidated input reaches processing (shotgun parsing) | T0 | P partial | rule | [#102](https://github.com/Mivr/c-rigor-gate/issues/102) |
| [INP-02](catalog.md#inp-02) | Parser crash or memory error on malformed input | T1 | P partial | adopt | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [INP-03](catalog.md#inp-03) | Trusted length or count field | T1 | P partial | adopt | [#68](https://github.com/Mivr/c-rigor-gate/issues/68), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#102](https://github.com/Mivr/c-rigor-gate/issues/102), [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [INP-04](catalog.md#inp-04) | Injection into a downstream interpreter | T0 | P partial | rule | [#104](https://github.com/Mivr/c-rigor-gate/issues/104) |
| [INP-05](catalog.md#inp-05) | Format-string injection | T0 | C covered | — | — |
| [INP-06](catalog.md#inp-06) | Decompression and amplification bombs | T1 | P partial | analysis | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#99](https://github.com/Mivr/c-rigor-gate/issues/99) |
| [INP-07](catalog.md#inp-07) | Algorithmic-complexity attack | T2 | P partial | test | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#99](https://github.com/Mivr/c-rigor-gate/issues/99) |
| [INP-08](catalog.md#inp-08) | Excessive nesting depth | T0 | P partial | rule | [#32](https://github.com/Mivr/c-rigor-gate/issues/32) |
| [INP-09](catalog.md#inp-09) | Unchecked numeric-field parsing | T1 | P partial | analysis | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#102](https://github.com/Mivr/c-rigor-gate/issues/102), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [INP-10](catalog.md#inp-10) | Parser differential | T2 | G gap | test | [#100](https://github.com/Mivr/c-rigor-gate/issues/100) |
| [INP-11](catalog.md#inp-11) | Canonicalisation failure | T2 | G gap | test | [#101](https://github.com/Mivr/c-rigor-gate/issues/101) |
| [INP-12](catalog.md#inp-12) | Path traversal | T0 | P partial | rule | [#103](https://github.com/Mivr/c-rigor-gate/issues/103) |
| [INP-13](catalog.md#inp-13) | File-system TOCTOU and symlink race | T2 | P partial | test | [#103](https://github.com/Mivr/c-rigor-gate/issues/103) |
| [INP-14](catalog.md#inp-14) | Struct overlay and native deserialisation | T0 | G gap | rule | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#105](https://github.com/Mivr/c-rigor-gate/issues/105) |
| [INP-15](catalog.md#inp-15) | Embedded NUL and terminator confusion | T0 | P partial | rule | [#53](https://github.com/Mivr/c-rigor-gate/issues/53) |

<a name="txt"></a>
## TXT — Text, encoding and locale

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [TXT-01](catalog.md#txt-01) | Encoding mismatch at a boundary | T2 | G gap | test | [#109](https://github.com/Mivr/c-rigor-gate/issues/109) |
| [TXT-02](catalog.md#txt-02) | Ill-formed UTF-8 accepted | T1 | P partial | analysis | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#109](https://github.com/Mivr/c-rigor-gate/issues/109), [#120](https://github.com/Mivr/c-rigor-gate/issues/120) |
| [TXT-03](catalog.md#txt-03) | Byte, code-point and grapheme length confusion | T2 | G gap | test | [#110](https://github.com/Mivr/c-rigor-gate/issues/110) |
| [TXT-04](catalog.md#txt-04) | Fixed text buffer too small for translated strings | T0 | G gap | rule | [#107](https://github.com/Mivr/c-rigor-gate/issues/107) |
| [TXT-05](catalog.md#txt-05) | Unicode normalisation mismatch | T2 | G gap | test | [#101](https://github.com/Mivr/c-rigor-gate/issues/101) |
| [TXT-06](catalog.md#txt-06) | Locale-dependent case mapping | T0 | C covered | — | — |
| [TXT-07](catalog.md#txt-07) | Locale-dependent number and date formatting | T0 | C covered | — | — |
| [TXT-08](catalog.md#txt-08) | Code-point collation shown to users | T2 | G gap | test | [#110](https://github.com/Mivr/c-rigor-gate/issues/110) |
| [TXT-09](catalog.md#txt-09) | Segmentation and display width | T2 | G gap | test | [#110](https://github.com/Mivr/c-rigor-gate/issues/110) |
| [TXT-10](catalog.md#txt-10) | Bidirectional text and bidi-control spoofing | T2 | G gap | rule | [#111](https://github.com/Mivr/c-rigor-gate/issues/111) |
| [TXT-11](catalog.md#txt-11) | Confusable identifiers | T2 | G gap | test | [#111](https://github.com/Mivr/c-rigor-gate/issues/111) |
| [TXT-12](catalog.md#txt-12) | Missing glyphs in fixed fonts or code pages | T0 | G gap | rule | [#108](https://github.com/Mivr/c-rigor-gate/issues/108) |
| [TXT-13](catalog.md#txt-13) | Lossy transcoding to legacy code pages | T1 | G gap | test | [#112](https://github.com/Mivr/c-rigor-gate/issues/112) |
| [TXT-14](catalog.md#txt-14) | Translated text overflowing UI layout | T2 | G gap | test | [#113](https://github.com/Mivr/c-rigor-gate/issues/113) |
| [TXT-15](catalog.md#txt-15) | Name and address model too narrow | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="tim"></a>
## TIM — Time and calendar

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [TIM-01](catalog.md#tim-01) | Wall clock used for intervals | T0 | P partial | rule | [#114](https://github.com/Mivr/c-rigor-gate/issues/114), [#126](https://github.com/Mivr/c-rigor-gate/issues/126) |
| [TIM-02](catalog.md#tim-02) | Tick counter rollover | T0 | G gap | rule | [#73](https://github.com/Mivr/c-rigor-gate/issues/73), [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| [TIM-03](catalog.md#tim-03) | Epoch overflow (Y2038 and others) | T0 | P partial | rule | [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| [TIM-04](catalog.md#tim-04) | Time-zone mishandling | T2 | G gap | test | [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| [TIM-05](catalog.md#tim-05) | DST gaps and overlaps | T2 | G gap | test | [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| [TIM-06](catalog.md#tim-06) | Calendar arithmetic edge cases | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| [TIM-07](catalog.md#tim-07) | Timestamp parsing, formatting and precision | T2 | G gap | test | [#115](https://github.com/Mivr/c-rigor-gate/issues/115) |
| [TIM-08](catalog.md#tim-08) | Duration unit confusion | T0 | G gap | rule | [#73](https://github.com/Mivr/c-rigor-gate/issues/73) |
| [TIM-09](catalog.md#tim-09) | Leap seconds | T2 | P partial | adopt | [#126](https://github.com/Mivr/c-rigor-gate/issues/126), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [TIM-10](catalog.md#tim-10) | Clock drift on one node | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [TIM-11](catalog.md#tim-11) | Wall clock not yet valid | T2 | G gap | test | [#126](https://github.com/Mivr/c-rigor-gate/issues/126) |
| [TIM-12](catalog.md#tim-12) | Timer granularity and sleep precision | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [TIM-13](catalog.md#tim-13) | Direct clock access blocks deterministic testing | T0 | C covered | — | — |

<a name="port"></a>
## PORT — Portability, compatibility and interoperability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [PORT-01](catalog.md#port-01) | Implementation-defined integer widths | T0 | G gap | rule | [#47](https://github.com/Mivr/c-rigor-gate/issues/47) |
| [PORT-02](catalog.md#port-02) | Plain char signedness | T0 | P partial | rule | [#48](https://github.com/Mivr/c-rigor-gate/issues/48), [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| [PORT-03](catalog.md#port-03) | Endianness in external formats | T0 | G gap | rule | [#105](https://github.com/Mivr/c-rigor-gate/issues/105) |
| [PORT-04](catalog.md#port-04) | Layout, padding and bit-fields in external formats | T0 | G gap | rule | [#105](https://github.com/Mivr/c-rigor-gate/issues/105) |
| [PORT-05](catalog.md#port-05) | Implementation-defined language behaviour | T1 | P partial | analysis | [#40](https://github.com/Mivr/c-rigor-gate/issues/40), [#70](https://github.com/Mivr/c-rigor-gate/issues/70), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [PORT-06](catalog.md#port-06) | Reliance on compiler extensions | T0 | P partial | rule | [#45](https://github.com/Mivr/c-rigor-gate/issues/45) |
| [PORT-07](catalog.md#port-07) | Compiler-to-compiler behaviour differences | T2 | G gap | test | [#227](https://github.com/Mivr/c-rigor-gate/issues/227) |
| [PORT-08](catalog.md#port-08) | libc differences | T0 | C covered | — | — |
| [PORT-09](catalog.md#port-09) | OS API differences | T2 | P partial | test | [#49](https://github.com/Mivr/c-rigor-gate/issues/49) |
| [PORT-10](catalog.md#port-10) | ABI and toolchain mismatch | T0 | C covered | — | — |
| [PORT-11](catalog.md#port-11) | Persistent-format incompatibility | T2 | G gap | test | [#192](https://github.com/Mivr/c-rigor-gate/issues/192) |
| [PORT-12](catalog.md#port-12) | Protocol version skew | T2 | G gap | test | [#192](https://github.com/Mivr/c-rigor-gate/issues/192) |
| [PORT-13](catalog.md#port-13) | CPU and hardware variation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PORT-14](catalog.md#port-14) | Device and OS-version fragmentation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PORT-15](catalog.md#port-15) | GPU driver and shader-compiler variation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PORT-16](catalog.md#port-16) | File-name portability | T2 | G gap | test | [#103](https://github.com/Mivr/c-rigor-gate/issues/103) |

<a name="bld"></a>
## BLD — Build, toolchain and supply chain

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [BLD-01](catalog.md#bld-01) | Non-reproducible build | T2 | P partial | rule | [#229](https://github.com/Mivr/c-rigor-gate/issues/229), [#230](https://github.com/Mivr/c-rigor-gate/issues/230) |
| [BLD-02](catalog.md#bld-02) | Toolchain or flag drift; tested build differs from shipped build | T2 | P partial | test | [#228](https://github.com/Mivr/c-rigor-gate/issues/228) |
| [BLD-03](catalog.md#bld-03) | Compiler crash or compile-time blowup | T2 | C covered | — | — |
| [BLD-04](catalog.md#bld-04) | Weakened diagnostics or run-time checks | T0 | C covered | — | — |
| [BLD-05](catalog.md#bld-05) | Third-party dependency risk | T2 | P partial | rule | [#231](https://github.com/Mivr/c-rigor-gate/issues/231) |
| [BLD-06](catalog.md#bld-06) | Build tampering and provenance gap | T2 | P partial | rule | [#230](https://github.com/Mivr/c-rigor-gate/issues/230) |
| [BLD-07](catalog.md#bld-07) | Link-time conflicts | T0 | C covered | — | — |
| [BLD-08](catalog.md#bld-08) | Generated-code drift | T0 | P partial | rule | [#232](https://github.com/Mivr/c-rigor-gate/issues/232) |
| [BLD-09](catalog.md#bld-09) | Compliance edits that introduce defects | T2 | P partial | test | [#33](https://github.com/Mivr/c-rigor-gate/issues/33), [#270](https://github.com/Mivr/c-rigor-gate/issues/270) |
| [BLD-10](catalog.md#bld-10) | Configuration-variant code never built | T2 | P partial | test | [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#233](https://github.com/Mivr/c-rigor-gate/issues/233) |

# Part B — Backend, data, distributed, operations, security

<a name="perf"></a>
## PERF — Time behaviour and efficiency

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [PERF-01](catalog.md#perf-01) | Algorithmic complexity blow-up | T1 | P partial | analysis | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#121](https://github.com/Mivr/c-rigor-gate/issues/121), [#252](https://github.com/Mivr/c-rigor-gate/issues/252) |
| [PERF-02](catalog.md#perf-02) | Unnecessary or skippable work | T3 | P partial | measure | [#253](https://github.com/Mivr/c-rigor-gate/issues/253) |
| [PERF-03](catalog.md#perf-03) | Chatty I/O and uncoordinated calls | T2 | G gap | test | [#249](https://github.com/Mivr/c-rigor-gate/issues/249), [#254](https://github.com/Mivr/c-rigor-gate/issues/254) |
| [PERF-04](catalog.md#perf-04) | Extraneous fetching and unbounded result sets | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#252](https://github.com/Mivr/c-rigor-gate/issues/252) |
| [PERF-05](catalog.md#perf-05) | Memory-hierarchy inefficiency | T3 | G gap | measure | [#255](https://github.com/Mivr/c-rigor-gate/issues/255) |
| [PERF-06](catalog.md#perf-06) | Lock contention and convoys | T0 | P partial | rule | [#92](https://github.com/Mivr/c-rigor-gate/issues/92), [#93](https://github.com/Mivr/c-rigor-gate/issues/93), [#283](https://github.com/Mivr/c-rigor-gate/issues/283) |
| [PERF-07](catalog.md#perf-07) | Blocking call on the request path | T0 | P partial | rule | [#92](https://github.com/Mivr/c-rigor-gate/issues/92), [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| [PERF-08](catalog.md#perf-08) | Head-of-line blocking | T3 | G gap | measure | [#180](https://github.com/Mivr/c-rigor-gate/issues/180), [#251](https://github.com/Mivr/c-rigor-gate/issues/251) |
| [PERF-09](catalog.md#perf-09) | Tail-latency amplification by fan-out | T3 | G gap | measure | [#249](https://github.com/Mivr/c-rigor-gate/issues/249), [#251](https://github.com/Mivr/c-rigor-gate/issues/251) |
| [PERF-10](catalog.md#perf-10) | Background-work interference | T3 | G gap | measure | [#251](https://github.com/Mivr/c-rigor-gate/issues/251) |
| [PERF-11](catalog.md#perf-11) | Slow process start | T3 | G gap | measure | [#250](https://github.com/Mivr/c-rigor-gate/issues/250) |
| [PERF-12](catalog.md#perf-12) | Performance regression across releases | T2 | P partial | test | [#252](https://github.com/Mivr/c-rigor-gate/issues/252), [#253](https://github.com/Mivr/c-rigor-gate/issues/253) |
| [PERF-13](catalog.md#perf-13) | Mis-sized tuning constants | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PERF-14](catalog.md#perf-14) | Workload mismatch | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PERF-15](catalog.md#perf-15) | Per-request setup overhead | T2 | G gap | test | [#91](https://github.com/Mivr/c-rigor-gate/issues/91), [#254](https://github.com/Mivr/c-rigor-gate/issues/254) |
| [PERF-16](catalog.md#perf-16) | Platform-induced latency variance | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PERF-17](catalog.md#perf-17) | Excess copying and serialisation cost | T3 | P partial | measure | [#253](https://github.com/Mivr/c-rigor-gate/issues/253) |

<a name="res"></a>
## RES — Resource bounds and exhaustion (non-heap)

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [RES-01](catalog.md#res-01) | File-descriptor and socket exhaustion | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| [RES-02](catalog.md#res-02) | Handle leaks on error paths | T2 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| [RES-03](catalog.md#res-03) | Thread and process exhaustion | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#91](https://github.com/Mivr/c-rigor-gate/issues/91), [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| [RES-04](catalog.md#res-04) | Slot hoarding by slow or stuck operations | T0 | G gap | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178), [#181](https://github.com/Mivr/c-rigor-gate/issues/181) |
| [RES-05](catalog.md#res-05) | Disk exhaustion from data growth | T3 | G gap | measure | [#256](https://github.com/Mivr/c-rigor-gate/issues/256) |
| [RES-06](catalog.md#res-06) | Unbounded log, WAL and temp growth | T0 | G gap | rule | [#194](https://github.com/Mivr/c-rigor-gate/issues/194), [#240](https://github.com/Mivr/c-rigor-gate/issues/240), [#256](https://github.com/Mivr/c-rigor-gate/issues/256) |
| [RES-07](catalog.md#res-07) | Unbounded queue and buffer growth | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#179](https://github.com/Mivr/c-rigor-gate/issues/179), [#194](https://github.com/Mivr/c-rigor-gate/issues/194) |
| [RES-08](catalog.md#res-08) | Inode exhaustion | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#194](https://github.com/Mivr/c-rigor-gate/issues/194), [#256](https://github.com/Mivr/c-rigor-gate/issues/256) |
| [RES-09](catalog.md#res-09) | ID and counter exhaustion and wraparound | T0 | P partial | rule | [#75](https://github.com/Mivr/c-rigor-gate/issues/75) |
| [RES-10](catalog.md#res-10) | Software aging | T3 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#256](https://github.com/Mivr/c-rigor-gate/issues/256), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [RES-11](catalog.md#res-11) | Kernel table and limit exhaustion | T2 | G gap | rule | [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| [RES-12](catalog.md#res-12) | External quota exhaustion | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [RES-13](catalog.md#res-13) | Mishandled exhaustion errors | T2 | P partial | adopt | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |

<a name="cap"></a>
## CAP — Load, capacity and scalability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [CAP-01](catalog.md#cap-01) | Unbounded admission | T0 | P partial | rule | [#60](https://github.com/Mivr/c-rigor-gate/issues/60), [#179](https://github.com/Mivr/c-rigor-gate/issues/179), [#182](https://github.com/Mivr/c-rigor-gate/issues/182) |
| [CAP-02](catalog.md#cap-02) | Goodput collapse from shedding cost | T3 | G gap | measure | [#182](https://github.com/Mivr/c-rigor-gate/issues/182), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| [CAP-03](catalog.md#cap-03) | Insurmountable backlog | T0 | G gap | rule | [#180](https://github.com/Mivr/c-rigor-gate/issues/180) |
| [CAP-04](catalog.md#cap-04) | Retry amplification and retry storms | T0 | G gap | rule | [#183](https://github.com/Mivr/c-rigor-gate/issues/183) |
| [CAP-05](catalog.md#cap-05) | Metastable failure | T3 | G gap | measure | [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| [CAP-06](catalog.md#cap-06) | Vicious cycles from recovery work | T3 | G gap | measure | [#183](https://github.com/Mivr/c-rigor-gate/issues/183), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| [CAP-07](catalog.md#cap-07) | Synchronised timers and thundering herd | T0 | G gap | rule | [#184](https://github.com/Mivr/c-rigor-gate/issues/184) |
| [CAP-08](catalog.md#cap-08) | Post-outage reconnect and re-replication storm | T3 | G gap | measure | [#184](https://github.com/Mivr/c-rigor-gate/issues/184), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| [CAP-09](catalog.md#cap-09) | Cache stampede on one key | T0 | G gap | rule | [#185](https://github.com/Mivr/c-rigor-gate/issues/185) |
| [CAP-10](catalog.md#cap-10) | Capacity-cache dependence and cold start | T3 | G gap | measure | [#185](https://github.com/Mivr/c-rigor-gate/issues/185), [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| [CAP-11](catalog.md#cap-11) | Subsequent overload from inconsistent shedding | T2 | G gap | test | [#186](https://github.com/Mivr/c-rigor-gate/issues/186) |
| [CAP-12](catalog.md#cap-12) | Failover load concentration | T3 | G gap | measure | [#188](https://github.com/Mivr/c-rigor-gate/issues/188) |
| [CAP-13](catalog.md#cap-13) | Health-check-driven cascade | T3 | G gap | measure | [#188](https://github.com/Mivr/c-rigor-gate/issues/188) |
| [CAP-14](catalog.md#cap-14) | Scale-dependent loops | T2 | P partial | test | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#121](https://github.com/Mivr/c-rigor-gate/issues/121), [#249](https://github.com/Mivr/c-rigor-gate/issues/249), [#252](https://github.com/Mivr/c-rigor-gate/issues/252) |
| [CAP-15](catalog.md#cap-15) | Membership-change failures | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130) |
| [CAP-16](catalog.md#cap-16) | Failure-detector flapping under load | T3 | G gap | measure | [#188](https://github.com/Mivr/c-rigor-gate/issues/188) |
| [CAP-17](catalog.md#cap-17) | Hot keys and skew | T3 | G gap | measure | [#187](https://github.com/Mivr/c-rigor-gate/issues/187) |
| [CAP-18](catalog.md#cap-18) | Noisy neighbour inside the service | T0 | G gap | rule | [#181](https://github.com/Mivr/c-rigor-gate/issues/181) |
| [CAP-19](catalog.md#cap-19) | Self-inflicted incast | T0 | G gap | rule | [#249](https://github.com/Mivr/c-rigor-gate/issues/249) |
| [CAP-20](catalog.md#cap-20) | Autoscaling failure | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [CAP-21](catalog.md#cap-21) | Capacity-planning and risk-assessment error | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="dis"></a>
## DIS — Distributed-system correctness under faults

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [DIS-01](catalog.md#dis-01) | Complete network partition mishandled | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [DIS-02](catalog.md#dis-02) | Partial and asymmetric partition | T2 | G gap | test | [#127](https://github.com/Mivr/c-rigor-gate/issues/127) |
| [DIS-03](catalog.md#dis-03) | Leader election flaws and split brain | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130) |
| [DIS-04](catalog.md#dis-04) | Lease or lock used past expiry | T0 | G gap | rule | [#191](https://github.com/Mivr/c-rigor-gate/issues/191) |
| [DIS-05](catalog.md#dis-05) | Unhandled message in protocol state | T0 | P partial | rule | [#51](https://github.com/Mivr/c-rigor-gate/issues/51) |
| [DIS-06](catalog.md#dis-06) | Message-ordering and atomicity races | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#128](https://github.com/Mivr/c-rigor-gate/issues/128), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [DIS-07](catalog.md#dis-07) | Duplicate delivery without idempotency | T0 | G gap | rule | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#190](https://github.com/Mivr/c-rigor-gate/issues/190) |
| [DIS-08](catalog.md#dis-08) | Crash window between external effect and record | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#190](https://github.com/Mivr/c-rigor-gate/issues/190), [#193](https://github.com/Mivr/c-rigor-gate/issues/193), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [DIS-09](catalog.md#dis-09) | Missing timeout | T0 | P partial | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| [DIS-10](catalog.md#dis-10) | Misused timeout value | T2 | G gap | test | [#189](https://github.com/Mivr/c-rigor-gate/issues/189) |
| [DIS-11](catalog.md#dis-11) | Deadline not propagated | T0 | G gap | rule | [#186](https://github.com/Mivr/c-rigor-gate/issues/186) |
| [DIS-12](catalog.md#dis-12) | Retry semantic errors | T2 | G gap | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#183](https://github.com/Mivr/c-rigor-gate/issues/183) |
| [DIS-13](catalog.md#dis-13) | Gray failure | T2 | G gap | test | [#94](https://github.com/Mivr/c-rigor-gate/issues/94), [#127](https://github.com/Mivr/c-rigor-gate/issues/127) |
| [DIS-14](catalog.md#dis-14) | Partial failure inside a live process | T2 | P partial | adopt | [#94](https://github.com/Mivr/c-rigor-gate/issues/94), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#178](https://github.com/Mivr/c-rigor-gate/issues/178), [#181](https://github.com/Mivr/c-rigor-gate/issues/181), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [DIS-15](catalog.md#dis-15) | Fail-slow components and limplock | T2 | G gap | test | [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#189](https://github.com/Mivr/c-rigor-gate/issues/189) |
| [DIS-16](catalog.md#dis-16) | Silent non-fail-stop failure | T2 | P partial | adopt | [#85](https://github.com/Mivr/c-rigor-gate/issues/85), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285), [#286](https://github.com/Mivr/c-rigor-gate/issues/286) |
| [DIS-17](catalog.md#dis-17) | Weak-isolation anomalies | T0 | G gap | rule | [#93](https://github.com/Mivr/c-rigor-gate/issues/93) |
| [DIS-18](catalog.md#dis-18) | Feral invariant races | T0 | G gap | rule | [#93](https://github.com/Mivr/c-rigor-gate/issues/93) |
| [DIS-19](catalog.md#dis-19) | Dependency violates its claimed consistency | T2 | G gap | test | [#131](https://github.com/Mivr/c-rigor-gate/issues/131) |
| [DIS-20](catalog.md#dis-20) | Stale or non-linearisable reads | T2 | G gap | test | [#131](https://github.com/Mivr/c-rigor-gate/issues/131) |
| [DIS-21](catalog.md#dis-21) | Resurrected deleted data | T2 | G gap | test | [#131](https://github.com/Mivr/c-rigor-gate/issues/131) |
| [DIS-22](catalog.md#dis-22) | Promised guarantee the fault model forbids | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [DIS-23](catalog.md#dis-23) | Ordering by cross-node wall clock | T0 | G gap | rule | [#116](https://github.com/Mivr/c-rigor-gate/issues/116) |
| [DIS-24](catalog.md#dis-24) | Cross-system interaction failure | T2 | P partial | adopt | [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#287](https://github.com/Mivr/c-rigor-gate/issues/287) |
| [DIS-25](catalog.md#dis-25) | Integration-point failure | T2 | P partial | adopt | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#127](https://github.com/Mivr/c-rigor-gate/issues/127), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [DIS-26](catalog.md#dis-26) | Layer cycles and distributed deadlock | T0 | P partial | rule | [#261](https://github.com/Mivr/c-rigor-gate/issues/261) |
| [DIS-27](catalog.md#dis-27) | Byzantine behaviour outside the fault model | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="dur"></a>
## DUR — Data integrity and durability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [DUR-01](catalog.md#dur-01) | Crash-consistency protocol error | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#197](https://github.com/Mivr/c-rigor-gate/issues/197), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [DUR-02](catalog.md#dur-02) | Acknowledged before durable | T0 | P partial | rule | [#193](https://github.com/Mivr/c-rigor-gate/issues/193), [#195](https://github.com/Mivr/c-rigor-gate/issues/195) |
| [DUR-03](catalog.md#dur-03) | Retried fsync or write failure | T0 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#195](https://github.com/Mivr/c-rigor-gate/issues/195) |
| [DUR-04](catalog.md#dur-04) | Torn or partial write accepted | T0 | G gap | rule | [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#197](https://github.com/Mivr/c-rigor-gate/issues/197) |
| [DUR-05](catalog.md#dur-05) | Silent storage corruption accepted | T0 | G gap | rule | [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| [DUR-06](catalog.md#dur-06) | Latent errors found only at reconstruction | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [DUR-07](catalog.md#dur-07) | DRAM errors corrupting data | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [DUR-08](catalog.md#dur-08) | Silent CPU computation errors | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [DUR-09](catalog.md#dur-09) | Unchecksummed hop | T2 | P partial | test | [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| [DUR-10](catalog.md#dur-10) | Corruption handling defeats redundancy | T2 | G gap | test | [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| [DUR-11](catalog.md#dur-11) | Lost acknowledged write on failover | T0 | G gap | rule | [#131](https://github.com/Mivr/c-rigor-gate/issues/131), [#193](https://github.com/Mivr/c-rigor-gate/issues/193) |
| [DUR-12](catalog.md#dur-12) | Replica divergence from nondeterminism | T0 | P partial | rule | [#132](https://github.com/Mivr/c-rigor-gate/issues/132), [#199](https://github.com/Mivr/c-rigor-gate/issues/199) |
| [DUR-13](catalog.md#dur-13) | Replica inconsistency from operational protocols | T2 | G gap | test | [#132](https://github.com/Mivr/c-rigor-gate/issues/132) |
| [DUR-14](catalog.md#dur-14) | Persisted format incompatibility | T2 | G gap | test | [#196](https://github.com/Mivr/c-rigor-gate/issues/196), [#200](https://github.com/Mivr/c-rigor-gate/issues/200) |
| [DUR-15](catalog.md#dur-15) | Data migration failure | T2 | G gap | test | [#201](https://github.com/Mivr/c-rigor-gate/issues/201) |
| [DUR-16](catalog.md#dur-16) | Backup not restorable in time | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [DUR-17](catalog.md#dur-17) | Creeping data loss from bugs or bulk operations | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [DUR-18](catalog.md#dur-18) | Correlated device failures | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="rec"></a>
## REC — Recovery, restart and availability mechanics

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [REC-01](catalog.md#rec-01) | Crash-recovery logic error | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#128](https://github.com/Mivr/c-rigor-gate/issues/128), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [REC-02](catalog.md#rec-02) | Fault during recovery | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#128](https://github.com/Mivr/c-rigor-gate/issues/128), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [REC-03](catalog.md#rec-03) | Leftover state after crash | T0 | P partial | rule | [#194](https://github.com/Mivr/c-rigor-gate/issues/194) |
| [REC-04](catalog.md#rec-04) | Restart loop on poison input or state | T2 | P partial | adopt | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#133](https://github.com/Mivr/c-rigor-gate/issues/133), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [REC-05](catalog.md#rec-05) | Common-mode bug after failover | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130), [#132](https://github.com/Mivr/c-rigor-gate/issues/132) |
| [REC-06](catalog.md#rec-06) | Failover never or wrongly triggers | T2 | G gap | test | [#130](https://github.com/Mivr/c-rigor-gate/issues/130) |
| [REC-07](catalog.md#rec-07) | Untested fallback or degraded path | T2 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81) |
| [REC-08](catalog.md#rec-08) | Slow recovery and state rebuild | T3 | G gap | measure | [#250](https://github.com/Mivr/c-rigor-gate/issues/250) |
| [REC-09](catalog.md#rec-09) | Single point of failure | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [REC-10](catalog.md#rec-10) | Shared fate and large blast radius | T0 | G gap | rule | [#261](https://github.com/Mivr/c-rigor-gate/issues/261) |
| [REC-11](catalog.md#rec-11) | Shutdown-path bugs and dropped in-flight work | T0 | P partial | rule | [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#190](https://github.com/Mivr/c-rigor-gate/issues/190) |
| [REC-12](catalog.md#rec-12) | No defined degraded mode | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="ops"></a>
## OPS — Configuration, deployment, upgrade and operations

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [OPS-01](catalog.md#ops-01) | Misconfiguration silently accepted | T0 | G gap | rule | [#98](https://github.com/Mivr/c-rigor-gate/issues/98), [#243](https://github.com/Mivr/c-rigor-gate/issues/243) |
| [OPS-02](catalog.md#ops-02) | Valid but wrong configuration change | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [OPS-03](catalog.md#ops-03) | Unsafe operational defaults | T0 | G gap | rule | [#243](https://github.com/Mivr/c-rigor-gate/issues/243) |
| [OPS-04](catalog.md#ops-04) | Mixed-version wire incompatibility | T2 | G gap | test | [#200](https://github.com/Mivr/c-rigor-gate/issues/200) |
| [OPS-05](catalog.md#ops-05) | Broken upgrade procedure | T2 | G gap | test | [#201](https://github.com/Mivr/c-rigor-gate/issues/201) |
| [OPS-06](catalog.md#ops-06) | Rollback impossible after format change | T2 | G gap | test | [#200](https://github.com/Mivr/c-rigor-gate/issues/200) |
| [OPS-07](catalog.md#ops-07) | Config and code version skew, flag reuse | T0 | P partial | rule | [#244](https://github.com/Mivr/c-rigor-gate/issues/244) |
| [OPS-08](catalog.md#ops-08) | Untested flag combinations and stale flags | T2 | P partial | test | [#206](https://github.com/Mivr/c-rigor-gate/issues/206), [#245](https://github.com/Mivr/c-rigor-gate/issues/245) |
| [OPS-09](catalog.md#ops-09) | Control-plane dependence | T0 | P partial | rule | [#261](https://github.com/Mivr/c-rigor-gate/issues/261) |
| [OPS-10](catalog.md#ops-10) | Simultaneous global rollout | T0 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [OPS-11](catalog.md#ops-11) | Certificate and credential expiry | T2 | G gap | test | [#207](https://github.com/Mivr/c-rigor-gate/issues/207) |
| [OPS-12](catalog.md#ops-12) | Operator error | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [OPS-13](catalog.md#ops-13) | Maintenance operation failure | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [OPS-14](catalog.md#ops-14) | Environment drift and hidden host dependence | T2 | P partial | rule | [#237](https://github.com/Mivr/c-rigor-gate/issues/237) |
| [OPS-15](catalog.md#ops-15) | Cross-system configuration incoherence | T2 | G gap | test | [#246](https://github.com/Mivr/c-rigor-gate/issues/246) |

<a name="obs"></a>
## OBS — Observability and diagnosability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [OBS-01](catalog.md#obs-01) | Missing alert | T2 | G gap | test | [#85](https://github.com/Mivr/c-rigor-gate/issues/85) |
| [OBS-02](catalog.md#obs-02) | Saturation and metrics gaps | T0 | G gap | rule | [#238](https://github.com/Mivr/c-rigor-gate/issues/238) |
| [OBS-03](catalog.md#obs-03) | Missing or misleading error message | T2 | P partial | test | [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#85](https://github.com/Mivr/c-rigor-gate/issues/85) |
| [OBS-04](catalog.md#obs-04) | Health check that lies | T2 | G gap | test | [#94](https://github.com/Mivr/c-rigor-gate/issues/94) |
| [OBS-05](catalog.md#obs-05) | No request correlation | T0 | G gap | rule | [#186](https://github.com/Mivr/c-rigor-gate/issues/186) |
| [OBS-06](catalog.md#obs-06) | Non-reproducible failure | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#239](https://github.com/Mivr/c-rigor-gate/issues/239), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [OBS-07](catalog.md#obs-07) | Log storm | T0 | P partial | rule | [#240](https://github.com/Mivr/c-rigor-gate/issues/240) |
| [OBS-08](catalog.md#obs-08) | Log injection and unparseable logs | T0 | P partial | rule | [#241](https://github.com/Mivr/c-rigor-gate/issues/241) |
| [OBS-09](catalog.md#obs-09) | Missing audit trail | T2 | G gap | test | [#208](https://github.com/Mivr/c-rigor-gate/issues/208), [#226](https://github.com/Mivr/c-rigor-gate/issues/226) |
| [OBS-10](catalog.md#obs-10) | Missing crash diagnostics | T2 | G gap | test | [#242](https://github.com/Mivr/c-rigor-gate/issues/242) |
| [OBS-11](catalog.md#obs-11) | Metric cardinality explosion | T0 | G gap | rule | [#238](https://github.com/Mivr/c-rigor-gate/issues/238) |
| [OBS-12](catalog.md#obs-12) | Alert fatigue | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="sec"></a>
## SEC — Security (beyond memory safety and input parsing)

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [SEC-01](catalog.md#sec-01) | Missing authentication | T0 | G gap | rule | [#208](https://github.com/Mivr/c-rigor-gate/issues/208) |
| [SEC-02](catalog.md#sec-02) | Weak authentication mechanics | T2 | G gap | test | [#210](https://github.com/Mivr/c-rigor-gate/issues/210) |
| [SEC-03](catalog.md#sec-03) | Missing authorisation check | T0 | G gap | rule | [#209](https://github.com/Mivr/c-rigor-gate/issues/209) |
| [SEC-04](catalog.md#sec-04) | Incorrect authorisation policy | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SEC-05](catalog.md#sec-05) | Session management errors | T2 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#211](https://github.com/Mivr/c-rigor-gate/issues/211) |
| [SEC-06](catalog.md#sec-06) | Token validation errors | T2 | G gap | test | [#212](https://github.com/Mivr/c-rigor-gate/issues/212) |
| [SEC-07](catalog.md#sec-07) | Cryptographic algorithm and mode misuse | T0 | P partial | rule | [#213](https://github.com/Mivr/c-rigor-gate/issues/213) |
| [SEC-08](catalog.md#sec-08) | Insufficient randomness | T0 | P partial | rule | [#214](https://github.com/Mivr/c-rigor-gate/issues/214) |
| [SEC-09](catalog.md#sec-09) | Hard-coded or mishandled secrets | T2 | G gap | rule | [#215](https://github.com/Mivr/c-rigor-gate/issues/215), [#216](https://github.com/Mivr/c-rigor-gate/issues/216) |
| [SEC-10](catalog.md#sec-10) | Secrets in logs and error messages | T0 | G gap | rule | [#216](https://github.com/Mivr/c-rigor-gate/issues/216), [#217](https://github.com/Mivr/c-rigor-gate/issues/217) |
| [SEC-11](catalog.md#sec-11) | Timing side channels | T1 | G gap | analysis | [#218](https://github.com/Mivr/c-rigor-gate/issues/218) |
| [SEC-12](catalog.md#sec-12) | Microarchitectural and transient-execution leakage | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SEC-13](catalog.md#sec-13) | Excess privilege and no sandbox | T0 | G gap | rule | [#219](https://github.com/Mivr/c-rigor-gate/issues/219) |
| [SEC-14](catalog.md#sec-14) | Incorrect file permissions | T0 | P partial | rule | [#205](https://github.com/Mivr/c-rigor-gate/issues/205) |
| [SEC-15](catalog.md#sec-15) | Path traversal and SSRF | T0 | P partial | rule | [#205](https://github.com/Mivr/c-rigor-gate/issues/205), [#219](https://github.com/Mivr/c-rigor-gate/issues/219) |
| [SEC-16](catalog.md#sec-16) | Client-driven resource exhaustion | T0 | P partial | rule | [#121](https://github.com/Mivr/c-rigor-gate/issues/121), [#181](https://github.com/Mivr/c-rigor-gate/issues/181), [#182](https://github.com/Mivr/c-rigor-gate/issues/182) |
| [SEC-17](catalog.md#sec-17) | Volumetric DDoS | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SEC-18](catalog.md#sec-18) | Insecure defaults and non-release config | T0 | P partial | rule | [#206](https://github.com/Mivr/c-rigor-gate/issues/206), [#243](https://github.com/Mivr/c-rigor-gate/issues/243) |
| [SEC-19](catalog.md#sec-19) | Missing TLS verification | T0 | P partial | rule | [#220](https://github.com/Mivr/c-rigor-gate/issues/220) |
| [SEC-20](catalog.md#sec-20) | Run-time trust in unsigned code or content | T0 | P partial | rule | [#221](https://github.com/Mivr/c-rigor-gate/issues/221) |
| [SEC-21](catalog.md#sec-21) | Fail-open security decision | T0 | P partial | rule | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#222](https://github.com/Mivr/c-rigor-gate/issues/222) |
| [SEC-22](catalog.md#sec-22) | Abuse of sensitive business flows | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SEC-23](catalog.md#sec-23) | Stale or undocumented endpoints | T2 | G gap | test | [#208](https://github.com/Mivr/c-rigor-gate/issues/208) |

<a name="prv"></a>
## PRV — Privacy, compliance and audit

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [PRV-01](catalog.md#prv-01) | Over-exposure in responses | T0 | G gap | rule | [#223](https://github.com/Mivr/c-rigor-gate/issues/223) |
| [PRV-02](catalog.md#prv-02) | Personal data in logs, traces and dumps | T0 | G gap | rule | [#216](https://github.com/Mivr/c-rigor-gate/issues/216), [#217](https://github.com/Mivr/c-rigor-gate/issues/217) |
| [PRV-03](catalog.md#prv-03) | Retention exceeded | T2 | G gap | test | [#224](https://github.com/Mivr/c-rigor-gate/issues/224) |
| [PRV-04](catalog.md#prv-04) | Incomplete erasure | T0 | G gap | rule | [#225](https://github.com/Mivr/c-rigor-gate/issues/225) |
| [PRV-05](catalog.md#prv-05) | Purpose and consent not enforced | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PRV-06](catalog.md#prv-06) | Tamperable audit trail | T0 | G gap | rule | [#226](https://github.com/Mivr/c-rigor-gate/issues/226) |
| [PRV-07](catalog.md#prv-07) | Regulatory record-keeping failure | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#193](https://github.com/Mivr/c-rigor-gate/issues/193), [#226](https://github.com/Mivr/c-rigor-gate/issues/226), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#285](https://github.com/Mivr/c-rigor-gate/issues/285) |
| [PRV-08](catalog.md#prv-08) | Data residency violation | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PRV-09](catalog.md#prv-09) | Licence non-compliance | T0 | P partial | rule | [#234](https://github.com/Mivr/c-rigor-gate/issues/234) |
| [PRV-10](catalog.md#prv-10) | Re-identification | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [PRV-11](catalog.md#prv-11) | Production personal data in non-production | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="cost"></a>
## COST — Cost and sustainability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [COST-01](catalog.md#cost-01) | Per-request cost regression | T2 | P partial | test | [#253](https://github.com/Mivr/c-rigor-gate/issues/253), [#254](https://github.com/Mivr/c-rigor-gate/issues/254) |
| [COST-02](catalog.md#cost-02) | Worst-case over-provisioning | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [COST-03](catalog.md#cost-03) | Idle burn from polling and spinning | T0 | P partial | test | [#257](https://github.com/Mivr/c-rigor-gate/issues/257) |
| [COST-04](catalog.md#cost-04) | Unbudgeted resilience overhead | T3 | G gap | measure | [#258](https://github.com/Mivr/c-rigor-gate/issues/258) |
| [COST-05](catalog.md#cost-05) | Super-linear cost growth | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [COST-06](catalog.md#cost-06) | Energy and carbon unmeasured | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [COST-07](catalog.md#cost-07) | Egress and cross-zone traffic cost | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [COST-08](catalog.md#cost-08) | Orphaned cloud resources | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [COST-09](catalog.md#cost-09) | Verification and CI cost growth | T3 | P partial | measure | [#271](https://github.com/Mivr/c-rigor-gate/issues/271) |

# Part C — Client, embedded, real-time, human-facing, verification process

<a name="ui"></a>
## UI — UI responsiveness and rendering

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [UI-01](catalog.md#ui-01) | Blocking call on the UI thread | T0 | P partial | rule | [#95](https://github.com/Mivr/c-rigor-gate/issues/95) |
| [UI-02](catalog.md#ui-02) | Non-terminating or unbounded event handler | T0 | P partial | analysis | [#32](https://github.com/Mivr/c-rigor-gate/issues/32), [#57](https://github.com/Mivr/c-rigor-gate/issues/57) |
| [UI-03](catalog.md#ui-03) | Platform-induced UI stall | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [UI-04](catalog.md#ui-04) | Frame-budget overrun (slow and frozen frames) | T3 | G gap | measure | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| [UI-05](catalog.md#ui-05) | Allocation or page-fault pause in the frame path | T0 | P partial | rule | [#66](https://github.com/Mivr/c-rigor-gate/issues/66) |
| [UI-06](catalog.md#ui-06) | First-use stall (asset decode or shader compile inside a frame) | T2 | G gap | test | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| [UI-07](catalog.md#ui-07) | Input-to-display latency above perception threshold | T3 | G gap | measure | [#161](https://github.com/Mivr/c-rigor-gate/issues/161) |
| [UI-08](catalog.md#ui-08) | Input applied to a stale UI state | T2 | G gap | test | [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| [UI-09](catalog.md#ui-09) | Frame pacing and judder | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [UI-10](catalog.md#ui-10) | Tearing or partial-frame presentation | T0 | P partial | rule | [#162](https://github.com/Mivr/c-rigor-gate/issues/162) |
| [UI-11](catalog.md#ui-11) | Layout shift and instability | T0 | G gap | rule | [#163](https://github.com/Mivr/c-rigor-gate/issues/163) |
| [UI-12](catalog.md#ui-12) | Per-frame cost superlinear in content | T2 | P partial | adopt | [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#288](https://github.com/Mivr/c-rigor-gate/issues/288) |
| [UI-13](catalog.md#ui-13) | Overdraw and unnecessary redraw | T2 | G gap | test | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| [UI-14](catalog.md#ui-14) | GPU, driver and platform rendering variability | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [UI-15](catalog.md#ui-15) | Missing glyphs or wrong font fallback | T0 | G gap | rule | [#108](https://github.com/Mivr/c-rigor-gate/issues/108) |
| [UI-16](catalog.md#ui-16) | Text clipping, overflow and missing wrapping | T0 | P partial | rule | [#144](https://github.com/Mivr/c-rigor-gate/issues/144), [#159](https://github.com/Mivr/c-rigor-gate/issues/159) |
| [UI-17](catalog.md#ui-17) | No immediate acknowledgement of input | T0 | G gap | rule | [#147](https://github.com/Mivr/c-rigor-gate/issues/147), [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| [UI-18](catalog.md#ui-18) | No progress indication for long operations | T0 | P partial | rule | [#51](https://github.com/Mivr/c-rigor-gate/issues/51), [#52](https://github.com/Mivr/c-rigor-gate/issues/52), [#155](https://github.com/Mivr/c-rigor-gate/issues/155) |
| [UI-19](catalog.md#ui-19) | Slow start-up and time to interactive | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="lif"></a>
## LIF — Client lifecycle, state and connectivity

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [LIF-01](catalog.md#lif-01) | Operation invalid for the current lifecycle state | T1 | P partial | analysis | [#51](https://github.com/Mivr/c-rigor-gate/issues/51), [#52](https://github.com/Mivr/c-rigor-gate/issues/52), [#122](https://github.com/Mivr/c-rigor-gate/issues/122) |
| [LIF-02](catalog.md#lif-02) | State loss across suspend, kill or restart | T2 | P partial | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129) |
| [LIF-03](catalog.md#lif-03) | Save or cleanup tied to a callback that may not run | T1 | P partial | rule | [#202](https://github.com/Mivr/c-rigor-gate/issues/202) |
| [LIF-04](catalog.md#lif-04) | Resources not released on background or not reacquired on foreground | T1 | G gap | analysis | [#122](https://github.com/Mivr/c-rigor-gate/issues/122) |
| [LIF-05](catalog.md#lif-05) | Persisted state not migrated or validated on upgrade | T2 | P partial | adopt | [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#289](https://github.com/Mivr/c-rigor-gate/issues/289) |
| [LIF-06](catalog.md#lif-06) | Termination by platform policy | T3 | P partial | measure | [#56](https://github.com/Mivr/c-rigor-gate/issues/56), [#139](https://github.com/Mivr/c-rigor-gate/issues/139) |
| [LIF-07](catalog.md#lif-07) | Permission or capability revoked mid-run | T2 | P partial | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78) |
| [LIF-08](catalog.md#lif-08) | Wrong or silent behaviour on lost or flaky connectivity | T2 | P partial | test | [#134](https://github.com/Mivr/c-rigor-gate/issues/134) |
| [LIF-09](catalog.md#lif-09) | Unsynced local changes lost | T2 | P partial | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#129](https://github.com/Mivr/c-rigor-gate/issues/129) |
| [LIF-10](catalog.md#lif-10) | Sync conflict resolved by device clock | T2 | P partial | test | [#118](https://github.com/Mivr/c-rigor-gate/issues/118) |
| [LIF-11](catalog.md#lif-11) | Stale cache shown as current | T2 | G gap | test | [#140](https://github.com/Mivr/c-rigor-gate/issues/140) |
| [LIF-12](catalog.md#lif-12) | Device and OS fragmentation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [LIF-13](catalog.md#lif-13) | Layout not verified for every display geometry | T0 | P partial | rule | [#142](https://github.com/Mivr/c-rigor-gate/issues/142), [#143](https://github.com/Mivr/c-rigor-gate/issues/143), [#144](https://github.com/Mivr/c-rigor-gate/issues/144), [#159](https://github.com/Mivr/c-rigor-gate/issues/159) |
| [LIF-14](catalog.md#lif-14) | Client install or update failure | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [LIF-15](catalog.md#lif-15) | Long-uptime degradation | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#139](https://github.com/Mivr/c-rigor-gate/issues/139), [#173](https://github.com/Mivr/c-rigor-gate/issues/173), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| [LIF-16](catalog.md#lif-16) | Process alive but hung, and not recovered | T2 | G gap | test | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| [LIF-17](catalog.md#lif-17) | Wrong state after a power cut | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| [LIF-18](catalog.md#lif-18) | OS or other UI surfaces over the kiosk | T0 | G gap | rule | [#247](https://github.com/Mivr/c-rigor-gate/issues/247) |
| [LIF-19](catalog.md#lif-19) | Previous user's session visible to the next user | T0 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#137](https://github.com/Mivr/c-rigor-gate/issues/137) |
| [LIF-20](catalog.md#lif-20) | Screen burn-in and image retention | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [LIF-21](catalog.md#lif-21) | Peripheral loss not handled | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |

<a name="eng"></a>
## ENG — Energy and thermal

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [ENG-01](catalog.md#eng-01) | No-sleep bug (power hold never released) | T0 | G gap | rule | [#259](https://github.com/Mivr/c-rigor-gate/issues/259) |
| [ENG-02](catalog.md#eng-02) | Sleep conflict | T2 | G gap | test | [#138](https://github.com/Mivr/c-rigor-gate/issues/138) |
| [ENG-03](catalog.md#eng-03) | Polling and excessive wake-ups | T0 | P partial | rule | [#259](https://github.com/Mivr/c-rigor-gate/issues/259) |
| [ENG-04](catalog.md#eng-04) | Unnecessary workload | T2 | G gap | test | [#160](https://github.com/Mivr/c-rigor-gate/issues/160) |
| [ENG-05](catalog.md#eng-05) | Work continuing when nobody can observe it | T0 | G gap | rule | [#259](https://github.com/Mivr/c-rigor-gate/issues/259) |
| [ENG-06](catalog.md#eng-06) | Retry loops and respawn into the same failure | T0 | G gap | rule | [#167](https://github.com/Mivr/c-rigor-gate/issues/167), [#183](https://github.com/Mivr/c-rigor-gate/issues/183) |
| [ENG-07](catalog.md#eng-07) | Energy-greedy API or operation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [ENG-08](catalog.md#eng-08) | Radio, GPS and sensor misuse | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [ENG-09](catalog.md#eng-09) | Busy-wait loops | T0 | P partial | rule | [#97](https://github.com/Mivr/c-rigor-gate/issues/97) |
| [ENG-10](catalog.md#eng-10) | Thermal throttling and overheating | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [ENG-11](catalog.md#eng-11) | Wrong behaviour at low or lost battery or supply | T2 | P partial | test | [#129](https://github.com/Mivr/c-rigor-gate/issues/129), [#138](https://github.com/Mivr/c-rigor-gate/issues/138) |
| [ENG-12](catalog.md#eng-12) | Drain caused by the environment | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [ENG-13](catalog.md#eng-13) | Energy regression | T3 | P partial | measure | [#260](https://github.com/Mivr/c-rigor-gate/issues/260) |

<a name="a11y"></a>
## A11Y — Accessibility and inclusivity

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [A11Y-01](catalog.md#a11y-01) | No accessibility tree in a self-drawn UI | T0 | P partial | rule | [#142](https://github.com/Mivr/c-rigor-gate/issues/142), [#150](https://github.com/Mivr/c-rigor-gate/issues/150) |
| [A11Y-02](catalog.md#a11y-02) | Missing or duplicate accessible name | T0 | P partial | rule | [#149](https://github.com/Mivr/c-rigor-gate/issues/149) |
| [A11Y-03](catalog.md#a11y-03) | Insufficient contrast | T0 | G gap | rule | [#146](https://github.com/Mivr/c-rigor-gate/issues/146) |
| [A11Y-04](catalog.md#a11y-04) | Touch targets too small or too close | T0 | P partial | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145) |
| [A11Y-05](catalog.md#a11y-05) | Information carried by only one sense | T0 | G gap | rule | [#147](https://github.com/Mivr/c-rigor-gate/issues/147) |
| [A11Y-06](catalog.md#a11y-06) | Text cannot be scaled | T0 | G gap | rule | [#143](https://github.com/Mivr/c-rigor-gate/issues/143), [#144](https://github.com/Mivr/c-rigor-gate/issues/144) |
| [A11Y-07](catalog.md#a11y-07) | Not operable without touch, or focus order wrong | T2 | G gap | test | [#154](https://github.com/Mivr/c-rigor-gate/issues/154) |
| [A11Y-08](catalog.md#a11y-08) | Focus indicator missing or obscured | T0 | G gap | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145), [#146](https://github.com/Mivr/c-rigor-gate/issues/146), [#147](https://github.com/Mivr/c-rigor-gate/issues/147), [#154](https://github.com/Mivr/c-rigor-gate/issues/154) |
| [A11Y-09](catalog.md#a11y-09) | Time limits that cannot be extended | T0 | G gap | rule | [#151](https://github.com/Mivr/c-rigor-gate/issues/151) |
| [A11Y-10](catalog.md#a11y-10) | Flashing and motion hazards | T0 | G gap | rule | [#152](https://github.com/Mivr/c-rigor-gate/issues/152) |
| [A11Y-11](catalog.md#a11y-11) | Gesture-only operation | T0 | G gap | rule | [#153](https://github.com/Mivr/c-rigor-gate/issues/153) |
| [A11Y-12](catalog.md#a11y-12) | Status messages not announced | T0 | G gap | rule | [#150](https://github.com/Mivr/c-rigor-gate/issues/150) |
| [A11Y-13](catalog.md#a11y-13) | Content language not declared | T0 | P partial | rule | [#150](https://github.com/Mivr/c-rigor-gate/issues/150) |
| [A11Y-14](catalog.md#a11y-14) | Controls out of reach or out of view | T0 | G gap | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145) |
| [A11Y-15](catalog.md#a11y-15) | Assistive-technology incompatibility | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [A11Y-16](catalog.md#a11y-16) | Cognitive barriers: help, repeated entry, authentication | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [A11Y-17](catalog.md#a11y-17) | Language and cultural exclusion | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="use"></a>
## USE — Usability and interaction quality (not accessibility)

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [USE-01](catalog.md#use-01) | Transient message too short to read | T0 | G gap | rule | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#151](https://github.com/Mivr/c-rigor-gate/issues/151) |
| [USE-02](catalog.md#use-02) | Overlay hides controls and takes the input | T0 | P partial | rule | [#145](https://github.com/Mivr/c-rigor-gate/issues/145) |
| [USE-03](catalog.md#use-03) | Interaction differs by language | T2 | P partial | test | [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| [USE-04](catalog.md#use-04) | No visible selected or active state | T0 | G gap | rule | [#147](https://github.com/Mivr/c-rigor-gate/issues/147), [#148](https://github.com/Mivr/c-rigor-gate/issues/148), [#159](https://github.com/Mivr/c-rigor-gate/issues/159) |
| [USE-05](catalog.md#use-05) | UI shows the commanded state instead of the actual state | T0 | P partial | test | [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#170](https://github.com/Mivr/c-rigor-gate/issues/170) |
| [USE-06](catalog.md#use-06) | Silent action outcome | T0 | P partial | rule | [#51](https://github.com/Mivr/c-rigor-gate/issues/51), [#52](https://github.com/Mivr/c-rigor-gate/issues/52), [#155](https://github.com/Mivr/c-rigor-gate/issues/155) |
| [USE-07](catalog.md#use-07) | Destructive action without confirmation or undo | T0 | G gap | rule | [#156](https://github.com/Mivr/c-rigor-gate/issues/156) |
| [USE-08](catalog.md#use-08) | Repeated activation runs an action twice | T0 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#157](https://github.com/Mivr/c-rigor-gate/issues/157) |
| [USE-09](catalog.md#use-09) | Dead-end or unreachable UI state | T1 | P partial | analysis | [#158](https://github.com/Mivr/c-rigor-gate/issues/158) |
| [USE-10](catalog.md#use-10) | Invalid input accepted, then rejected late | T0 | G gap | rule | [#153](https://github.com/Mivr/c-rigor-gate/issues/153) |
| [USE-11](catalog.md#use-11) | Unclear or wrong error messages | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [USE-12](catalog.md#use-12) | Inconsistent interaction conventions | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [USE-13](catalog.md#use-13) | Locale-specific formatting and layout breakage | T2 | P partial | test | [#144](https://github.com/Mivr/c-rigor-gate/issues/144), [#148](https://github.com/Mivr/c-rigor-gate/issues/148) |
| [USE-14](catalog.md#use-14) | Learnability and self-descriptiveness shortfall | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [USE-15](catalog.md#use-15) | Shortfall in quality in use | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="rt"></a>
## RT — Real-time behaviour

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [RT-01](catalog.md#rt-01) | Missed deadline from unbounded or under-estimated WCET | T1 | G gap | analysis | [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#172](https://github.com/Mivr/c-rigor-gate/issues/172), [#173](https://github.com/Mivr/c-rigor-gate/issues/173) |
| [RT-02](catalog.md#rt-02) | Timing validated only by measurement on complex hardware | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [RT-03](catalog.md#rt-03) | Multicore and shared-resource interference | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [RT-04](catalog.md#rt-04) | Unbounded priority inversion | T0 | G gap | rule | [#96](https://github.com/Mivr/c-rigor-gate/issues/96) |
| [RT-05](catalog.md#rt-05) | Non-deterministic operation on a deadline path | T0 | P partial | rule | [#66](https://github.com/Mivr/c-rigor-gate/issues/66), [#95](https://github.com/Mivr/c-rigor-gate/issues/95) |
| [RT-06](catalog.md#rt-06) | Unbounded blocking on shared resources or I/O | T1 | G gap | rule | [#178](https://github.com/Mivr/c-rigor-gate/issues/178) |
| [RT-07](catalog.md#rt-07) | Schedulability never analysed, or overload | T1 | G gap | analysis | [#172](https://github.com/Mivr/c-rigor-gate/issues/172) |
| [RT-08](catalog.md#rt-08) | Release and output jitter | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [RT-09](catalog.md#rt-09) | Interrupt latency and interrupt overload | T1 | G gap | analysis | [#175](https://github.com/Mivr/c-rigor-gate/issues/175) |
| [RT-10](catalog.md#rt-10) | Spurious or unexpected interrupt | T2 | G gap | test | [#175](https://github.com/Mivr/c-rigor-gate/issues/175) |
| [RT-11](catalog.md#rt-11) | Timing coupling between tasks, or between ISR and task | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#284](https://github.com/Mivr/c-rigor-gate/issues/284) |
| [RT-12](catalog.md#rt-12) | Event loss or growing latency under bursts | T2 | P partial | adopt | [#179](https://github.com/Mivr/c-rigor-gate/issues/179), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| [RT-13](catalog.md#rt-13) | Timer drift and accumulated time error | T0 | P partial | rule | [#117](https://github.com/Mivr/c-rigor-gate/issues/117) |
| [RT-14](catalog.md#rt-14) | Undefined response to a deadline overrun | T2 | P partial | test | [#171](https://github.com/Mivr/c-rigor-gate/issues/171) |
| [RT-15](catalog.md#rt-15) | General-purpose OS latency on a Linux controller | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="hw"></a>
## HW — Hardware interaction and physical faults

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [HW-01](catalog.md#hw-01) | Soft error in logic or memory (bit flip) | T2 | G gap | test | [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| [HW-02](catalog.md#hw-02) | Undetected corruption of stored code or data | T2 | G gap | test | [#198](https://github.com/Mivr/c-rigor-gate/issues/198) |
| [HW-03](catalog.md#hw-03) | Brown-out | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-04](catalog.md#hw-04) | Unsafe output during reset, boot or brown-out | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-05](catalog.md#hw-05) | Stuck or welded actuator contact | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-06](catalog.md#hw-06) | Mismatch between commanded and actual state | T0 | P partial | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#170](https://github.com/Mivr/c-rigor-gate/issues/170) |
| [HW-07](catalog.md#hw-07) | Non-idempotent actuator commands over an unreliable link | T0 | P partial | rule | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#169](https://github.com/Mivr/c-rigor-gate/issues/169) |
| [HW-08](catalog.md#hw-08) | Sensor faults: saturation, spikes, missing correction | T2 | G gap | test | [#141](https://github.com/Mivr/c-rigor-gate/issues/141) |
| [HW-09](catalog.md#hw-09) | Peripheral timing and bus errors | T2 | P partial | adopt | [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| [HW-10](catalog.md#hw-10) | Register access compiled away (missing volatile) | T0 | G gap | rule | [#176](https://github.com/Mivr/c-rigor-gate/issues/176) |
| [HW-11](catalog.md#hw-11) | Hardware configuration or lock-bit errors | T2 | G gap | test | [#177](https://github.com/Mivr/c-rigor-gate/issues/177) |
| [HW-12](catalog.md#hw-12) | Uninitialised or wrongly retained RAM across reset | T2 | C covered | — | — |
| [HW-13](catalog.md#hw-13) | Watchdog blind to a hung task | T0 | G gap | rule | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| [HW-14](catalog.md#hw-14) | Watchdog absent, disabled, or with no defined bite | T0 | G gap | rule | [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| [HW-15](catalog.md#hw-15) | Reset loses diagnostics | T2 | G gap | test | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| [HW-16](catalog.md#hw-16) | Boot or reset loop | T2 | G gap | test | [#135](https://github.com/Mivr/c-rigor-gate/issues/135), [#167](https://github.com/Mivr/c-rigor-gate/issues/167) |
| [HW-17](catalog.md#hw-17) | Firmware update bricking | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-18](catalog.md#hw-18) | Flash wear-out | T0 | G gap | rule | [#203](https://github.com/Mivr/c-rigor-gate/issues/203) |
| [HW-19](catalog.md#hw-19) | Flash data retention loss | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-20](catalog.md#hw-20) | Clock source faults | T3 | P partial | adopt | [#173](https://github.com/Mivr/c-rigor-gate/issues/173), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| [HW-21](catalog.md#hw-21) | Unit-to-unit hardware variation | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-22](catalog.md#hw-22) | Ageing components | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-23](catalog.md#hw-23) | EMI, ESD and environmental stress | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [HW-24](catalog.md#hw-24) | Driver or hardware-software assumption mismatch | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="saf"></a>
## SAF — Safety and hazard control

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [SAF-01](catalog.md#saf-01) | No defined safe state | T1 | P partial | analysis | [#122](https://github.com/Mivr/c-rigor-gate/issues/122), [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#168](https://github.com/Mivr/c-rigor-gate/issues/168) |
| [SAF-02](catalog.md#saf-02) | Fail-stop policy on a non-critical fault | T2 | G gap | test | [#78](https://github.com/Mivr/c-rigor-gate/issues/78), [#86](https://github.com/Mivr/c-rigor-gate/issues/86) |
| [SAF-03](catalog.md#saf-03) | Missing degraded mode | T2 | P partial | adopt | [#123](https://github.com/Mivr/c-rigor-gate/issues/123), [#134](https://github.com/Mivr/c-rigor-gate/issues/134), [#136](https://github.com/Mivr/c-rigor-gate/issues/136), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#290](https://github.com/Mivr/c-rigor-gate/issues/290) |
| [SAF-04](catalog.md#saf-04) | Hazardous output without an independent interlock | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SAF-05](catalog.md#saf-05) | Single software event starts a hazard | T2 | G gap | test | [#125](https://github.com/Mivr/c-rigor-gate/issues/125), [#136](https://github.com/Mivr/c-rigor-gate/issues/136), [#169](https://github.com/Mivr/c-rigor-gate/issues/169) |
| [SAF-06](catalog.md#saf-06) | Out-of-sequence or stale command executes | T1 | G gap | analysis | [#122](https://github.com/Mivr/c-rigor-gate/issues/122), [#125](https://github.com/Mivr/c-rigor-gate/issues/125) |
| [SAF-07](catalog.md#saf-07) | Unsafe defaults at start-up or reset | T0 | G gap | rule | [#168](https://github.com/Mivr/c-rigor-gate/issues/168) |
| [SAF-08](catalog.md#saf-08) | Monitor in the same fault-containment region | T2 | G gap | test | [#136](https://github.com/Mivr/c-rigor-gate/issues/136) |
| [SAF-09](catalog.md#saf-09) | Common-mode failure of redundant channels | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SAF-10](catalog.md#saf-10) | Mode confusion | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SAF-11](catalog.md#saf-11) | Operator desensitisation and proceed-after-error | T2 | G gap | test | [#136](https://github.com/Mivr/c-rigor-gate/issues/136) |
| [SAF-12](catalog.md#saf-12) | Unsafe or missing human override | T2 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SAF-13](catalog.md#saf-13) | Hazard warning or alarm failure | T2 | G gap | test | [#136](https://github.com/Mivr/c-rigor-gate/issues/136) |
| [SAF-14](catalog.md#saf-14) | Unsafe integration of components | T2 | P partial | rule | [#174](https://github.com/Mivr/c-rigor-gate/issues/174) |
| [SAF-15](catalog.md#saf-15) | Reuse without re-analysis | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SAF-16](catalog.md#saf-16) | Unidentified hazard | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [SAF-17](catalog.md#saf-17) | Safety that depends on field patches | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |

<a name="mnt"></a>
## MNT — Maintainability, evolvability and analysability

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [MNT-01](catalog.md#mnt-01) | Excess size and complexity per unit | T0 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#262](https://github.com/Mivr/c-rigor-gate/issues/262) |
| [MNT-02](catalog.md#mnt-02) | Coupling, fan-out and dependency cycles | T0 | C covered | — | — |
| [MNT-03](catalog.md#mnt-03) | Duplication | T2 | G gap | analysis | [#264](https://github.com/Mivr/c-rigor-gate/issues/264) |
| [MNT-04](catalog.md#mnt-04) | Dead, unreachable or unused code | T1 | P partial | analysis | [#119](https://github.com/Mivr/c-rigor-gate/issues/119), [#265](https://github.com/Mivr/c-rigor-gate/issues/265) |
| [MNT-05](catalog.md#mnt-05) | Unclear ownership of mutable state | T0 | P partial | rule | [#93](https://github.com/Mivr/c-rigor-gate/issues/93), [#267](https://github.com/Mivr/c-rigor-gate/issues/267) |
| [MNT-06](catalog.md#mnt-06) | Hidden control and data flow | T0 | P partial | rule | [#263](https://github.com/Mivr/c-rigor-gate/issues/263) |
| [MNT-07](catalog.md#mnt-07) | Low analysability for static tools | T0 | P partial | analysis | [#32](https://github.com/Mivr/c-rigor-gate/issues/32), [#57](https://github.com/Mivr/c-rigor-gate/issues/57), [#119](https://github.com/Mivr/c-rigor-gate/issues/119) |
| [MNT-08](catalog.md#mnt-08) | Low controllability | T0 | C covered | — | — |
| [MNT-09](catalog.md#mnt-09) | Low observability | T0 | G gap | rule | [#266](https://github.com/Mivr/c-rigor-gate/issues/266) |
| [MNT-10](catalog.md#mnt-10) | Misuse-prone API | T0 | G gap | rule | [#76](https://github.com/Mivr/c-rigor-gate/issues/76), [#267](https://github.com/Mivr/c-rigor-gate/issues/267) |
| [MNT-11](catalog.md#mnt-11) | Dependency rot | T0 | P partial | rule | [#231](https://github.com/Mivr/c-rigor-gate/issues/231), [#235](https://github.com/Mivr/c-rigor-gate/issues/235) |
| [MNT-12](catalog.md#mnt-12) | Missing traceability | T0 | G gap | rule | [#268](https://github.com/Mivr/c-rigor-gate/issues/268) |
| [MNT-13](catalog.md#mnt-13) | Wrong or drifting documentation | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [MNT-14](catalog.md#mnt-14) | Erosion of quality budgets | T0 | P partial | rule | [#35](https://github.com/Mivr/c-rigor-gate/issues/35), [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#272](https://github.com/Mivr/c-rigor-gate/issues/272) |
| [MNT-15](catalog.md#mnt-15) | Naming, shadowing and magic literals | T0 | P partial | rule | [#269](https://github.com/Mivr/c-rigor-gate/issues/269) |

<a name="ver"></a>
## VER — Failures of the verification process itself

| ID | Class | Tier | Gate on main | Gap kind | Closed by |
|---|---|---|---|---|---|
| [VER-01](catalog.md#ver-01) | Correlated errors between code and tests | T4 | P partial | test | [#281](https://github.com/Mivr/c-rigor-gate/issues/281) |
| [VER-02](catalog.md#ver-02) | Weak or missing oracle | T2 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#273](https://github.com/Mivr/c-rigor-gate/issues/273), [#274](https://github.com/Mivr/c-rigor-gate/issues/274) |
| [VER-03](catalog.md#ver-03) | Vacuous pass | T2 | P partial | test | [#276](https://github.com/Mivr/c-rigor-gate/issues/276) |
| [VER-04](catalog.md#ver-04) | Gate configuration weakened | T0 | P partial | rule | [#34](https://github.com/Mivr/c-rigor-gate/issues/34), [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#272](https://github.com/Mivr/c-rigor-gate/issues/272) |
| [VER-05](catalog.md#ver-05) | Metric overfitting by the author | T4 | P partial | rule | [#273](https://github.com/Mivr/c-rigor-gate/issues/273) |
| [VER-06](catalog.md#ver-06) | Equivalent and unkilled mutants mishandled | T4 | P partial | analysis | [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#275](https://github.com/Mivr/c-rigor-gate/issues/275) |
| [VER-07](catalog.md#ver-07) | Flaky gates | T0 | P partial | rule | [#277](https://github.com/Mivr/c-rigor-gate/issues/277), [#278](https://github.com/Mivr/c-rigor-gate/issues/278) |
| [VER-08](catalog.md#ver-08) | Unsound or misconfigured analyser | T2 | P partial | test | [#279](https://github.com/Mivr/c-rigor-gate/issues/279) |
| [VER-09](catalog.md#ver-09) | Dynamic checks read as proof of absence | T0 | P partial | rule | [#36](https://github.com/Mivr/c-rigor-gate/issues/36), [#280](https://github.com/Mivr/c-rigor-gate/issues/280) |
| [VER-10](catalog.md#ver-10) | Unreproducible or under-powered fuzzing | T2 | P partial | adopt | [#106](https://github.com/Mivr/c-rigor-gate/issues/106), [#283](https://github.com/Mivr/c-rigor-gate/issues/283), [#289](https://github.com/Mivr/c-rigor-gate/issues/289) |
| [VER-11](catalog.md#ver-11) | Alarm fatigue and false-positive triage cost | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [VER-12](catalog.md#ver-12) | Coverage illusion | T2 | P partial | test | [#81](https://github.com/Mivr/c-rigor-gate/issues/81), [#274](https://github.com/Mivr/c-rigor-gate/issues/274) |
| [VER-13](catalog.md#ver-13) | Unverified toolchain | T2 | P partial | test | [#229](https://github.com/Mivr/c-rigor-gate/issues/229), [#236](https://github.com/Mivr/c-rigor-gate/issues/236) |
| [VER-14](catalog.md#ver-14) | Proof and model assumption gaps | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [VER-15](catalog.md#ver-15) | Specification errors and missing requirements | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [VER-16](catalog.md#ver-16) | Quality requirements dropped silently | T0 | P partial | rule | [#31](https://github.com/Mivr/c-rigor-gate/issues/31), [#34](https://github.com/Mivr/c-rigor-gate/issues/34), [#35](https://github.com/Mivr/c-rigor-gate/issues/35), [#36](https://github.com/Mivr/c-rigor-gate/issues/36), [#270](https://github.com/Mivr/c-rigor-gate/issues/270), [#272](https://github.com/Mivr/c-rigor-gate/issues/272) |
| [VER-17](catalog.md#ver-17) | Quality requirements misunderstood or unmeasurable | T4 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [VER-18](catalog.md#ver-18) | Test environment differs from target | T3 | N outside the gate | — | listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30) |
| [VER-19](catalog.md#ver-19) | Regression reintroduced | T0 | P partial | rule | [#282](https://github.com/Mivr/c-rigor-gate/issues/282) |

# Limits

- A reading, not a run: no product was graded to produce this table.
- It describes `main` at `b100f9c`. It is not regenerated when a check lands; the issues are the live state.
- Tiers are the catalog builders' judgement. A class rated removable may turn out to need a test.
- The per-class notes on what is missing are not published here; each issue states what its check adds and what it still does not show.
