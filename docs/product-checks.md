# Semantic product checks (T004)

T002's suppression scan reads source text, and C can defeat a line regex (a line splice inside
`#pragma`, `_Pr##agma` by token pasting, `__attribute__((x))` behind a macro, inline assembly, a call
spelled through a macro alias). Product code also shares a process with the test framework, so it could
try to forge a result (kill the runner, `_exit(0)`, rewrite the results file). Both are closed by
checking what the compiler and the linker actually saw, as cached build actions on RE.

## 1. `<name>_facts` (rules/facts.bzl, native/scan/cscan.c)
`c_library`, `c_binary`, `c_test` and `c_fuzz` each define `<name>_facts`, built in the **release**
platform only (`target_compatible_with = toolchains//:release`). The action reads, per source, the
prelude's own sub-targets of the real compile: `[objects][<unit>][preprocessed]` (the `clang -E -dD` text
of the same compile command, same flags, same toolchain) and the release object. The scanner (`rigor-scan cscan`,
run on RE) writes one JSON file:

```
{"schema":1,"label":"//pkg:name","kind":"c_library","deps":["//pkg:dep",...],
 "units":[{"name":"a.c.o","defined":[..],"weak":[..],"undefined":[..],
           "pragmas":[{"file","line","text"}],"attributes":[{"name","file","line"}],
           "identifiers":[{"name","file","line","gate"}],"guards":[{"file","line","function"}]}]}
```
`gate` and `guards` (T131) are optional for the reader: older facts lack them (nothing is the gate's then). `gate` says
whether the compiler read the identifier's file from the gate's own tree: a file of `buck-out/<v>/{gen,art}/<cell>/` under
a cell other than the product's (`--product-cell`, the cell of the scanned target: `product` in a grade, `root` in the
gate's own selftests, #361; the mutation generator decides "a header of another cell" the same way), where
`buck-out/<v>` is the action's real output root (#317: relative to the action's working directory or
absolute below it, `<v>` read from the action's own `--out`; a `buck-out` segment anywhere else in a path is a plain
directory name, and a product path with one never enters the tree), or under the
header tree `rules/facts.bzl` names with `--gate-marker` (`/<cell>/<package>/__require__/`, for a gate that is the root cell).
It comes from the path of the line marker, never from the include spelling or the display path (`rt/require.h` is the
same text for the gate's header and for a product's header of that name). `guards` lists every call of `rigor_require` in
product text (not in the gate's file) with the function it is in (docs/require.md).
Every `file` names a product file by its product-relative path: in a grade the product's cell lies at `<cell>/` of the
tree and Buck2 hands its sources as `<cell>/core/core.c`; the scanner (`--product-root`, the cell
root as Buck2 renders it, #402, docs/trust.md "Cell names") takes the cell's directory off, and a path that is neither
the toolchain's, of the output root nor of the cell stops the scan.
* **Preprocessed text:** every `#pragma` line (so `_Pragma`, splices, pasting and digraphs all show up as
  pragma lines), every *watched* identifier outside strings (`asm`, `__asm`,
  `__asm__`, `goto`, `_Pragma`, `__pragma`, the alloca spellings and the measured prefix-less builtins below; and
  every identifier with one of the prefixes `__builtin_`, `__sync_`, `__atomic_`,
  `__c11_atomic_`, `__opencl_atomic_`, `__hip_atomic_`, `__scoped_atomic_`), and every identifier inside
  `__attribute__((...))` / `__attribute((...))` / `[[...]]` (any nesting, any line; digraphs are read as
  their primary spelling). `#define`/`#undef` lines (kept by `-dD`) are not scanned as code: only
  expansions count. Text from a file below the toolchain's own header directories
  (`toolchains//:system-roots`, decided by path, not by the system-header flag a product could set with a
  pragma) is skipped as product text; so are `<built-in>` and `<command line>`, and (T108) the exported header
  trees of the gate-owned third-party libraries (path is `buck-out/<version>/art/<gate cell>/third_party/...`, anchored right after the version, T133; passed by
  `rules/facts.bzl` as `--vendor-marker`; a macro such a header defines counts like a toolchain macro for
  `reserved-macro`). Config hashes are removed
  from reported paths. Three more kinds of fact are reported as identifiers (the schema-1 facts file has
  no other place for them; see "Builtins" below): `#define X` / `#undef X` for a product macro directive
  on a reserved name, and `#include <h>` for a toolchain header entered inside a product brace. A fourth (T131): the name
  `rigor_require` itself for a product use that is not a call (a declaration, a definition, an address), and `#define
  rigor_require` / `#undef rigor_require` of a product (reported whatever the name's status in the toolchain). A fifth
  (#320): `#define X` / `#undef X` of the include guard of one of the gate's own headers (`RIGOR_RT_PLATFORM_H`,
  `RIGOR_RT_REQUIRE_H`, `RIGOR_RT_CONV_H`, `CTEST_H`, ...) anywhere but in that header itself. `rules/facts.bzl` hands
  the scanner every header that `gate//rt:require`, `gate//rt:conv` and `gate//ctest:ctest` export (`--gate-header`,
  from the libraries' own `headers`, not a list), and the scanner reads each guard from the file: its first directive
  `#ifndef X` (or `#if !defined(X)`), its second `#define X`, as clang reads them (#330: the one lexer, so also spelled
  `%:` or `??=`, after a byte order mark, with splices or comments across lines); a gate header without one stops the
  action. The header's
  own definition is text read from the gate's header trees (the `gate` flag) or the header file itself (the gate's own
  sources include their headers at their source path); any other file, a product file spelled `rt/platform.h` among
  them, is the product's. A sixth (#325): `#define X` / `#undef X` of a name that the unit's toolchain text declares or
  that the text of a gate header the unit read uses. The toolchain's names are the identifiers of its text outside
  braces (fail-closed: the names of typedefs, functions and objects, and whatever else their declarations name, such as
  tags) and every enumerator, as the preprocessed unit shows them; members, the code of function bodies and the
  parameter names of a function declarator (`N` of `mbedtls_mpi *N`: a later macro of that name changes nothing the
  header declared) are not counted. Text of the gate-owned third-party libraries counts like the toolchain's. A gate
  header's names are read from its file (the same `--gate-header` files): every identifier of its text except those of
  `#include` and `#error` lines and the parameters of its function-like macros, so its declarations, its enumerators,
  its parameters, its macros, the names their bodies use (`ctest_check`) and the toolchain names it relies on
  (`size_t`, `int32_t`, `UINT16_MAX`). All of them count for a `#define` written before the header's own `#define` of
  its guard (`#define alen *p` before `ctest.h` changes a parameter's type); after it, only what the header still
  changes: what its text declares outside braces (as for the toolchain), its macros and the names their bodies use, so
  `#define n 4` after `ctest.h` is the product's. A unit read a gate header when the header's own `#define` of its guard
  is in its text. The header's own definition of such a name (gate text, or the file of a header whose text uses the
  name) is not a finding.
* **Symbols:** `llvm-nm -g --format=posix` of the object: defined, weak/indirect defined (`W V i I u`) and
  undefined (`U w v`) external symbols. A listing line is the name, the letter and at most two hexadecimal numbers, one space
  apart, and a line of a `--format=sysv` listing after its heading has the seven columns and a name without a blank
  (#429): a name with a blank, a tab or a line break would be split into other names, so the scanner refuses the object
  (`unreadable nm line` or `unreadable nm symbol name`).

The facts action fails the build if the compiler produced a different number of units than `srcs`.
Every number of a facts file, line numbers, sizes and measures alike, is a non-negative integer written without a sign that fits in a signed 64-bit integer (below 2^63). A facts file with `-0` or a larger number is refused, like any other malformed facts file (#421).
It is a plain cacheable action: unchanged inputs are a cache hit; a source edit that does not change the
preprocessed text and the object is also a hit.

Gate-owned inputs: `toolchains//:libc_symbols` (every symbol the pinned glibc's shared libraries
export, one per line) and `policy/<product>.toml`.

## 2. `rigor facts --gate G --facts DIR --policy P.toml [--libc F] [--third-party DIR] [--out F]`
`DIR` holds one `*.json` per target, the product's and `//ctest:ctest_facts` (nothing else: a stray file,
a symlink, an empty directory, a duplicate label or a malformed file is exit 2). The driver builds
`//...` `_facts` targets (`buck2 build --show-output`) and copies them there.
The two gates are two runs (`--gate semantic-suppressions`, `--gate symbols`, `--libc` required for the
latter), each with its own `--out` like every other gate.

### Gate `semantic-suppressions`
| Rule | When |
|---|---|
| `pragma` | any `#pragma` in product text after preprocessing |
| `pragma-operator` | `_Pragma` / `__pragma` survives preprocessing |
| `inline-asm` | `asm`, `__asm`, `__asm__` |
| `goto` | the keyword `goto`, a plain `goto label` or a computed `goto *p`, in any graded target, tests and fuzz targets included (#263, MNT-06). Like `asm` it is found in the preprocessed text, so a macro that expands to `goto` is caught where it is used. A `goto` in a toolchain header's inline function is charged to the product unit that calls it. Fields: name, file, line |
| `forbidden-attribute` | an attribute (`__x__` spelling normalised) of this list: `optnone`, `no_instrument_function`, `no_profile_instrument_function`, `disable_sanitizer_instrumentation`, `no_sanitize`, `no_sanitize_address/memory/thread`, `no_address_safety_analysis`, `no_stack_protector`, `weak`, `weakref`, `alias`, `ifunc`, `constructor`, `destructor`, `section`, `used`, `visibility`, `naked`. `packed`, `aligned`, `cleanup` and `noreturn` are `guarded-feature` instead. |
| `line-directive` | a line marker the compiler did not write: a flag-less marker that names another file, or goes back in the same file (a user `#line`), or a return marker that does not name the file it returns to. Markers are never believed: the file stays the one the compiler is really reading, so a `#line` naming a system header cannot hide the text after it |
| `banned-builtin` | `alloca`, `__alloca`, `_alloca`, and every `__builtin_alloca*` (`_with_align`, `_uninitialized`, ...). No policy can allow it (`allow_builtins` naming one is exit 2) |
| `forbidden-builtin` | any other builtin (a watched prefix, or a measured prefix-less builtin) that is not in the list of allowed ones, `native/src/semantic_table.c` (the four `__builtin_va_*` of `<stdarg.h>` included, unless the target is a `c_test` or `c_fuzz`); except `__builtin_trap`/`__builtin_unreachable`/`__builtin_debugtrap`/`__atomic_load_n`/`__atomic_store_n` (the lock-free flag primitive; no other `__atomic_*`, `__sync_*` or `__c11_atomic_*`; the memory-order argument is not checked, the facts carry identifier names only) where the module's `allow_builtins` lists it, and `__builtin_setjmp`/`__builtin_longjmp` where the module may reference `setjmp`/`longjmp` (`deny_exempt`, or `allow` when the symbol is not denied) |
| `reserved-macro` | a product `#define`/`#undef` of a reserved identifier (`__x`, `_X`), a C keyword, or a name a toolchain or gate-owned third-party header (or `<built-in>`/`<command line>`) also defines or undefines in that unit; or (#320, VER-04) of the include guard of one of the gate's own headers: defined before the include, it skips the header's whole text while the include still looks read, so `rt/platform.h`'s asserts (`platform-asserts-missing`, docs/structure.md) would never be compiled. Or (#325, UB-20, VER-04) of a name the unit's toolchain text declares (a typedef, a function, an object, an enumerator: `#define uint16_t uint8_t`, `#define memcpy my_copy`), or that the text of a gate header the unit read uses (`#define size_t uintptr_t` before `rt/platform.h` makes its asserts test another type; `#define ctest_check fake` makes every `CHECK` call the product's function). The gate header's names come from its file, so the order of the `#define` and the `#include` does not matter. Or (#332, UB-20, VER-04) of a name that starts with a reserved prefix of a gate-owned third-party library (`third_party/RESERVED_PREFIXES`, which `rules/facts.bzl` hands the scanner as `--reserved-prefixes`, and the upper-case spelling of each: `MBEDTLS_`, `PSA_`, `LV_`, `LVGL_`, `SRV_`, `TLS_PEER_`), whatever the order; or a product `#define` still defined (no `#undef` of it yet) when the compiler enters a toolchain or vendored header whose own source text uses its name (the file at the path that the line marker names: `#define lv_obj_t my_obj_t` before `lvgl.h`, after which the stored name is `my_obj_t` and `third-party-pointer-stored` does not fire; `#define N NN` before `mbedtls/bignum.h`, which renames a parameter; `#define memcpy my_copy` in a product header before `<string.h>`). The toolchain's declared names above come from its text in the unit, which such a macro has already rewritten; the header's file has not been. `rules/facts.bzl` makes the toolchain's include trees (`toolchains//:system-roots`, `other_outputs`) and the header trees of the target's deps (what their dependents' compiles get) inputs of the facts action, so the file is the one the compile read; a header entered while a product macro is defined that cannot be read fails the action. Each such header file is lexed once per facts action (the #332 sweep below: 104 headers for 1128 units, under half a second in one process). Or (#340, UB-20, VER-04) such a `#define` of a name that header's text produces only by token pasting, which no file spells: glibc's `__MATH_PRECNAME(sin, f)` is `sinf` (`#define sinf my_sinf` before `<math.h>` makes it `my_sinf`), mbedTLS's `MBEDTLS_PRIVATE(s)` is `private_s` (`#define private_s s` before `mbedtls/bignum.h` lets the product read the private member as `s`). Each unit is preprocessed a second time (`rules/facts.bzl`, action `c_inert`) with the compile command the prelude's compilation database holds for it, where the compiler reads every toolchain or vendored header the first run entered from a copy that first saves each product macro and redefines it as itself (`#define sinf sinf`: still defined for `#ifdef`, expanding to its own name) and at its end restores it; a product macro whose body has no identifier (`_POSIX_C_SOURCE 200809L`, a file name in a string) makes no name, and `#if` reads its value, so it stays. The product's own text reads as in the compile. `Collector.produces`: the name is spelled in that header's text in the second run and not in the first. The run keeps every flag of the compile, the sealed warnings and `-Werror` included (a copy is found through its original's include directory, so a toolchain header stays a system header). A second run the compiler refuses, a header it cannot read, or a second run whose first line marker names another file than the first run's (the compile command of another unit: `rules/facts.bzl` matches objects to commands by the prelude's object naming, and an object with no command fails analysis) fails the action; a unit with no such product macro or no toolchain or vendored header has an empty second run. Cost (2026-11-30, local clang 22, host glibc, the 1087 Simple units in one process, release flags): first run plus scan 98.8 s, the second run plus its scan 72.5 s more (+73 %: 47 ms and 19 ms a unit); on the farm the second run is one more action per unit, beside the others, and the facts action itself only scans its output. Only the gate's own text and the headers' own text may define these names. Feature-test macros (`_GNU_SOURCE`, `_POSIX_C_SOURCE`, ...; not `_FORTIFY_SOURCE`) are fine |
| `reserved-identifier` | the name `rigor_require` in product code (a file that is not the gate's) other than called: a `#define` or `#undef` of it, a declaration or definition of a function or object with that name, taking its address. Calling it is the only use (docs/require.md). Fields: name, file, line. This is not the check of declared names: a product that declares a reserved name or two colliding external names is `rigor structure` (`reserved-identifier`, `identifier-collision`, docs/structure.md). |
| `guarded-feature` | a language extension outside a module whose policy lists it under `allow_extensions` (T045): the keywords `register`, `restrict` (also `__restrict`, `__restrict__`), `_Noreturn` (so `noreturn` of `<stdnoreturn.h>`), `typeof` (also `__typeof`, `__typeof__`), `__auto_type`, an array parameter `[static N]` (the fact is named `[static`), and the attributes `packed`, `aligned`, `cleanup`, `noreturn` (`__x__` spelling normalised). Decided on the preprocessed text of the product's own files, like the guarded builtins; the gate's own headers (the `gate` flag of an identifier fact), trusted modules and `c_test`/`c_fuzz` targets (they compile `ctest.h`, which declares `_Noreturn`) are not graded, text from toolchain headers is not scanned. Fields: name, file, line. Extension names: `register restrict noreturn static_array packed aligned cleanup typeof auto_type`. Inside an allowed module the features are as dangerous as before: the rule only makes them few and visible. Deviation from the issue text: there is no separate "declared panic function" exemption for `noreturn`; the module that holds it lists `noreturn`. |
| `macro-shape` | a product `#define` (T046, UB-20) whose body is not a constant, an include guard or one parenthesised expression. Object-like: empty (a guard) or one expression: no `#`, `##`, `defined`, braces, `;` or statement keyword (`if else for while do switch case default goto return break continue`), parentheses and brackets balanced, not starting with a binary operator or comma (`+`, `<`, `,`), not ending with an operator, not only punctuators. Function-like: additionally the whole body is one `( ... )`. The name field is `#macro-shape NAME`. Macros read from the gate's own header trees (`gate//rt:require`, `gate//ctest:ctest`, found by the scanner's computed gate-marker, never by file name) and trusted modules are not graded. `-Wexpansion-to-defined` is a sealed flag (docs/toolchain.md). Single-expression macros still evaluate their arguments more than once |
| `undef-product-macro` | an `#undef` of a macro the product itself defined earlier in the same unit (name field `#undef-product NAME`). `#undef` of a reserved name or a toolchain macro stays `reserved-macro` |
| `block-scope-include` | a toolchain header entered while a product brace is open (inside a function body or a struct) |

An identifier the scanner reports but the table does not know is exit 2 (table and scanner drifted).

### Gate `symbols`
Policy (`policy/<product>.toml`, gate-owned; any defect is exit 2):
```toml
[global]
deny = [...]                 # nothing may reference these...
trusted = ["gate//ctest:ctest"]  # gate-owned modules: only their exports count; nothing is checked on them
[module."//core:core"]
allow = ["memcpy"]           # external symbols beyond what its direct deps define
deny_exempt = []             # entries of global.deny this module may use (this also allows them)
allow_builtins = []          # guarded builtins (trap/unreachable/debugtrap, __atomic_load_n/__atomic_store_n) this module may use
allow_extensions = []        # guarded extensions (register, restrict, noreturn, static_array, packed, aligned, cleanup, typeof, auto_type) this module may use (T045)
exports = ["core_add"]       # every external symbol the module may define (T033)
system_libs = ["pthread"]    # sysroot libraries its c_library declares, exactly (T095; below)
```
For every non-trusted target: undefined symbols minus its own definitions must be defined by a **direct**
dependency, be in `allow` or in `deny_exempt`. Findings:

| Rule | When |
|---|---|
| `denied-symbol` | references a `global.deny` symbol without `deny_exempt` (wins over `allow`); a `c_fuzz` target, and every product target linked into it, also any symbol of the gate's fixed list for fuzz binaries, whatever `allow` and `deny_exempt` say (#449 change 1, #526; docs/fuzz.md) |
| `undeclared-symbol` | references anything else not defined by a direct dep or allowed |
| `symbol-collision` | defines a symbol the C library or a trusted module exports (interposition) |
| `weak-symbol` | defines a weak, indirect or unique symbol |
| `module-not-in-policy` / `policy-module-without-facts` / `trusted-module-without-facts` | facts and policy disagree |
| `missing-dep-facts` | a declared dep has no facts file |
| `unexpected-export` | defines an external symbol that is not in the module's `exports` list (T033) |
| `exports-missing` | the module is not a test or fuzz target and has no `exports` key (T033) |
| `module-imports-outside-allowlist`, `module-has-state`, `library-has-state`, `module-called-directly`, `driver-reached-from-module`, `host-only-reached`, `sim-only-reached`, `system-reaches-other-system`, `generic-module-reaches-outside`, `test-only-reached` | the module kinds of the scope file (#483; "Module kinds" below) |
| `fuzz-hook-defined` | a `c_fuzz` target, or a product target linked into it, defines a function whose name starts with `LLVMFuzzer` (other than `LLVMFuzzerTestOneInput`) or with `__`, listed in `exports` or not (#449 change 1, #526; below) |
| `unused-allow` | info only (T085): an `allow` or `deny_exempt` entry that no object of the module references (a module with no objects reports every entry; fields `list`, `symbol`, `reason = "not referenced"`), or an `allow` entry that a direct dep's exports already cover (`reason = "covered by <dep>"`). Never changes PASS/FAIL; such an entry only widens what a later change may use without review, so remove it |
| `mutable-global-export` | defines an external object in a writable data/bss section, listed or not (T033) |
| `system-lib-not-allowed` | a `c_library` declares `system_libs = [..]` and its policy entry does not list the library (T095; field `lib`) |
| `system-lib-not-declared` | the policy entry lists a `system_libs` entry the module's `c_library` does not declare (T095; field `lib`) |
| `mutable-data` | a module without `allow_mutable_data` defines any writable static data, `static` locals included (T089; below) |
| `policy-level-key` | the module's table still carries the obsolete `level` key (#31: there are no rigor levels); fields `module`, `value` |
| `third-party-lifetime-call` | a module without `owns_ui_objects` references a lifetime-ending export of a vendored library (check 59; field `symbol`; below) |
| `third-party-pointer-stored` | a module without `owns_ui_objects` keeps a name of a vendored library's heap object type in a struct or union member, a file-scope object or a typedef (check 59; fields `symbol`, `storage`, `file`, `line`) |
| `stack-address-escape` | a function returns, stores outside its own frame, or passes to a vendored library's registration function the address of an automatic object (check 64; fields `site` = `return`/`store`/`call`, `callee`, `file`, `line`; below) |
| `ram-over-budget` / `ram-unbudgeted` | a binary links more writable bytes than its `ram-budget.toml` entry, or has no entry (T089; below) |

A product can carry the violations it has today in a shrink-only baseline (`baselines/symbols.toml`, #456): the rules about
its code, per `target` and `symbol` (`test-only-dep` per `target` and `dep`), each with the count of its findings
([baselines.md](baselines.md), which lists the rules). Findings that say the policy is wrong are fixed in the policy.

### Who may end a library object's life (check 59)
A vendored library that owns a heap (LVGL) lists, in its directory under `third_party/`, `LIFETIME_EXPORTS` (the
functions that free or rebuild objects in it: for LVGL `lv_obj_delete`, `lv_obj_delete_async`, `lv_obj_delete_delayed`,
`lv_obj_clean`) and `LIFETIME_TYPES` (its object type names: `lv_obj_t`, `_lv_obj_t`), both strict one-per-line lists
or neither (a lone one is exit 2). A module may reference a listed export, and keep a listed type in storage, only if its
policy table says `owns_ui_objects = true` (the scene owner; at most the modules the policy names). Otherwise `symbols`
reports `third-party-lifetime-call` for each such symbol of the unit (an undefined symbol or a libc-style call) and
`third-party-pointer-stored` for each such name in a declaration that stores: a struct/union member, a file-scope object
or a `typedef` (a typedef would hide the pointer from every later declaration). Parameters, return types, locals,
function declarators and function-pointer members are not storage. The facts come from the token scan of the
preprocessed product text (`stored` key of a unit: `<member|object|typedef> <identifier>` with
file and line); the gate keeps the names of the lists. Tests and fuzzers (`c_test`, `c_fuzz`) are exempt. The rule applies
wherever the library's lists exist. Canaries `third-party-lifetime-call`, `third-party-pointer-stored`,
control `third-party-lifetime-owner`.
What it does not show: inside the owner module a pointer can still dangle (the rule confines, it does not prove), and a
type reached only through `typeof`, a macro-built type name outside the list or a `void *` handle is not seen.

### The address of an automatic object may not escape (check 64)
`symbols` reports `stack-address-escape` for every `return`, `store` and registration `call` that carries the address of
an automatic object (MEM-06, UB-04; CERT DCL30-C, CWE-562). The facts are the `escapes` key of a unit
(one function body at a time, from the token stream of the preprocessed product text):
* an **address** is `&name` of a local, a parameter or a local array element or member (`&buf[2]`, `&s.f`), not
  `&p->m` or `&p[i]` of a pointer; a local array's name used as a value (`ctx->buf = local_buf`, `return buf`, `buf + 2`,
  a cast of it); a local pointer that was assigned one earlier in the function (statement order: a later assignment of
  something else clears it). `static` and `extern` locals are not automatic. `sizeof`, call arguments and subscripts
  are not looked into by `return` and `store` (`return strlen(buf)` is fine);
* `return`: a `return` statement whose expression is an address; `store`: an assignment whose right side is an address and
  whose left side is not the function's own frame: a name the function does not declare (a global), a `static`, a
  `*p`/`(*p).m`, `p->m` or `p[i]` of a pointer, or `local.m->n`. Assigning to a local variable (`p = &x`, `l.p = buf`) is not a store;
* `call NAME`: an address is a top-level argument of a call of `NAME`. A library lists, in `REGISTRATION_CALLS` in its
  directory under `third_party/` (strict one-per-line list, optional), the functions that keep a pointer argument
  after they return (LVGL: event callbacks, timers and the `*_set_user_data` setters). Only a call of a listed name is a
  finding; any other callee only reads, as far as this check can tell.
The check applies to every module, tests and fuzzers included, wherever the fact holds. It is not
interprocedural. Canaries `stack-address-escape`, control `stack-address-read`.
What it does not show: a callee that stores its parameter (`void keep(int *p) { g = p; }` called as `keep(&x)`) is not seen;
the san-mode use-after-return detection is the dynamic backstop. A value copied through `memcpy`, a struct
holding the address returned by value, a branch that assigns an address to a pointer that is later overwritten on the
other branch, a typedef'd or macro-built declaration the scanner reads as an expression, and a left side written as
`a = b = &x` are not seen. Both operands of a conditional count (`return c ? &x : q`).

### System libraries (T095)
`c_library(..., system_libs = ["pthread"])` is the only way for a product to link a sysroot library (a
`#pragma comment(lib, ...)` is a `pragma` finding, correctly). The rules accept bare names from an allow-list, `pthread`
and `X11` (T117, below), and the macro fails analysis for any other name, a duplicate, or a non-list. A `c_test`, `c_binary` and `c_fuzz`
take no such argument (`rigor buckfiles`: `bad-argument`). The cross-check is the symbols gate's: the scanner writes the
facts key `system_libs` (sorted; empty for every kind but `c_library`; required in every product facts file, absent
only from gate-owned third-party facts), the policy lists the same set under the module's table, and **both
directions are errors**, so a stale allow cannot wait for a later declaration. A policy or facts file that names a
library outside the allow-list is exit 2. `native/src/facts.c` and `rules/c.bzl` `_SYSTEM_LIBS` have the same list;
`selftest/files.sh` compares them. The module still needs `allow = ["pthread_create", ...]` for the symbols it references (libpthread
symbols are not in the libc export list of the pinned glibc 2.31 sysroot), and the global deny list still applies.
Canaries `system-lib-not-allowed` and `system-lib-not-declared` pin both directions end to end.

**`X11` (T117).** `system_libs = ["X11"]` links libX11 and its link-time closure from the pinned sysroot: the exported
post-link flags are `-lX11 -lxcb -lXau -lXdmcp`, in that order (the sysroot also holds libbsd and libmd, libXdmcp's
runtime dependencies, as members; nothing links them explicitly). The same flags apply in every mode of the platform
set (release, san, cov and fuzz are all `linux_*`; `selftest/mutate.sh` and the new fixtures exercise release and san);
there is no other platform. It is opt-in per target: a library without `system_libs = ["X11"]` gets no X flag, so
calling an X symbol fails at link time (`undefined symbol: XOpenDisplay`; canary step in `selftest/mutate.sh`). The
policy rules are the pthread ones: the module's policy table repeats `system_libs = ["X11"]` and lists every X symbol it
references in `allow` (X symbols are not in the glibc export list), e.g. `allow = ["XOpenDisplay", "XCloseDisplay"]`.
The headers `X11/Xlib.h`, `X11/Xutil.h`, `X11/keysym.h`, `X11/keysymdef.h`, `X11/XKBlib.h`, `X11/X.h`, `X11/Xdefs.h`,
`X11/Xfuncproto.h`, `X11/Xosdefs.h` and `X11/extensions/{XKB,XKBstr}.h` are in the sysroot; any other X header is not.
libX11 allocates internally (it calls malloc): the product rules (S2, no `malloc` outside the arena module) apply to
product code only, never to a sysroot library, so a product's code must not call `malloc` for X either, and X objects
(`Display *`, `XImage`) are owned by the library.

### Module kinds (#483, G2)
With a scope file (role `scopes`, `products/<p>/scopes.toml`, docs/scopes.md), every target gets the kind of its package. The
kind limits what the target may reference, whether it may hold writable data, and who may reach it. It adds findings to
those of the policy and removes none; without the file (`null`) nothing below applies.

| Kind | Packages | May reference from the C library | Writable data | May be reached by |
|---|---|---|---|---|
| `module` | a `[[subsystem]]` or `[[system_part]]` table | the pure set only | none | the host core; a system part also by the modules of its own system |
| `generic_module` | a `[[generic_module]]` table | the pure set only | none | the host core and the modules of any system (they instance it) |
| `library` | a `[[library]]` table | the pure set only | none | anyone; a `host_only` one only by the host core, drivers and other `host_only` libraries |
| `data` | `[kinds] data` (catalogs, the contract header) | the pure set only | none | anyone |
| `driver` | a `[[driver]]` table | what its policy table allows | as its policy says | the host core and other drivers |
| `host_core` | a `[[host_core]]` table | what its policy table allows | as its policy says | nothing in the product |

* **The pure set** is `pure_set` in `native/src/symbols_kinds.c`, one table of the gate: the `memcpy` family (`memcpy`,
  `memmove`, `memset`, `memcmp` and `bcmp`, which clang emits for `memcmp(...) == 0`), `memchr`, and the read-only string
  functions that scan to a NUL (`strlen`, `strnlen`, `strcmp`, `strncmp`, `strchr`, `strrchr`, `strstr`, `strspn`,
  `strcspn`, `strpbrk`): no allocation, no stdio, no errno, no locale. A symbol that a direct product dep defines is no
  import.
* **Systems and generic modules** (#483; each answer is one function of `native/src/symbols_kind_rules.c`).
  `system-reaches-other-system` (`dep`): a target of one system (a subsystem or a system part) has a direct dep on a
  package of another system, its declaration, foreign catalog and shared code included; only the application (the host
  core) wires systems together (`system_may_reach`). A generic module (`[[generic_module]]`, docs/scopes.md) belongs to no
  system: `generic-module-reaches-outside` (`dep`) is a direct dep of one on anything but a library, a `data` package
  outside systems and generic modules, a package of its own, or the catalog package of another generic module: a system,
  a driver (that one is `driver-reached-from-module`), the host core, or the inside of another generic module
  (`generic_may_reach`). An event contract every generic module uses is a `[[library]]` package of the scope file.
* **Findings.** `module-imports-outside-allowlist` (`unit`, `symbol`, `scope_kind`): a `module`, `library` or `data` target
  references anything else, whatever `allow` and `deny_exempt` say. `module-has-state` and `library-has-state` (`unit`,
  `symbol`): a `module`, or a `library` or `data` target, defines a writable object (data, bss or thread-local), whatever
  `allow_mutable_data` says. `module-called-directly` (`symbol`, `module`): a target that is not the host core references a
  symbol a `module` target defines, but a system part of its own system. `driver-reached-from-module` (`dep`): a `module`, `library` or `data` target has a direct
  dep on a driver. `host-only-reached` (`dep`): a `module`, `data` or other `library` target has a direct dep on a
  `host_only` library. `sim-only-reached` (`dep`): any target with a kind has a direct dep on a `sim_only` package. `test-only-reached`
  (`dep`, the fixture): a product target (any target with a unit but `c_test`, `c_fuzz`, `c_sim` and fixture libraries; with a
  kind or not, `sim_only` packages included, and with no scope file too) reaches a fixture library through any path of deps:
  directly, or through `sim_only`, unscoped or trusted libraries. A product target may not depend on a test-only library. A
  header-only library (no unit) is walked through but not reported itself; a product that reaches a fixture through it is.
* **Exempt** (from the rules above; `test-only-reached` names its own exemptions): `c_test`, `c_fuzz` and `c_sim` targets; fixture libraries (a `c_library` whose sources all lie under a `tests/`
  directory, such as a test kit or a bench); `sim_only` packages; trusted libraries; and targets whose package has no
  scope (`scopes` reports those). An exempt target may reach any package: a module's test may use a `host_only` test kit.
* **The file's defects** are internal errors (exit 2), as in `scopes`, plus those of `[kinds]`: a pattern that matches no
  package, `data` on a driver or the host core, `host_only` on a package that is not a library, a package in two lists; those of
  `[[generic_module]]` are `scopes`'s.
* All but `test-only-reached` are baselinable (docs/baselines.md). Cases: the `symbols-kinds-*` cases of the symbols stream.

### Exports policy (T033, R003 G7, backlog B32)
`exports` is the gate-owned allowed set of **defined external symbols** of a module, all units together (a test or
binary lists `main`). Nothing in the product can change it: the policy file is gate-owned like `allow`.
* **No levels** (#31). Every module the policy lists is held to its list, unless its kind is `c_test` (a
  test is held to a list it has). A `c_fuzz` target without a list is held to `["LLVMFuzzerTestOneInput"]` (#449). A defined symbol outside the list is an `unexpected-export`, a
  missing list is `exports-missing`; both are errors, so no product module can pass without a list.
* **Mutable objects.** The scanner reads the nm class of each defined external symbol and writes the unit key `mutable`:
  the objects in writable storage (classes `D B G S C`: data, bss, small data, common; thread-local data is among them).
  `const` data (`R`) and code (`T`) are not. The objects are position independent, so a `const` table of addresses
  sits in `.data.rel.ro` and nm calls it `D`; a second `llvm-nm --format=sysv` listing names the section, and symbols in
  `.data.rel.ro*` (read-only after relocation) are dropped from `mutable`. That second listing can only remove names, so
  output the scanner cannot parse reports more, never less. The selftest pins both on the real toolchain (`x_const`
  lists a `const char *const` table and is only `unexpected-export`). A listed symbol that is mutable is still
  `mutable-global-export`: the list says a name may exist, never that it may be writable. A `const` table that is not
  listed is only `unexpected-export`. The reader requires `mutable` in every product facts file (gate-owned third-party
  facts, which are never checked, may omit it).
* **Where the check is armed.** Everywhere: a table with no keys is checked like any other. `rigor grade` hands the
  symbols gate the policy whole (T055), so it checks as `rigor facts` does. A table that still carries the obsolete
  `level` key, whatever its value, is `policy-level-key` (an error) and lifts nothing; `applicability` reports the
  same table as `level-key-obsolete` (docs/profiles.md). The canary `exports-missing-l3` (named before #31) pins the
  missing list end to end.
* **Generating the first list.** Build the product's facts as `rigor grade` does (`<name>_facts` in the release
  platform) and print what each module defines; review the output against the module's public header before pasting it:
  ```sh
  jq -r '"\(.label) exports = \([.units[].defined[]] | unique | tojson)"' FACTS_DIR/*.json
  ```
  A symbol a library defines that none of its `headers` mentions is exported but undeclared: remove the export
  (make it `static`) or declare it. Test and binary modules only need `main` plus their own shared test-kit helpers.
  annas-c's lists were generated this way in T033 (its test-kit helpers `kit_*`, `ak_*`, `kf_*` are exported by the
  shared test sources and are listed per test; no library exports an undeclared symbol).

### Static data facts, `allow_mutable_data` and the RAM budget (T089, P002 G26)
Products with a static-memory rule (`Mivr/business-apps`) need to see state that has no external symbol: a
`static int counter;` inside a function of a library is invisible to `exports` and `mutable` (external objects only).
* **Facts.** Every unit of a product facts file carries `data` (required: a product facts file without it is exit 2;
  gate-owned third-party facts may omit it, and then count as 0 bytes and are listed as `unmeasured` in the metadata):
  `"data":[{"name":"f.counter","size":4,"section":"bss","local":true}]`, one entry per defined object, external and local,
  sorted. The scanner reads `llvm-nm --defined-only --format=sysv` (all symbols, no `-g`; the Size column is
  hex) and keeps the symbols whose Type is `OBJECT` or `TLS`. `section` is the **class of the section name**, not the nm
  letter (which cannot tell `.data.rel.ro` from `.data`, nor `.tbss` from `.bss`): `ro` for `.rodata*`, `.lrodata*`
  and `.data.rel.ro*`; `data` for `.data*`, `.sdata*`, `.ldata*`; `bss` for `.bss*`, `.sbss*`, `.lbss*` and common;
  `tls` for `.tdata*`, `.tbss*` (and any `TLS` symbol). Objects in other sections (`.init_array`, `.eh_frame`, notes,
  code) are not data. `local` is true for a `static` (lowercase nm class). The existing `mutable` field is unchanged.
* **Policy.** `allow_mutable_data = true` in a module table (default false; any other value is exit 2). A target that is
  not allowed and defines any `data`, `bss` or `tls` object gets `mutable-data` (error) with `target`, `unit`, `symbol`,
  `size`, `section` and `local`. `c_test` and `c_fuzz` targets are exempt (their state is the test's). A testkit
  **library** is not exempt: nothing marks a library as test-only except the product's own words, so a product that wants
  mutable test helpers writes `allow_mutable_data = true` for that module, a gate-owned line that is reviewed. Compiler-generated
  symbols: none are excluded. The facts are built in the release mode, where the compiler adds no program-state symbols
  of its own (coverage counters and sanitizer shadow only exist in the `san` and coverage modes, which these facts never
  see); private `.L` labels are not in the symbol table. An exclusion list will be added by measurement, never by guess.
  A module with an external writable object gets both `mutable-global-export` and `mutable-data`.
* **RAM budget.** For every `c_binary` (never libraries, tests or fuzzers) the gate sums `size` of `data`, `bss` and
  `tls` objects over every unit it links: the binary's own, and those of every library reachable through `deps`;
  product code and trusted third-party code are reported separately in the `symbols` result,
  `metadata.ram[<binary>] = {"product":N,"third_party":M,"total":N+M,"unmeasured":[...]}`. Read-only data is not RAM.
  `products/<p>/ram-budget.toml` (gate-owned, next to `policy.toml`) holds
  `[binary."//x:y"]` with `max_bytes = N`; a total above N is `ram-over-budget` (bytes, max_bytes), a binary the file does
  not list is `ram-unbudgeted`. The judge reads the file only from its role `ram_budget`, and `null` there means the product has
  none and nothing is checked; a manifest without the role is exit 2 (#432). Third-party facts carry `data` too, so trusted libraries'
  writable data is in `third_party`; a library whose facts have no `data` is listed as `unmeasured`.
  `rigor ratchet` governs the file: spec `[binary."*".max_bytes] direction = "down"` (a `*` path part matches any table name)
  compares the flattened keys `binary."//x:y".max_bytes`; a raise needs a `ratchet` approval scoped
  `ram-budget.toml:binary."//x:y".max_bytes`.
  Canaries: `mutable-data-static-local` and `ram-over-budget`; `mutable-data-allowed` is not needed, because `control`
  (library modules with no writable data, so green on the real toolchain) and `ram-over-budget` (its module has
  `allow_mutable_data = true` and only the budget fails) cover both sides.

## Modes: `<name>_facts_san`, `_facts_msan`, `_facts_tsan` and `rigor facts --modes` (T023, T138)
The semantic scan reads the **release** compile, but the `san` tests run the `san` compile. Code that exists in
one of them only (`#if __has_feature(address_sanitizer)`, `__has_feature(undefined_behavior_sanitizer)`, a macro
from a product header that tests either) is invisible to a release-only scan. So every `c_library`, `c_binary`,
`c_test` and `c_fuzz` also has `<name>_facts_san` (`target_compatible_with = toolchains//:san`; rule type `c_san_facts`, the same implementation, named so that `kind(c_facts, //...)`, what `rigor grade` builds in release, does not pick it up): the same rule,
the same scanner, the compile command of the `san` build, cached like the release facts. A `c_fuzz` reads a
`<name>__facts_unit` twin that now builds in release and san. Both `_facts` and `_facts_san` have a `[calls]`
sub-target, `calls.json`: the functions the preprocessed text calls, per unit (`rigor-scan facts_modes`;
an identifier followed by `(` in product text, keywords excluded; a declaration counts, so a function that exists
in one mode only is found).

T138: every one of those targets also has a `<name>_facts_msan` (`c_msan_facts`, `toolchains//:msan`) and a
`<name>_facts_tsan` (`c_tsan_facts`, `toolchains//:tsan`), the same rule and scanner on the compile of that mode, so code under
`__has_feature(memory_sanitizer)`, `__has_feature(thread_sanitizer)` or `__SANITIZE_*__` is compared exactly like the san
facts. The gate compares release with each mode in turn (`only_in` is `release`, `san`, `msan` or `tsan`). The comparison is on
the preprocessed text of each mode, so a product macro that wraps `__has_feature` (canaries `mode-divergent`,
`msan-guarded-code`) is seen in every mode: the macro is already expanded. A target whose link closure has a sysroot library
beyond libc and pthread has no msan twin and is left out of the msan comparison. What is still not seen: a difference that
changes no watched item (a different constant in one branch, no call, pragma, attribute or reserved identifier in it).

`rigor facts --modes RELEASE_DIR SAN_DIR [--out F]` compares two directories; the gate `mode-divergence` compares release with
each other mode. Each directory holds, per target,
`<name>.json` (the facts file) and `<name>.calls.json`. For every unit, each semantic item present in one
mode and not in the other is a finding `mode-divergent-code` with `target`, `unit`, `only_in` (`release`|`san`),
`item_kind` (`pragma`, `attribute`, `line-directive`, `identifier` (asm, builtins, `#define`/`#undef` of reserved
names, denied identifiers charged through toolchain code), `call`), `item`, `file`, `line`. The line is part of the
item. Symbol facts (`defined`/`weak`/`undefined`) are never compared: the sanitizer runtime legitimately changes them.
Comments do not survive preprocessing in either mode, so they cannot differ.

**The legitimate difference, and why there is no knob.** The gate's own sealed flags differ between the modes
(`-O1 -fsanitize=...` against `-O2`), and so do the macros they define and what toolchain headers do with them.
All of that is `<built-in>`, `<command line>` or text under the toolchain's header roots, which the scanner never
treats as product text. Anything the product itself writes (in a `.c`, in its own header, through its own macro) that
differs is a finding; there is no policy entry that allows it. A sanitizer-conditional product line is
the way R001 R5 hid things, and a production build has no use for one.

Fail closed (exit 2, never a pass): a directory that is empty, missing or holds anything but regular `*.json`; a facts
file or calls file that is malformed or has another schema; a facts file without its `.calls.json` (or the reverse); a
calls file whose label differs from its facts; a target or a unit in one mode only (a module with no `san` twin).
Gate-owned `c_third_party` facts are skipped in both directories.

What this toolchain does and does not make differ (measured): `__has_feature(address_sanitizer)` and
`__has_feature(undefined_behavior_sanitizer)` differ (found). `__SANITIZE_ADDRESS__` is a GCC macro that the pinned
clang 19 does not define under `-fsanitize=address`, so code under it is dead in both modes (not a divergence).
`NDEBUG` is defined in neither mode and both modes optimise (`__OPTIMIZE__` is defined at `-O1` and `-O2`), so
code under `#ifndef NDEBUG` or `#ifdef __OPTIMIZE__` is the same text in both (and visible to the release scan).

### `gate//rt:require` (T128)
The one gate library besides `ctest` and the third-party libraries that a product `c_library`, `c_binary` or `c_test`
may list in `deps` (and a `c_library` in `exported_deps`). Every gate matches the label `gate//rt:require` exactly; the
scanners write a label so only when the target is in the cell the gate's rule resolved its own targets to (`--gate-cell`, #317), so a product package `//rt:require` is a product module like any other (canary
`rt-require-spoof`). `buckfiles` accepts exactly that label, `symbols` and `layering`
treat it as gate code (no facts needed, no policy entry, never a module), `structure` needs no facts for it, and the
semantic scan accepts the `__builtin_trap` that sits in `rt/require.h` in a unit of a target that depends on it, with no
`allow_builtins`, **only when the scanner's `gate` flag says the compiler read the file from the gate's own tree**: a
product's own `rt/require.h` with a trap in it, next to the dependency, is `forbidden-builtin` (T131). A `__builtin_trap`
anywhere else is judged as before. `rigor_require` is a reserved name (`reserved-identifier`). `rigor guards` counts
the call sites and judges the declared guard budget. See docs/require.md.

## 3. `rigor buckfiles --root DIR [--allowed-labels F] [--allowed-test-labels F] [--out F]` (gate `buckfiles`)
Each `BUCK` is parsed (never executed) by the gate's own reader of the Starlark subset (`native/src/buckfiles_*.c`).
Allowed: `load("@gate//rules:c.bzl", ...)` naming only `c_library`, `c_binary`, `c_test`, `c_fuzz`, `c_sim`, `c_catalog`,
`c_embed`, `c_enum`, `c_android_so`, `c_apk` and `c_wasm`, and top-level calls to those with keyword arguments whose values
are literals. Each macro has its own keywords (`known_words` in `native/src/buckfiles_rules.c`): `c_binary` takes `name`,
`srcs`, `headers`, `deps` and `visibility`; `c_library` also `system_libs` and `exported_deps` (T110, a `deps`-like list);
`c_test` also `threads`; `c_fuzz` also `corpus` and `runs`; `c_sim` also `seeds`, `run_ms` and `shards`; `c_embed` (T112)
`name`, `visibility`, `src`, `symbol`, `max_bytes` and `nul` (docs/grade.md, "`c_embed`"); `c_enum` those of
[conv.md](conv.md); `c_catalog` `name`, `visibility`, `deps`, `pots`, `po`, `langs`, `source_lang`, `symbol`, `runtime` and
`names`; `c_android_so` and `c_apk` those of [products.md](products.md); `c_wasm` those of [toolchain.md](toolchain.md). A value is a string or a
list of strings, except where a keyword takes an integer, a boolean or a dict literal (`value_rules` in
`native/src/buckfiles_values.c`). The one call allowed in a value is the package-local source glob, for `srcs` and `headers` of
`c_library`, `c_binary` and `c_test`: `glob(["src/<pattern>.c", ...])` (or `.h`) with each pattern a name or one `*` in a name, alone
or added to a non-empty list of strings (`headers = ["core.h"] + glob(["src/*.h"])`). Rules: `bad-load`, `extra-load` (a second `load`), `bad-call` (`native.`, other rules, wrappers),
`bad-argument` (positional, `**`, unknown keyword, non-literal value, a `deps` entry that is not a same-cell label `:name` or `//pkg:name` (why=`dep`: no cell prefix, so no raw rules or prelude targets; the macros add `gate//ctest:ctest` themselves), any other `glob`, `select`, any other concatenation,
f-strings), `bad-statement` (assignment, `def`, `if`, `for`, import, bare expression), `parse-error`
(also non-UTF-8 and NUL), `forbidden-file` (any file Buck2 could read as configuration: `*.bzl`, `*.bxl`,
`BUCK.*` such as `BUCK.v2` which wins over `BUCK`, `TARGETS*`, `PACKAGE*`, `.buckconfig*`, `.buckroot`,
`.buckignore`, `.buckjavaversion`, `buck`/`Buck` spellings, and any file under a directory whose name starts with
`.buckconfig`, such as `.buckconfig.d/x`, #407), `symlink` (any symlink anywhere).

## Builtins (T014)
The symbol deny list and `-Wframe-larger-than` are keyed on symbols and static frames; a compiler builtin
has neither (`__builtin_alloca` is a stack adjustment, `__builtin_setjmp`/`__builtin_longjmp` are
intrinsics, `__builtin_frame_address` reads a register). Enumerating the dangerous ones fails open, so
builtins are **default-deny**: every identifier of a builtin family is a fact, and only the allowlist passes.

**Measurement.** Builtins without a family prefix were found by asking the pinned clang (19.1.7,
`--target=x86_64-unknown-linux-gnu -std=c17`, also with `-march=sapphirerapids`, `-march=znver4` plus AMD
extensions, and `-std=gnu17`) `__has_builtin(X)` for every identifier string in the `clang-19` binary
(1 109 175 candidates, a genrule on RE). 3 134 are builtins: 2 543 `__builtin_*`, 107 `__sync_*`, 30
`__atomic_*`, 24 `__scoped_atomic_*`, 17 `__c11_atomic_*`, 13 `__opencl_atomic_*`, 12 `__hip_atomic_*`,
and 388 others. Of those: C library functions (`memcpy`, `setjmp`, `abort`, the math functions, ...) are
calls that keep their symbol, so the `symbols` gate judges them (`alloca` is only a builtin in GNU mode,
but is banned by name anyway); `va_start`/`va_end`/`va_copy` are the `<stdarg.h>` names;
`__is_target_*`, `__is_destructible` and similar are compile-time queries; `_Block_object_*`, `__sinpi`,
`savectx` and the like are calls to symbols glibc does not have (`undeclared-symbol`). What is left has
no symbol and is watched by name: `__rdtsc`, `_mm_clflush`, `_mm_getcsr`, `_mm_setcsr`, `_mm_lfence`,
`_mm_mfence`, `_mm_sfence`, `_mm_pause`, `_mm_prefetch`, `__arithmetic_fence`, `__xray_customevent`,
`__xray_typedevent`. A toolchain bump must repeat the measurement.

**Allowlist** (gate-owned, the same for every module). Measured: annas-c
`main` (all 123 units, including the ones its `product.toml` layout does not yet include) and the ctest
runtime expand to `__builtin_va_start`, `__builtin_va_arg`, `__builtin_va_end` (app/tests/parse_err_test.c, a test
target) and to nothing else of a builtin family. Since #39 those three are no longer allowed outside test targets.
| Builtin | Why it is allowed |
|---|---|
| `__builtin_offsetof` | what `<stddef.h>` `offsetof` expands to; a compile-time constant |
| `__builtin_add_overflow`, `__builtin_sub_overflow`, `__builtin_mul_overflow` | checked arithmetic (C23 `ckd_add`/`ckd_sub`/`ckd_mul`), the tool the C rules want for size computations; pure, no memory access beyond the result pointer |

**Variable arguments (UB-25, #39).** `__builtin_va_start`, `__builtin_va_arg`, `__builtin_va_end` and
`__builtin_va_copy` are `forbidden-builtin` in every target except `c_test` and `c_fuzz` (decided from the facts
file's `kind`, not from a name). The `structure` gate adds `variadic-definition` (an error):
a function the product defines whose canonical type has an ellipsis (`int ( char * , ... )`); test and fuzz
targets are not graded by `structure`, so they may keep variadic helpers. Calls to variadic libc functions stay
governed by the `symbols` allow-list.

`__builtin_expect` is **not** allowed: nothing measured needs it. Measured but not needed by annas-c, and so
denied until a product needs them: `<math.h>` (`HUGE_VAL`, `NAN`, `INFINITY`, `isnan`, `isinf`, `signbit`
expand to `__builtin_huge_val`, `__builtin_nanf`, `__builtin_inff`, `__builtin_isnan`, ...), glibc's
`tolower`/`toupper` at `-O2` (`__builtin_constant_p`), `<stdatomic.h>` (`__c11_atomic_*`; it stays out: it expands to the forbidden `__c11_atomic_*` family, and the two guarded `__atomic_load_n`/`__atomic_store_n` builtins cover the lock-free flag need of a module that owns threads, opt-in per module via `allow_builtins`; their memory-order argument is not checked by the gate, review it).

**Every spelling that reaches a builtin**, and what covers it (red fixtures in `selftest/product_checks.sh`
step "builtins ..."):
* a macro, token pasting (`CAT(__builtin_, alloca)`), a line splice inside the name: the scan reads the
  preprocessed text, so the use appears under its final spelling at the line of the use (reds `b_paste`,
  `b_hidden`).
* `__has_builtin(X)` only asks; outside `#if` it expands to `1`/`0` and the name is gone. It cannot call
  anything, so it is not a fact.
* `#pragma push_macro`/`pop_macro` (also through `_Pragma`) are consumed by the preprocessor and do not
  appear in `-E -dD` text (measured), so they are not `pragma` findings; they only save and restore macro
  definitions, and whatever builtin the final expansion names is in the text and is found. Changing a
  macro needs a `#define`/`#undef`, which is in the text.
* `_Pragma(...)` that survives preprocessing is a `#pragma` line (`pragma`); `_Pragma` itself left over is
  `pragma-operator`. A pragma cannot name a builtin into code.
* `__attribute__((cleanup(f)))`: `f` is an identifier of product text, so a builtin named there is a fact,
  and a toolchain function named there is charged as below.
* builtins pulled in through system headers: a **macro** from a toolchain header (`alloca`, `offsetof`,
  `va_start`, `atomic_fetch_add`, ...) expands at the product's line, so the builtin is a fact there. A
  **function** defined in a toolchain header (`static inline`, `extern inline`) runs builtins or inline asm
  from text that is skipped: the scanner keeps, for every function defined (and object
  initialised) in toolchain text, the identifiers of its body, and a product identifier that names one is
  charged with every watched identifier the body reaches, transitively (`<sys/io.h>` `inb` is `inline-asm`
  at the call, red `b_io`; `_rdrand32_step` is `__builtin_ia32_rdrand32_step`; `__get_cpuid` is `__asm`).
  Header-declared builtins with plain names (`_mm_lfence`, `__rdtsc`) are watched by name. Fail closed:
  when the toolchain text stops having the shapes real headers have (a `}` that closes nothing, a
  definition whose name cannot be read, a body still open when product text resumes, file-scope `asm`),
  every watched identifier of toolchain text from there on is reported where it is. All 123 annas-c units,
  ctest and a 65 878-line unit including 47 glibc/clang headers with `_GNU_SOURCE` and `<x86intrin.h>`
  parse without that happening and with nothing charged.
* product macros that rewrite a toolchain header: a product macro expanded inside toolchain text puts
  product tokens at a toolchain location, which is skipped. `reserved-macro` stops it for the names
  toolchain headers use for their internals (all reserved: `__THROW`, `__inline`, parameter names like
  `__port`), for keywords, for every macro the toolchain defines (`NULL`, `stdin`, `assert`, `EOF`,
  ...) and (#325) for every name its text declares (`uint16_t`, `memcpy`), and (#332) for every name its source file uses
  when the macro is defined before the header is entered (`#define memcpy my_copy` before `<string.h>`; read from the
  header's file, an input of the facts action, since the unit's text is already renamed) and every name with a reserved
  prefix of a vendored library, and (#340) for every name the header's text builds by token pasting (read from a second
  preprocessor run of the unit with the product's macros inert); `block-scope-include` stops toolchain text from becoming statements of a product
  function. Sweep (2026-11-30, local clang 22 with the host's glibc, `clang -E -dD`, origin/main's scanner against this
  one): 968 Simple units and 160 repository units, 1038 of them with a product `#define` live when a toolchain header
  is entered, no new fact. Not swept: 9 Simple units that include mbedTLS (no local copy of its headers; the product
  macros live there are include guards, `RS256_H` and `LIB_FMT_HMAC_HMAC_H`) and 3 that include a generated header.
  annas-c defines only `_GNU_SOURCE` and `_POSIX_C_SOURCE`.
  #340 sweep (2026-11-30, same compiler and glibc, the gate's flags of each mode, mbedTLS 3.6.7's headers from its pinned
  release, `clang -E -dD` and the second run, origin/main's scanner against this one): 1247 to 1249 units in each of
  release, san, msan and tsan (1085 to 1087 Simple units, 11 of them entering mbedTLS headers, and 162 repository units),
  1171 to 1173 with a second run, every second run accepted by the compiler, no new fact and no fact that only the second run gives. Not
  swept: 3 Simple units that include a generated header.

**Compiler-side guard** (`rules/c.bzl`, sealed flags): `-D__builtin_alloca(...)=__builtin_alloca(c_rigor_gate_bans___builtin_alloca)`
and the same for `__builtin_alloca_uninitialized`, `__builtin_alloca_with_align`,
`__builtin_alloca_with_align_uninitialized`, `__builtin_frame_address`, `__builtin_return_address`: a call
is a compile error (`use of undeclared identifier 'c_rigor_gate_bans_...'`). It is function-like and
self-referential, so toolchain macros that merely mention the builtin are unaffected and the preprocessed
text still names the builtin. `#pragma clang poison` was not used: poisoning makes glibc's `<alloca.h>`
(pulled in by `<stdlib.h>` under `_GNU_SOURCE`/`_DEFAULT_SOURCE`) an error, and a forced-include header
would need a file outside T014's paths. `#undef` defeats the guard; that is `reserved-macro`, and the
use is still `banned-builtin` (reds `b_alloca`, `b_paste`, `b_frame`). The selftest builds a 47-header
unit, `examples/hello`, ctest and an annas-c-like green in release, san, cov and fuzz with the guard.

## Line markers
The compiler writes flag 1 (enter include) and flag 2 (return) markers itself; the only flag-less markers it
writes are the first one of the text and forward resynchronisations in the same file. The GNU form
`# N "file" 1` in source is refused by the sealed flags (`-Wgnu-line-marker` under `-Wpedantic -Werror`; selftest
step "the GNU line-marker form ... does not compile"), so a product cannot forge a flag. Standard `#line`
(also spliced) always produces a flag-less marker and is reported.

Defence in depth (#324): the warning flag is not all that stands between a product and a gate path. In `clang -E` text a
forged `# 1 "<gate path>" 1` reads exactly like the compiler's own entry (and clang's `-H` include trace follows it too;
its dependency file does not, but it is a set, so a forged marker naming a header the unit really includes would pass it).
So the check reads the real files instead: the structure scanner (which runs the
module's exact compile command and reads every file the compiler read outside the toolchain) refuses the unit
(`ScanError`, the structure build fails) when one holds a GNU line marker directive, found
after translation phases 1 to 3 (trigraphs, splices, comments; also `%:` and `??=`, a marker
inside `#if 0` too). It reads white space as clang does, which is wider than C (#327): a leading byte order mark, a NUL
byte and the Unicode spaces, also written as a universal character name, each of which clang accepts with a warning
only. It opens no comment where clang reads a header name (`#include`, `#embed`, `#pragma GCC dependency`,
`__has_include`, `__has_embed`) or raw text (`#error`, `#warning`). Only the compiler writes such a marker, into its own output. The fact scanner still follows the
markers of its input (it has no other trace); a unit that holds a forged one fails the grade at the structure step.

**Every build mode (#331).** The release compile is not the only one the fact scanner reads: it reads the `clang -E` text
of the san, msan, tsan and android compiles too, and a product header that only one of them includes
(`#if __has_feature(memory_sanitizer)` / `#include "evil.h"`) is a file the release compile never opens. So the refusal
does not depend on the mode: the structure scanner's join action (the `--declared` files
`rules/structure.bzl` hands it) reads every source and header the module declares (`srcs`, and `headers` of
`rules/structure.bzl`, which are the library's `headers`), whatever the release compile opens, and a hit fails the module's
structure target (`structure-build-failed`). A header-only module has no compile and no structure target: the grading
driver reads each header it declares from the grading tree, and a hit is the
error `refused-source` of the `structure` gate (`module`, `file`, `line`, `check`: the rule's name). The rules both apply
are the rules over real product text: `line-marker`, `unicode-directive` of #334, `include-variant` of #353 and `parent-segment` of #618 (`native/scan/directives.c`). Cost: one more lex of each declared file per module.
Canaries: `line-marker-mode-header` (red: `structure`; the sealed flag is the second defence, so the msan compile fails
too) and `line-marker-mode-header-green`. Not shown: that a generated
source, whose generator runs in a mode the gate does not scan, is free of markers (a generator is product code and is
graded as such).

**One lexer (#330).** That reading is the gate's only lexer of C source text: `native/scan/lexer.c` (phases 1 to 3 as clang 22 does them). Every reader of directive text uses it: the line-marker refusal, the guards and names
of the gate's own headers (read with the same white space, `%:`, `??=`, splices and comments as the compile), the structure
scanner's wrapper test and the decoupling scans. A block comment that never ends is an error there, as for clang. It reads
what clang's compile honours (`-fsyntax-only`: the macros it defines, the file a later line is in, what `-H` enters). `clang -E` is no
such oracle: it leaves a directive after a Unicode space or a universal character name unprocessed, as text, while the
compile honours it (measured with clang 19, 21 and 22). So in the `-E` text the fact scanner reads a `#define`, `#undef`
or `#pragma` line by the source rule (also after such white space or `%:`), and follows a line marker only as clang
writes its own (`# N "file" flags` at the start of the line): a wider reading would follow one the compiler did not
write.

**Where a word ends (#339).** The lexer's two word tests, whether `__has_include`, `__has_include_next` or `__has_embed`
starts a word and whether the name `error` or `warning` of a directive has ended, use the set of characters that continue
an identifier in clang's C17 mode: ASCII letters, digits, `_`, `$` and the ranges of C11 Annex D.1
(`native/scan/identifier_chars.c`). So `x́__has_include(<a/*b>)`, with U+0301, U+200D or U+1F600 after the `x`, is one
identifier and its `/*` opens a comment, and `#erroŕ` is no `#error` directive, as with clang 18
(`native/tests/cases/scan/identifier-end.cases`). clang 18 also continues an identifier with a character outside these
ranges that is not ASCII and not white space (U+00D7, U+2E2F), with no diagnostic in a directive; the lexer does not.

**Its cost (#335).** The lexer costs time linear in the length of its text, also on one long logical line: it keeps what
it knows of the line read so far (one deterministic automaton of whether it is `#error` or `#warning` text and whether
a `<` after it starts a header name, built as lines reach its states, fewer than 2 000) instead of searching the
line again at each `<`, which is quadratic in one long line of `a<a<...`.

**Directives after Unicode white space (#334).** The reading of the `-E` text above is not enough. A directive whose start
holds a Unicode space or a universal character name is honoured by the compile and not by `clang -E`, so the text the fact
scanner reads is not what was compiled. Measured with clang 19, 21 and 22, `-std=c17`, `-E -P` against `-fsyntax-only`,
for a no-break space, an ideographic space, U+180E, `\u00A0`, `\U000000A0`, `\N{NO-BREAK SPACE}` and `\u{a0}`:

| Where (`␣`) | `clang -E` | the compile |
|---|---|---|
| `␣#include "x.h"` | the line as text, `x.h` never entered; exit 0 | enters `x.h` |
| `␣#define V 7`, `␣#define TWICE(x) ...` | the line as text, `V` not expanded; exit 0 | defined and expanded |
| `␣#undef V` | the line as text, `V` still expanded; exit 0 | undefined |
| `#␣include`, `#␣define`, `#␣undef` | error `invalid preprocessing directive`; exit 1 | honoured |
| `#include␣"x.h"`, `#define␣V`, `#undef␣V` | error (`expected "FILENAME"`, `macro name must be an identifier`); exit 1 | honoured |

So a file included as in the first row can hold inline assembly, `_Pragma`, builtins or macros the fact scanner never
reads, and the uses of a macro defined as in the second reach the facts unexpanded. A space, a tab, a form feed, a
vertical tab and `%:` are read alike by both. The sealed `-Wunicode-whitespace` and
`-Wdelimited-escape-sequence-extension` under `-Werror` stop these spellings in a compile, but a
`#pragma clang diagnostic ignored` turns them off (reported only as `pragma`), so they are not all that stands there.
The rule `unicode-directive` refuses a logical line that is a directive (`#` or `%:`, after
optional white space) whose start, up to the end of its name and the white space after it, holds anything but an ASCII
space, tab, form feed or vertical tab: a Unicode space (also U+180E, which clang still skips), a universal character name in any spelling, a NUL byte. It reads the real text with the one lexer
(trigraphs, splices, comments), so it reaches every file the release compile read, every declared
file and the headers of a header-only module, as `line-marker` does ("Every build mode" above), and a directive in a
skipped `#if 0` group is refused too (fail closed).
A refusal is `<file>:<line>: a directive after Unicode white space or a universal character name ...; the scan refuses it
(unicode-directive)`, or `refused-source` with `check` `unicode-directive`. Cost: one more regular expression per logical
line. Canaries: `unicode-directive-mode-header` (red: `structure`; the sealed flag is the second defence, so the msan
compile fails too) and `unicode-directive-mode-header-green` (a form feed, a tab and a vertical tab: PASS).
Not shown: that clang has no other spelling on which `-E` and the compile disagree; check the table above with
a new clang.

**`#import` and `#include_next` (#353).** Both enter the named header in `clang -E` and in the compile alike, but the
decoupling scan reads only `#include`, so the edge would not be judged. The scanner refuses a directive named `import` or
`include_next` in a product file (rule `include-variant`, `native/scan/directives.c`, and the same rule in the reading of a
header-only module's headers), wherever `unicode-directive` reaches, also spelled `%:`, spliced or after a comment. The
sealed `-Wpedantic` is the second defence. Canaries: `include-variant-mode-header` (red) and
`include-variant-mode-header-green`.

**`..` path segments (#618).** The scanner refuses a `..` path segment in any preprocessing directive of a product file
(rule `parent-segment`, `native/scan/directives.c`, and the same rule in the reading of a header-only module's headers,
`native/src/clex_refusals.c`), wherever `include-variant` reaches: `#include "../x.h"`, `#include <a/../b.h>`,
`#if __has_include("../../y/z.h")`, and a `#define` whose text later becomes such an operand. Which file such an operand
names depends on the directories around the product, not on its own tree, and the gate does not fix those directories. A
segment is `..` between characters that cannot be part of a file name, with a `/` on at least one side: `a..b`, `...`
(a variadic macro) and a `..` in a comment are not refused. A product names its headers from a package root, so no
product needs one. An operand built by a macro from pieces that are each free of `..` is not a single text to look
at; `macro-shape` refuses the macros that would build it (a product `#define` has no `#` or `##` and is not only
punctuators, so `#define DOT .` is refused). Cases: the `refusals`
probe of `scan/probe.cases` and the judge case `struct-header-parent-segment`. Canaries: `parent-segment` (red) and
`parent-segment-green`.

## Known limits
* A product directory named like the gate's third-party tree (`x/art/gate/third_party/`) is not exempt: the vendor marker
  matches only at the start of the output-tree path, and an unrecognised layout is product code (T133, canary `vendor-path-spoof`).
* A `#line N` that only moves forward in the same file is indistinguishable from the compiler's own
  resynchronisation and is not reported (it only changes the line numbers of later findings; it cannot
  rename the file). Backward moves and renames are reported.
* Facts are release-only. Code under `#ifdef __SANITIZE_ADDRESS__` or `__has_feature(...sanitizer)` is
  not in the release text; those spellings stay forbidden by T002's line patterns, and a red-team case
  should try to rebuild them through macros.
* The scan sees what the compiler sees: it cannot judge an `-fno-...` flag (the macros take none).
* `symbols` judges external symbols. A product module may not reference a symbol outside its allow list,
  but the allow list itself is only as strict as the policy file the owner signs off.
* Libc calls that clang lowers inline (`abs`, `fabs`, `strlen` of a constant, ...) leave no undefined symbol, so the
  semantic scan also records every product call `name (` whose name a toolchain header declares at file scope
  (`libc_calls`, check 55) and `symbols` judges each like an undefined symbol (allow, deny, `unused-allow`).
  Known limits: the match is by name, so a product function named like a toolchain-declared function is judged too
  (such names are reserved anyway); a function reached only through a macro that hides the call, a function pointer,
  or vendored-library code is not a product call; calls inside toolchain inline bodies are not charged.
  Canary `libc-inline-abs`.
* The policy `deny` list in `policy/hello.toml` is the contract's list plus a few aliases of the same
  powers (`environ`, `putenv`, `posix_spawn`, `clone`, ...).
* Contract wording: the task text listed `weak, alias, constructor, ... noreturn` under "is allowed". It is
  implemented as the forbidden list with `noreturn` allowed; the contract should be confirmed.

* T014 residual, closed by #332: a product macro named like a toolchain identifier that is neither reserved nor a
  toolchain macro (a typedef or function name such as `size_t` or `getc`), defined before the header is
  included, could rewrite that header's file-scope text. The toolchain's include trees are now inputs of the facts
  action and such a macro is `reserved-macro` when the header's file uses its name (above). Still open: a gate header
  outside the three libraries `--gate-header` reads (`ctest/perf.h`, `third_party/tls_peer/tls_peer.h`; the latter's
  text is read as a vendored header's).
* `__has_builtin`, `push_macro`/`pop_macro` and `#pragma clang poison` leave no trace in `-E -dD` text
  (see "Builtins"); none of them can call a builtin.

## 4. Gate `layering` (T087)
The module boundaries of a monorepo product are a gate-owned contract, `products/<p>/architecture.toml`, judged on the same facts
as `symbols` (direct `deps`, undefined symbols, exports). Findings: `ungoverned-module`, `undeclared-edge`, `upward-edge`,
`edge-kind-violation`, `contract-stale`. Format, edge kinds and limits: [layering.md](layering.md).

## 5. Gate `decoupling`
Declared dependencies equal used ones, exports equal what the public headers include, unit tests link no foreign component,
contracts hold no behaviour and frozen interfaces are versioned instead of edited, all under a gate-owned baseline that
only shrinks (`products/<p>/decoupling.toml`, `decoupling-baseline.toml`). It reads the tree and the same facts as `symbols`.
Rules, files, the tool and the blind spots: [decoupling.md](decoupling.md).

Self-test: `selftest/product_checks.sh`.
