# Recursion and size limits from the clang AST (T011, backlog B1 and B2)

No recursion and small functions and files used to be prompt-only rules. They are findings now, with one table of limits
for every graded module (section "Rules" below: a function body of at most 20 lines and 20 statements).
`c_structure` (rules/structure.bzl) makes the facts on RE; `rigor structure` decides. Self-test:
`selftest/structure.sh`. `rigor grade` runs it (gate `structure`, docs/grade.md): its script runs the rule for every module,
so no BUCK file of a product defines a `c_structure` target.

## 1. `c_structure` (rules/structure.bzl, native/scan/structure_scan.c)
```
c_structure(name = "core_structure", module = ":core", deps = [...], kind = "c_library")   # also c_binary, c_test,
                                                                                         # c_fuzz, c_sim
```
The sources and headers are the module's own (#362): every module macro of `rules/c.bzl` defines `<name>_csrc`, whose
`CSources` provider holds the files the macro was given, and `c_structure` reads them from there (`facts_name` names
the module when its unit is a `<name>__facts_unit` or `<name>__lib`). The sources are compared with the objects the
module compiles, and a difference fails the build. A header-only module (no sources) has nothing to compile and gets
no target. Release platform only.

* **Per source, one action** (`c_structure_unit`): the pinned clang runs with the module's *exact compile command*
  (the argsfile Buck2 itself uses, same flags, same toolchain, as `c_mutants` does) plus
  `-Xclang -ast-dump=json -fsyntax-only -H`. Only that source and the module's headers are inputs, as in the real
  compile. The scanner reduces the JSON AST to a unit file.
* **One join action** (`c_structure`): the unit files and the declared sources, checked against each other, in
  `structure.json`. A source without a unit, or the reverse, fails the build.
* Both are plain cacheable actions: an unchanged tree executes **0** actions; an edit to one source re-runs that
  source's unit and the join only.
* **Wrapper units (T048).** A source the dump never names is normally a blind scan and fails. The one exception: its
  text, read by the one lexer (#330: trigraphs, splices, comments as one space; a comment that
  never ends is an error) and with whitespace removed, is only `#include "..."` lines (annas-c `tests/kit.c`), and the dump
  has a location in each included non-system file. The included functions are reported under their own paths and the
  main file is listed in `files`. Any other token (a `#define`, a `#pragma`, a declaration alone, an `#include <...>`
  of a system header, an include that produced no location, an empty file) stays a `ScanError`.
* **GNU line markers (#324).** Before it believes the dump, the unit reads the real text of every file the compiler read
  outside the toolchain (the source, the `-H` list, the dump's files) and refuses a GNU line marker directive in any of
  them (`# N "file" [flags]`, also spelled `%:`/`??=`, spliced or with comments): a
  `ScanError`. Only the compiler writes such a marker; in a source file it could say "entering" a gate path for the
  product's own text (docs/product-checks.md "Line markers"). A standard `#line` is not refused here.
* **Every declared file (#331).** The join action also reads every source and header the module declares (the
  `--declared` files: `srcs` and `headers`) and refuses a GNU line marker in any of them:
  a header that only the san, msan, tsan or android compile includes is read by no unit. Both reads apply the rules
  over real product text. A header-only module
  has no target; `rigor grade` reads its headers itself (`refused-source`, docs/grade.md).
* **Directives after Unicode white space (#334).** The same reads refuse a directive whose start, up to the white space
  after its name, holds anything but a space, a tab, a form feed or a vertical tab: a Unicode space or a universal
  character name (rule `unicode-directive`). `clang -E` writes such a directive back as text,
  or fails, while the compile honours it (docs/product-checks.md "Directives after Unicode white space").
* **`#import` and `#include_next` (#353).** The same reads refuse a directive named `import` or `include_next` (rule
  `include-variant`): the compile enters the header, but the decoupling scan reads only `#include`
  (docs/product-checks.md "`#import` and `#include_next`").
* Not product code, so not reported: files under the toolchain's `--system-root`s, and the gate's own third-party
  libraries (path contains `/art/<gate cell>/third_party/`; a directory of that name in a product is not exempt).

### Facts format (`structure.json`, schema 1; `rigor structure` accepts exactly this and nothing else, else exit 2)
```
{"schema":1,"label":"//pkg:name","kind":"c_library","deps":["//pkg:dep",...],"srcs":["pkg/a.c",...],
 "units":[{"src":"pkg/a.c",
   "files":[{"path","lines","bytes","longest_line"}],          // every file the compiler read, src included
   "functions":[{"name","key","static","file","line","end_line","body_lines","split","macro",
                 "params","nesting","cyclomatic","statements",
                 "calls":[{"to","fp_args","line","lib"?,"passes"?,"opaque"?}],   // direct calls, macros expanded
                 "indirect":[{"file","line","type"?}],          // calls through a value, with the pointee's type
                 "refs":[{"to","file","line","type"?}],         // the function's address is taken here
                 "type"?, "conversions"?:[{"file","line","kind","types"}]}],
   "refs":[{"to","file","line","type"?}],                       // the same, outside every function (tables)
   "conversions"?:[...]}]}                                      // function-pointer conversions outside functions
```
The keys marked `?` (T063; `lib`, `passes`, `opaque` T106) are optional so that older facts still read; see "Function types" below.
* `key` names a function: the link name for external linkage (`mangledName`: an `__asm__("x")` label is honoured,
  an `alias` attribute resolves to its aliasee); `static:FILE:NAME` for a static function.
* `body_lines` runs from the line of `{` to the line of `}`, both included; `null` with `split: true` when the
  body is not within one file. `macro: true` when the body is written in a macro (the larger of the macro's text and
  the expansion site is measured).
* `nesting`: depth of control statements (`if for while do switch`; `else if` is flat) and of bare blocks and
  statement expressions; the body is depth 0. `cyclomatic`: 1 + `if for while do case ?: && || goto`.
  `statements`: statements in the body, nested ones included (an unbraced `if (x) f();` counts both).
* `calls[].fp_args`: the call passes a function, or a value of function-pointer type, along.
* `declared_types` and `gate_files` (T047, both optional for older facts): the scanner records, per unit, the type as the
  product spelled it (clang's `qualType`, typedefs not resolved; for a redeclared function clang gives the later
  declarations the function type, so the return type, of the first one, while each parameter keeps its own spelling)
  of every struct or union member, file-scope object, typedef, and the return type and
  parameters of every function with external linkage: `{"file","line","name","where","type"}`, `where` one of `member`,
  `object`, `param`, `return`, `typedef`, a parameter named `<function>#param<N>`. Declarations of the toolchain's headers, of
  gate-owned third-party libraries and of the gate's own header trees are not the product's. `gate_files` lists the include
  names (`rt/platform.h`) of the files the compiler read from the gate's own header trees (`--gate-marker`, computed from
  `gate//rt:require` and `gate//ctest:ctest` like `rules/facts.bzl`; never from a file name, so a product's own `rt/platform.h`
  is not it). The facts carry no verdict; the judge decides.
* `catalogs` (#516, only in a unit that has one): every object of the unit that holds an `ev_catalog`, as
  `{"file","line","object"}`, for the `catalog` judge's `catalog-unlisted` (docs/catalog.md). It is a variable definition
  (not an `extern` declaration) whose type resolves to `struct ev_catalog`: through typedefs, arrays and `__typeof__`, and
  through the members of a struct or union, with a tag or without. It is also any brace initializer that clang types as an
  `ev_catalog`, listed under the object it initializes, or under the function for a compound literal in a body. The type is
  the one clang gives after preprocessing. Pointers and parameters define no catalog. Places in the toolchain's or the
  gate's own files are not the product's.
* `catalog_casts` (#516, only in a unit that has one): `{"file","line","kind","type"}` for the `catalog` judge's
  `catalog-cast`. `kind` is `cast` for a conversion to a pointer to a type that holds an `ev_catalog` or an `ev_entry` from
  another pointer or an integer (not from a null pointer constant), and `size` for a `sizeof` or `_Alignof` of a type that
  holds an `ev_catalog` outside the initializer of a catalog definition. `type` is the type converted to or measured.
* `linked` (rigor-c only, optional for older facts): every declaration and definition of a function or object with external
  linkage in a product file of the unit (a dep's header, read through its header tree, is that dep's file), with its
  canonical type. The source a gate generator writes (`c_embed`, `c_enum`, `c_catalog`, the glue of a `c_event_module`)
  is a unit of its module too: scanned with `--only-facts linked`, marked `"generated": true`, every other list empty, so
  the definitions it makes are compared and nothing else of it is judged (a `c_embed`'s bytes sit in the `#else` of
  `#ifdef RIGOR_SCAN_TYPES`, which that scan defines: the array keeps its declared size, the dump stays small). The form:
  `{"file","line","name","kind","defined","type"}`, `kind` `function`, `object`, `struct`, `union`, `enum` or
  `typedef`. A `struct`, `union` or `enum` row is a complete definition of a tag outside a function, always `defined`. A
  `typedef` row is a struct, union or enum with no tag, under the typedef that names it. A linked type names such a struct by its typedef name (`void (struct item *)` for `item *`), the way it names
  a tag, so a `typedef` row is compared with the tag rows of the same name as well. Otherwise a function that takes
  `item *` in one unit and `struct item *` in another would pass. The cost is that a typedef name and an unrelated tag
  spelled alike are compared too, though C keeps them apart (fail closed). Its `type` is its members in order,
  `struct { TYPE NAME; ... }` with ` : WIDTH` after a bit-field, and an anonymous member or a member of a struct with no tag
  written out the same way. An enum is `enum { NAME = VALUE; ... }`, each enumerator with its value (an enumerator without
  one counts on from the one before). The layout clang's AST shows is written too: ` packed` (the attribute), ` pack(...)`
  (`#pragma pack`), and ` aligned(N)` after a member or the record (`_Alignas` or the aligned attribute). When clang's AST
  does not hold the value (the pack, or `_Alignas(TYPE)`), the place of the member or the record stands in for it, `?
  FILE:LINE`. `FILE` is the name the file is shown by in facts, never a machine path:
  - a product file, relative to the product root;
  - a header read through a header tree, by its include name;
  - a generated header, by its output-tree path with the configuration hash as `~`, and below the working directory
    when clang names it by an absolute path (scan case `linked-tags-places`).

  A definition in one header then reads the same in every unit, and two definitions written in different places
  always differ (fail closed). A file of another cell is the gate's and is not a row. A fixed underlying type of an enum is a clang extension, which the sealed flags
  refuse. Only a tag that the type of a function or object row of the unit reaches is a row, through members, pointers,
  arrays and typedefs, one tag after another (scan cases `linked-tags-reached`, `linked-tags-kinds`). A struct that only
  static code and locals use cannot pass between units without a conversion, and a conversion of a work record is a
  `field` use of the contract (`events.md`). `type` is clang's type read into a tree
  and printed back as C: typedefs expanded (a typedef spelled twice must read the same both times), integer words in one
  spelling (`long int` is `long`, `unsigned` is `unsigned int`; `char`, `signed char` and `unsigned char` stay three),
  `bool` written `_Bool`, enum and struct tags kept, `const`, `volatile`, `restrict` and `_Atomic` kept at every level, a
  parameter's own `const`, `volatile` and `restrict` dropped and a parameter of array or function type written as the
  pointer it is (C17 6.7.6.3), those of a return type dropped too (C17 6.7.6.3), but a top-level `_Atomic` kept on both (it
  can change size and alignment: an `_Atomic` struct of three `char` is 4 bytes, aligned to 4; scan case `linked-types`),
  attributes kept as written (a vector type is not its element), and `()` kept apart from `(void)`. `null` when the scanner
  cannot read the type: a `typeof`, a name it does not know, an array whose size is not a number. `defined` as in `names`,
  and a function with `alias` is defined (an asm label does not rename a row: such a declaration stays under its C name).
  Decided by `declaration-type-mismatch`.
* Every line number is computed from the byte `offset` of the dump and the bytes of the real file, and checked
  against the dump's own `line`; a disagreement, an offset outside the file, a dump that never names the source
  (blind) or a function definition the walk did not account for fails the build.

## 2. `rigor structure --facts DIR --policy products/<p>/policy.toml [--out F]`
`DIR` holds one `*.json` per module (a stray file, a symlink, an empty directory, two files for one label or a
malformed file is exit 2). The policy names the modules (`[module."//core:core"]`); its keys (`allow`, ...) are not
ours and are ignored. There are no rigor levels (#31): every module the policy lists is graded against the one table
below. Tests and fuzz targets (kind `c_test`, `c_fuzz`) must be present; only the test table below applies to them.
Exit 0 / 1 / 2 like every other gate; the result file is replaced by a FAIL on an internal error.

### Function types (T063): which call can reach which function
The untyped rule (any call through a value reaches any address-taken function) made ports-and-adapters code
unfixable: every port is a table of function pointers and every adapter calls another port. A call through a value
of function type T can only reach a function of a type compatible with T (C11 6.5.2.2p9: calling through an
incompatible type is undefined), unless the program converts a function pointer between types. So:

* **Canonical type**: clang prints typedefs resolved only at the top (`desugaredQualType`;
  `size_t` inside a parameter list stays `size_t`), so the scanner expands every typedef of the translation unit
  itself (a name defined two ways is *unknown*), drops parameter names and **all** qualifiers (looser than C:
  `const void *` and `void *` are one type here, which can only add edges), unifies integer spellings
  (`long unsigned int` = `unsigned_long`) and writes `enum X` as the token `enum`, which is compatible
  with any integer type (C11 6.7.2.2p4). A canonical function type is `RET ( P , P )`, tokens separated by
  single spaces. A function-pointer typedef is substituted with its stars in the right place (`cb *` is
  `int ( * * ) ( int )`). Anything the scanner cannot read (array typedefs, unnamed aggregates, an ambiguous
  typedef) is `null`: unknown, which matches everything.
* **Call site** `indirect[].type`: the pointee function type of the callee expression. **Function** `type`: the type
  of its definition; `refs[].type`: the type of the *declaration* the address was taken from (a declaration in
  another file may disagree with the definition; both count).
* **Compatible**: equal after canonicalisation, enum matching integers; unknown,
  unprototyped (`int ()`) and variadic types match everything.
* **Conversions** (`conversions[]`, per function and per unit): `cast` (an implicit or explicit cast that changes the
  type, or goes between a function pointer, or a pointer to one, and `void *`, an integer or another type;
  `FunctionToPointerDecay`, `LValueToRValue`, null pointer constants such as `NULL`, and `(void)` are not), `union` (a union with a function
  pointer, or a struct holding one - an unnamed struct or union member included - and a member of another type), `copy` (`memcpy`/`memmove` between objects of two
  different types, one of them holding a function pointer, which includes copying it into a byte buffer), `vararg`
  (`va_arg` of a function pointer type). Each lists the canonical function types involved, or `null` when the
  scanner could not tell.
* **Fail closed.** A call site is *untyped*, and reaches every address-taken function as before, when: its type is
  unknown, unprototyped or variadic; its type is compatible with a type any conversion involves (both ends of a
  cast, so `f` cast `long(long)` to `int(int)` makes both types untyped); any conversion has `null` types; any
  function or unit lacks its `conversions` list. An address-taken function of unknown, unprototyped or variadic type
  may be reached through any pointer type. Each untyped call through a value is reported as info
  `indirect-untyped-fallback` with its `reason`. Facts with no conversion list anywhere (made before T063) are the
  untyped rule everywhere, silently. Callbacks handed to outside code (`callback:qsort`) are always untyped, except
  those handed to a gate-owned vendored library (next section).

### Callbacks into gate-owned vendored libraries (T106)
Outside code such as libc may call back any address-taken function, so `qsort(.., cmp)` keeps the conservative
rule. A **gate-owned vendored library** (`gate//third_party/<lib>`, e.g. mbedTLS) is different: it is pinned and
reviewed by the gate, and the only product functions it can ever call are the function values the product handed
to it. The mbedTLS API *requires* such registrations (`mbedtls_ssl_set_bio`, `mbedtls_ssl_conf_rng`,
`mbedtls_platform_set_time`, `mbedtls_platform_set_calloc_free`), and the owner ruled (2026-11-08) that documented
third-party API requirements are an allowed exception class, so these are decided precisely:
* **Scanner.** A call whose callee the translation unit declares in a vendored library's header (a path under
  `/art/<gate cell>/third_party/<lib>/`; a function the product declares itself is never a library's) carries three
  more keys in `calls[]`: `lib` (the directory name `<lib>`), `passes` (the keys of every function named inside an
  argument: bare, with `&`, cast, or inside a struct initialiser or compound literal; the callee of a nested call is
  called, not handed over) and `opaque` (an argument of function-pointer type that is not a plain function name: a
  variable, a table element, a call result; a null constant is not). The three keys come together or not at all.
* **Rule.** For a library L, the possible call-backs are exactly the product functions in `passes` of **any** call into
  L anywhere in the product (L may keep a pointer from one call and use it from a later one). A function C of that
  set that reaches, by direct calls, any call into L (C itself included) is `indirect-cycle-possible`: L may call C
  from that call. A callback that reaches no call into L, and a registrar that is address-taken and reaches the
  registration, are no finding. The finding names `path`, and `sites` as `file:line callback:CALLEE (library L)`.
  It is an error.
* **Fail closed.** A call with an `opaque` argument keeps the old rule for that call (the `callback:` site) and is
  reported as info `indirect-untyped-fallback`. Older facts carry no `lib` keys: the old rule, silently. libc and any
  other code outside the product keep the conservative rule.
* Why no real cycle passes: a cycle through a value needs a call through a pointer holding F. In defined C that
  pointer's type is compatible with F's (typed edge, kept), or it was converted from F's type (a cast, union, copy or
  `va_arg`: recorded, both types untyped), or it passed through code the product does not define (callback, kept).
  What is left is undefined behaviour in C itself (see the limits).

### Rules (`native/src/structure_judge.c`; the limits are gate-owned)
One table for every graded module (#31, owner decision 2026-11-29); there are no levels:

| function body | file | params | nesting | cyclomatic | statements\* | longest line\* |
|---|---|---|---|---|---|---|
| 20 | 500 | 4 | 3 | 10 | 20 | 160 |

The function body is measured from the line of `{` to the line of `}`, both included.
\* Not in the task's table. They close two ways round the line limits: a body or a file packed into few long lines.
`statements` equals the line limit, so formatted code meets the line limit first. A function over a limit is judged
once, even when several modules' units contain it (a function in a shared header).

Tests and fuzz targets (`c_test`, `c_fuzz`) have their own table (#262, owner decision 2026-11-29). The rules and
findings are the same (`function-length`, `statement-count`, ... and `split-function-body`), with the test's label as
`module` and the test limit as `limit`:

| function body | file | params | nesting | cyclomatic | statements | longest line |
|---|---|---|---|---|---|---|
| 30 | 500 | 4 | 3 | 10 | 30 | 160 |

A test function or file is one that no graded module's unit reads: a function in a product header that a test includes
is judged once, with the product table, under the product module. A test function (its key and file) and a test file are judged once, under the first test by label that reads
them: a helper source that several tests compile is one finding. Nothing else of this section applies to tests.

| Rule | When |
|---|---|
| `recursion` | a cycle in the direct call graph of the whole product (all modules, all translation units): self-recursion, mutual recursion across files and across modules. Names the cycle. A callee the product does not define (libc, a dependency's export) is a leaf. Two programs (`c_binary`) may define the same names; each program has its own nodes, a library function is shared. |
| `indirect-cycle-possible` | error: module M takes the address of one of its own functions F, some function G of the product makes a call through a value *or passes a function pointer to code the product does not define* (`qsort(.., cmp)`: that code may call back), F reaches G by direct calls (F = G included), **and the call can reach F by type** (below). Stricter than the minimum reading: G may be in any module. The finding names `path`, the direct calls from F to G. A callback handed to a gate-owned vendored library is decided by the library rule instead (above): C is a function passed to the library, G a call into it. |
| `variadic-definition` | error: a function defined in a graded target (not `c_test`/`c_fuzz`) whose type has an ellipsis, `int f(const char *fmt, ...)`. UB-25: `va_arg` with a wrong type or an exhausted list is undefined behaviour no compiler diagnoses. Fields: module, function, file, line, type. A definition whose type fact is absent is not decided here; the `semantic-suppressions` gate still reports its `va_*` builtins (`forbidden-builtin`). |
| `pointer-cast` | error: an explicit cast the language subset forbids, outside the one module the policy names `cast_module` (`[global] cast_module = "//core:core"`; no key, no module may cast). Fields: module, file, line, `cast` (the class), `source` and `target` type. Classes: `byte-to-object` (a `void *` or byte pointer, `char`, `signed char`, `unsigned char` and typedefs of them, cast to a pointer to a non-byte object type: the struct overlay of input bytes), `unrelated-object` (one object type to another), `function-pointer` (a function pointer to another function type or to an object pointer, or back), `pointer-to-integer`, `integer-to-pointer` (a null pointer constant is not one), `unknown-pointer` (types the scanner cannot read: never a pass). Allowed anywhere: a cast to `void *` or to a byte pointer, qualifier-only casts, and the implicit `void *` to `T *` conversion of an assignment or initialiser (the generic-context pattern: not checked, so a wrong context pointer still compiles). The scanner records explicit casts (`CStyleCastExpr` whose clang cast kind is `BitCast`, `IntegralToPointer` or `PointerToIntegral`) as `pointer_casts` per function and per unit, with the types after typedef expansion; facts without the key record none. A cast written in a header is charged to every graded module that read it. `-Wcast-align` and `-Wcast-function-type` are the compiler backstop (rules/c.bzl); `-Wcast-function-type` already refuses a direct function-to-function cast at compile time, so a function pointer can only reach this rule through `void *` or an integer. Unions are the next two rules. Tests: `test_structure_casts`, `test_structure_scan_casts`; canaries `pointer-cast-overlay`, `pointer-cast-function`, control `pointer-cast-green`; selftest cases `ptrcast`, `ptrcast_ok` in `selftest/structure.sh`. |
| `unchecked-narrowing-cast` | error: an explicit cast that can lose a value, in the text of a graded target (not `c_test`/`c_fuzz`). There is no exemption to declare: a product converts through the gate-owned checked helpers of `gate//rt:conv` (`rt/conv.h`, docs/conv.md: `if (conv_size_to_u16(len, &n) != CONV_OK)`, each returns `CONV_RANGE` when the value does not fit) and decodes an integer into an enum through a `c_enum` decoder (a generated switch that rejects unknown values). The casts inside the helpers are not the product's by a computed fact: the scanner drops a cast whose file the compiler read from the gate's own tree (another cell than the product's, or the header tree of `rt:conv`, `rt:require` or `ctest` named by `--gate-marker` when the gate is the root cell), the same fact `cscan`'s `gate` flag uses (T131), from the one walk of #317 (the action's real output root `buck-out/<version>`; the scanner has no copy of it); a product's own `rt/conv.h` is the product's, so are a product package `//rt:conv` (the label is bound to the gate's cell, and compared exactly) and a product path with a `buck-out` segment (refused at tree assembly). Fields: module, file, line, `cast` (the class), `source` and `target` type. Classes: `narrowing` (an integer cast to a narrower integer type), `float-to-int`, `to-enum` (an integer, or a value of another enum type, cast to an enum type), `to-bool` (a cast to `bool` of anything but the constants 0 and 1), `unknown-int` (types the scanner cannot read: never a pass). An integer constant written in the source that fits the target is not a fact; widening casts are not either, nor a cast of an enum to its own type (clang's cast kind `NoOp`). The scanner records explicit casts (`CStyleCastExpr` whose clang cast kind is `IntegralCast`, `FloatingToIntegral`, `IntegralToBoolean` or `FloatingToBoolean`) as `int_casts` per function and per unit, with the types after typedef expansion; facts without the key record none. A cast written in a header is charged to every graded module that read it. Implicit narrowing is already a compile error under `-Wconversion`; this rule closes the explicit escape hatch and does not judge how the helper's error is handled. Tests: `test_structure_intcasts`, `test_structure_scan_intcasts` (with `test_structure_intcast_asts` and `test_structure_conv_asts`, real clang ASTs), `test_structure_conv_origin` (with `test_structure_conv_origin_asts`: a product path with a `buck-out` segment, a product `//rt:conv` header tree, an enum-to-enum cast), `test_conv`, `test_enum2c`; canaries `narrowing-cast-u16`, `narrowing-cast-enum`, `rt-conv-buck-out-spoof`, `rt-conv-spoof`, controls `narrowing-cast-green` and `enum-decoder-green`; selftest case `T069` in `selftest/structure.sh` (`narrowconv` reads `rt/conv.h` from the gate's tree). |
| `union-not-allowed`, `untagged-union` | error: a union definition (`union { ... }`, a named union, a typedef of one) in a graded target (not `c_test`/`c_fuzz`). `union-not-allowed`: the module is not listed in `[global] allow_unions = ["//core:core", ...]` (listed modules only; the key may be absent: no module may declare a union). `untagged-union`: the module is listed, but the union is not a member of a struct whose immediately preceding member has an enum type (`struct msg { enum kind k; union { ... } v; }`, an anonymous union member or a typedef of the enum included); a union defined on its own, or with another member between the tag and the union, is untagged. Fields: module, file, line. The scanner records every complete union definition as `unions` per function and per unit, with `tagged` decided from the enclosing struct's member order (the AST shape, nothing about names); facts without the key record none. A union written in a header is charged to every graded module that read it. UB-16, UB-11, UB-05: reading a member of an object written through another, and overlapping assignment between members, are confined to the few reviewed modules. Not shown: inside an allowed module, reading the member that matches the tag is not proved (the sound value analysis and tests cover that). Tests: `test_structure_unions`, `test_structure_scan_unions`; canaries `union-not-allowed`, `union-untagged`, control `union-tagged-green`; selftest cases `unionbad`, `unionloose`, `uniontag` in `selftest/structure.sh`. |
| `multiple-side-effects`, `side-effect-in-condition` | error: a full expression in a graded target (not `c_test`/`c_fuzz`) that modifies more than once or modifies in a conditional place. A side-effect operator is an assignment (`=`), a compound assignment (`+=`, ...), `++` or `--`. A full expression is an expression that is not part of a bigger one: an expression statement, an `if`/`while`/`do`/`for` condition, the first or third clause of a `for`, a declarator's initialiser (each declarator of `int a = i++, b = j++;` is its own), a `return` value; the statements of a GNU statement expression are full expressions of their own. `multiple-side-effects`: more than one operator in one full expression (`a[j] = i++`, `x = y = 0`, `i++, j++`). `side-effect-in-condition`: an operator in an `if`/`while`/`do`/`for` condition, in an argument of a call, or in an operand of `&&`, `\|\|` or `?:` (`if ((n = read_next(p)) > 0)`, `f(i++)`, `ok && (n = 1)`). A single operator as an expression statement or in the first or third clause of a `for` is fine (`n = read_next(p);`, `for (i = 0; i < n; i++)`). Fields: module, file, line (of the full expression). One finding per module, file, line and rule; a line written in a header is charged to every graded module whose unit read it. The scanner records `side_effects` per function; facts without the key mean none recorded. Not shown: a side effect inside a called function is not counted, so `f() + g()` with interacting calls still compiles; `a[i] = i++` is refused earlier by the sealed `-Wunsequenced` under `-Werror`. Tests: `test_structure_effects`, `test_structure_scan_effects`; canaries `side-effect-multiple`, `side-effect-condition`, control `side-effect-green`; selftest cases `sidemulti`, `sidecond`, `sideok` in `selftest/structure.sh`. |
| `reserved-identifier`, `identifier-collision` | error: a name the product declares that the C library reserves, and external names the linker may merge. Both are decided over the declarations of a graded target (not `c_test`/`c_fuzz`); the facts are `names` per unit: every named declaration made by the product's own text (not the toolchain's headers, not a gate-owned library, not an implicit declaration) with `kind` (`function`, `object` (variables and parameters), `type` (typedef), `tag` (struct, union, enum), `enumerator`, `member`), `scope` (`file`, `block`, `member`) `defined` (a function with a body, an object that is not a bare `extern` declaration) and `linkage` (`external`, `internal`, `none`: a `static` function or object is internal, a function or object at file scope otherwise external, a block-scope `extern` external). `reserved-identifier` (C17 7.1.3, 7.31, SEI CERT DCL37-C, UB-08): a name `__x` or `_X` (underscore and a capital) of any kind and scope, members and parameters included; a name `_x` (underscore and a lowercase letter) at file scope or with external linkage; and, for an external function or object the product defines (a prototype of a library function, such as `char *strdup(const char *);`, is only a declaration), a name of the library's reserved future directions: `str`, `mem`, `is` or `to` followed by a lowercase letter, `E` followed by a digit or a capital letter. Tags and typedefs named `str...` are fine: only external functions and objects are matched against the future directions. `identifier-collision` (C17 5.2.4.1, 6.4.2.1): two distinct external functions or objects whose names are equal in their first 31 characters when case is ignored (`util_strip_tag` and `util_Strip_tag`, or two names that differ only after the 31st character); every graded module of the product is compared together. Fields: module, file, line, name (and `clashes`, the smallest other name, for a collision). One finding per module, name and rule, at the first place the name is declared; a declaration written in a header is charged to every graded module whose unit read it. Not to be confused with `reserved-identifier` of `semantic-suppressions`, which is only about the name `rigor_require` (docs/require.md). Not shown: uniqueness is checked across one product, not against names a future libc may add outside the reserved patterns; a macro's name is `reserved-macro` (docs/product-checks.md), not this rule. Tests: `test_structure_names`, `test_structure_scan_names`; canaries `reserved-identifier`, `identifier-collision`, control `reserved-identifier-green`; selftest cases `namebad`, `namefuture`, `namecoll`, `nameok` in `selftest/structure.sh`. |
| `plain-char-arithmetic` | error: plain `char` holds text and may be passed to functions, but may not be an operand of arithmetic (`+ - * / % & \| ^`, unary `- + ~`, `++`, `--`, compound assignment), a relational comparison (`< > <= >=`), a shift or an array index, and may not be converted to a wider integer type (`short`, `int`, `long` and their unsigned forms, implicit or explicit). Bytes and UTF-8 code units are `uint8_t`; the same code then behaves alike where `char` is signed (x86-64) and unsigned (aarch64), for every byte at or above 0x80 (SEI CERT STR34-C, PORT-02). The type is the computed one after typedef expansion, so `typedef char text_t` is still plain `char`; `signed char`, `unsigned char` and `uint8_t` are not. Allowed: `==` and `!=` against an ASCII constant (below 0x80) or against another plain `char`; a plain `char` passed as a call argument (the callee owns the conversion; `isalpha(c)` should still be written `isalpha((unsigned char)c)`); a cast to `unsigned char` or `signed char` (not wider), which is the way to read a text byte as a number; assignment of an `int` to a `char`. The scanner records `plain_chars` per function (`file`, `line`, `context` one of `arithmetic`, `comparison`, `shift`, `index`, `conversion`); one finding per module, file and line, charged to every graded module that read a header. Facts without the key mean none recorded. Not shown: text passed to vendored libraries as `char *` is out of scope; a `char` that reaches an operator only through a `switch` or a `char`-returning function value is a `conversion` only where clang widens it; the bare `s[i] >= 0x80` on a `const char *` is already refused on x86-64 by `-Wtautological-constant-out-of-range-compare` under `-Werror`, so the rule is what catches it where the compiler does not (aarch64, widened first). The `-funsigned-char` test run named in the issue as the dynamic counterpart is not part of this change. Tests: `test_structure_chars`, `test_structure_scan_chars`; canaries `plain-char-compare`, control `plain-char-green`; selftest cases `charbad`, `charok` in `selftest/structure.sh`. |
| `raw-contract-call` | error: in a `c_event_module`, a use of its event contract that the contract does not allow, in any file of its units but the contract's, the toolchain's, the gate's and the generated glue header. Fields: module, file, line, `use` (`arithmetic`, `array`, `call`, `cast`, `field`, `global`, `indirection`, `literal`, `member`, `object`, `offset`, `redeclaration`, `reference`, `size`, `type`, `typeof`, `union`) and `name`. The scanner writes the uses as `contract_uses` per unit, only for a module whose `CSources` name contract headers (`--contract`, with `--glue` for the glue header); what each `use` is, and the allow list: docs/events.md, "What an author may use of the contract (G4d)". Tests: the scan cases `contract-uses`, `contract-uses-glue`, the judge cases `struct-contract-uses`, `struct-contract-use-kind`, and `selftest/event_module.sh`. |
| `declaration-type-mismatch` | error: a declaration with external linkage that does not match its definition, in any graded unit of the product (`c_test` and `c_fuzz` targets are not graded, so a declaration only test code makes, or a fixture library only a test links, is not compared). Two units can each compile cleanly while one declares `f(ev_out *)` and another defines `f(struct mirror *)`; no cast is written anywhere, and C makes the call undefined. `why` says which: `type`, a declaration whose canonical type (`linked`, above) is not that of a definition of its name that a program links with it (two modules are linked when one module reaches both through `deps`, a module reaching itself, so a test helper that each target defines its own way is compared only within its target; qualifiers count; an unsized array declared against a sized definition of the same element type agrees, nothing else does; two definitions are not compared with each other); `undefined`, a declaration whose name no graded module defines (a declaration in a product header whose only definition is in a `c_fuzz` or a `c_test` stays `undefined`); `unread`, a declaration or definition whose type the scanner could not read, so that it cannot be compared (fail closed); `members`, a struct, union or enum tag (or a typedef name of one with no tag) defined with other members (their names, types, order, bit-widths or layout, enumerators and their values, or `struct` against `union`) in two units that a program links together (a tag that some function or object of each reaches, `linked` above), one finding per definition against the first other one in the same order as the rows, so both sides are reported: one unit may keep a handle where another reads an integer through a pointer of the same tag, and a function's type names the tag alone. Fields: module, file, line, name, kind, type, why, and for `type` and `members` `definition_file`, `definition_line`, `definition_kind`, `definition_type`. The definitions a gate generator writes (`c_embed`, `c_enum`, `c_catalog`, the glue of a `c_event_module`) are facts of their module (`linked`, above), so the declaration in the generated header and a product's own declaration of a generated symbol are both compared with the real definition. A header in the output tree is not left out for where it is: a product can name only the gate's macros (`buckfiles`) and only plain `.c` and `.h` files in `srcs` and `headers` (`rules/c.bzl`), so it has no rule of its own that writes a header, and every header it reads through a header tree is reported as the product file or generated header it is. Not shown yet: a `c_wasm` links its `deps` without facts. Tests: the judge cases `struct-declaration-type-mismatch` and `struct-tag-members` (the pair above, a tag defined alike, two tags, `struct` against `union`, two units of one module, a module that links with neither, an enum, a typedef name, and a typedef name against a tag of the same name), the scan case `contract-uses` (`_Bool`, an unsized array), the scan cases `linked-tags-reached` and `linked-tags-kinds`, and `selftest/structure.sh` (a `c_embed` whose header agrees with its generated definition, and a product's hand-written `extern` of the same symbol with another type, `why` `type`). |
| `indirect-untyped-fallback` | info only: a call through a value that the type rule could not resolve, with the site and the `reason` (below), or a call into a vendored library with an argument of function-pointer type the scanner cannot name. Not for a callback handed to other outside code, which keeps the untyped rule by design. |
| `function-length`, `parameter-count`, `nesting-depth`, `cyclomatic-complexity`, `statement-count` | over the limit; the finding names the function, `value` and `limit` |
| `file-length`, `line-length` | every file the compiler read (headers too) over the limit |
| `split-function-body` | the body is not within one file (an `#include` inside the body) |
| `macro-defined-function` | the body is written in a macro. Same as `unmutated-function` in `rigor mutants` |
| `included-non-header` | a unit read a file that is not a `.h` |
| `duplicate-definition` | one external function defined twice in one program or in the libraries |
| `plain-integer-type` | T047 (PORT-01): a struct or union member, a file-scope object, a parameter or the return type of an external function is spelled with plain `int`, `long`, `short`, `signed` or `unsigned` (`long long`, `unsigned int`, ... included), also through a typedef the product itself wrote (`typedef int count_t;` does not launder it), as `_Atomic(int)`, or as the return type of a function declared through the product's own function typedef (`typedef long getter_t(void); getter_t count;`). Fixed-width types, `size_t`, `bool`, `char`, enums, aggregates, floating types and pointers pass; locals and `static` functions' signatures are not checked; `main` keeps its C17 signature. Pointers pass whatever they point to (`const int *values` is not read; the issue allows pointers). `typeof` is not resolved: it is a guarded extension (`guarded-feature`, docs/product-checks.md). Limit: the return type of a definition after a prototype is recorded as the prototype spelled it, so `int f(void) {...}` after `int32_t f(void);` is not reported (callers see the prototype; where `int32_t` is not `int` the two conflict and the build fails), and a header's `int f(void);` read after such a prototype in the same unit is reported only by units that read the header first. Fields: module, file, line, name, `where` (`member`, `object`, `param`, `return`), `type` |
| `platform-asserts-missing` | T047: a graded `c_binary` whose closure (itself and its dependencies, transitively) never read `rt/platform.h` from the gate's own header tree. The header is part of `gate//rt:require` (list it in `deps`, `#include "rt/platform.h"`): `_Static_assert`s on `CHAR_BIT == 8`, two's complement, `sizeof(size_t)` (4 or 8, the width of a pointer), `int` at least 32 bits. Reading the header is not compiling it: a product that defines its include guard `RIGOR_RT_PLATFORM_H` first skips every assert and still reads the file, so that `#define` (of any gate header's guard) is `reserved-macro` of `semantic-suppressions` (#320, docs/product-checks.md) |
| `module-not-in-policy`, `policy-module-without-facts`, `missing-dep-facts` | facts and policy disagree, or a dependency has no facts. A missing file is a finding, never a pass. (Only a dependency of the gate's cell is gate-owned and exempt: `gate//...`, #324; a product's `//ctest:x` or `//third_party/...` needs facts.) |

Metadata: the limits, modules with their function count, the number of call edges, **every indirect call site** per
function (`file:line pointer` or `file:line callback:<callee>`), and the address-taken functions.

In `rigor grade` the size limits (`function-length`, `statement-count`, `parameter-count`, `nesting-depth`,
`cyclomatic-complexity` keyed by module and function, `file-length` and `line-length` by module and file) can be
baselined per product in `products/<p>/baselines/structure.toml` with their measured `value`: a finding listed in a
human-signed version, and no larger than its recorded value, becomes info `baselined`; a fixed one is `stale-baseline`;
the list and the values only shrink ([baselines.md](baselines.md), #35). `recursion` and the other rules cannot.

## 3. Hiding recursion or size: every case is red or impossible
| Trick | Why it does not work | Where tested |
|---|---|---|
| **Macro** around the call (`#define STEP(n) f((n)-1)`) | the AST is after expansion; the call is in it | red `macrorec`; scanner test `macro` |
| **Macro that defines the function** | the body is measured by the macro's text and by the expansion site (the larger), flagged `macro`, and refused | red `macrofn`; scanner test `macro` |
| **`#line`** to reset line numbers or rename the file | the dump has the actual buffer name and byte offset next to the presumed ones; only those are used, and lines are recomputed from the file's bytes | red `linehide` (21 lines after `#line 1 "tiny.c"`); scanner test `line` |
| **`#include "x.c"`** | impossible: the real build gives a compile only its own source and the declared headers (`headers` must end `.h`), so it fails with `file not found`; the structure action has the same inputs. `included-non-header` is the second wall | `selftest` step "IMPOSSIBLE" (module `included`); gate test |
| **`#include` inside a function body** (a `.h` full of statements) | the body is `split`; and its statements are counted anyway | red `splitbody` |
| **`__attribute__((cleanup(f)))`** (a call with no call expression) | the dump has the `CleanupAttr`; the cleanup function is an edge from the enclosing function | red `cleanuprec`; scanner test `hidden` |
| **`__asm__("name")` label** or **`alias`** attribute renaming a function | the link name is used as the key, so the renamed call lands on the definition. (Both are also refused by `rigor facts`: `inline-asm`, `forbidden-attribute`) | red `asmrec`, `aliasrec` |
| **`constructor`/`destructor`, `weak`, `ifunc`** | no recursion in themselves; refused by `rigor facts` (`forbidden-attribute`) | docs/product-checks.md |
| **Statement expressions** `({ ... })` for calls or nesting | refused by the sealed flags: `-Wpedantic -Werror` makes `-Wgnu-statement-expression` an error, and `#pragma` is refused by `rigor facts`. The scanner counts them anyway (a statement expression is a nested block; its calls are edges) | selftest "IMPOSSIBLE" (`stmtexprrec`, `stmtnest`); scanner test `metrics` |
| **`goto`** to flatten nesting or loop | a `goto` is a decision (cyclomatic +1), so a chain of them cannot hide complexity; it cannot create recursion (no call) or lengthen the body | red `gotos` (11 > 10) |
| **Computed goto** `goto *p` | refused by `-Wpedantic` (GNU extension); counted as a decision anyway | the scanner |
| **Function pointers** | every call through a value is an `indirect` site; every non-callee mention of a function is an address-taken ref; the cycle rule above | red `fpcycle`; gate tests |
| **Callback through libc** (`qsort`, `bsearch`, ...) | a direct call whose arguments include a function or function-pointer value, to code the product does not define, is a call site (`callback:<callee>`) | red `callbackcycle` |
| **Callback through a vendored library** (`mbedtls_ssl_set_bio(.., send, ..)` whose `send` calls `mbedtls_ssl_write`) | a function passed to the library that reaches any call into the library is a finding (library rule above); a pointer the scanner cannot name keeps the conservative rule | red `tpcallback`, green `tpgreen` (`selftest/structure.sh`); gate tests `test_structure_vendor` |
| **Recursion split across files/modules** | one graph for the whole product | red `mutual`, `xa`+`xb` |
| **Same name, different `static`** to confuse the graph | static functions are keyed by their file | gate test |
| **Pack a body or file into few long lines** | `statement-count` and `line-length` | red `packed`, `longline` |
| **Delete the facts** | a module or dependency without facts is a finding; a partial file is exit 2 | selftest "fail closed" |

## 4. Known limits (honest list)
* A function pointer kept in a struct and passed to code outside the product is not seen as a callback (only values
  whose own type is a function pointer, and function names, are). The product's own indirect calls are all listed.
  (For a gate-owned vendored library, function names inside a struct initialiser or compound literal argument are
  seen. A vendored library could still keep a pointer the scanner does not see as passed: one the product stores into
  a field of the library's own struct by assignment, or hands over in a struct variable filled elsewhere. That is
  acceptable for this class only: the library is pinned by hash, reviewed and trusted (`semantic-suppressions` does not
  scan it), its documented API takes callbacks as arguments (`mbedtls_ssl_set_bio`, `..._conf_rng`, ...), a struct
  variable's members were named at the place they were filled, which is a reference the product's own address-taken
  rule already lists, and an argument the scanner cannot name is `opaque`, so it falls back.)
* `indirect-cycle-possible` is conservative: it knows the type of a pointer, not its value. It has no sanction; a
  module that needs a dispatch table must keep the table's functions from reaching a dispatcher of a compatible type.
* Type punning that C itself calls undefined is not seen: reading a struct of function pointers through a pointer to
  another struct type (`(struct b *)(void *)&a`), a copy loop over `unsigned char *` instead of `memcpy`, and
  `memcpy` called through a pointer. The `void *` cast of a *struct* is not a conversion (it is how every ops table
  with a context pointer is written); the cast of a function pointer or a pointer to one is. A union is a conversion
  only when its members' types differ; reading the member last written is not distinguished.
* Typing is by the scanner's reading of clang's type spelling: a type it cannot canonicalise is unknown (fails closed);
  the qualifier and enum rules above are looser than C, never stricter.
* `sizeof(f(x))` and the unselected branches of `_Generic` contribute edges although they are never run: a
  false positive, never a miss.
* Recursion through `setjmp`/`longjmp`, signals or threads is not a call-graph cycle; those symbols are on the
  `rigor facts` deny list.
* A function defined in a vendored library under `third_party/` is trusted, so a call from it back into the
  product (a registered callback) is covered only through the registering call: the library rule above (T106) or,
  for an `opaque` argument, the `callback:` site.
* Facts are release-mode only (like `rigor facts`); code under `#ifdef __SANITIZE_ADDRESS__` is not seen.
* The scanner trusts clang's JSON dump. A forged `structure.json` is as trustworthy as the build that made it (the
  driver builds it freshly on RE, as for every other fact).
