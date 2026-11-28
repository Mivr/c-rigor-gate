# Schema mutation engine, round 3 (T143): a limit stop is final, standalone compiles only for what is not settled (2026-11-28)

**Verdict on this footing: go** for the orchestrator's measurement of all 192 modules with the new defaults
(`confirm = "limit-final"`, `standalone = "unsettled"`, `unviable_search = "diagnostics"`). On the five T124 modules
the engine falls from 739 action-seconds (b966d0d5, T142's defaults) to 227 (-69%), and the build from 90.5 s to 20.0 s
of wall time. No action of the new defaults takes more than 10 s. Every difference of final class against v1 is
caused by one of the two owner decisions, except one kill-against-kill flip that b966d0d5 has as well. Two things for
the owner, below: about 200 mutants v1 calls `duplicate` or `unviable` are now `killed-assert` (rule 2), and three
mutants that run close to the CPU limit change between `killed-assert` and `killed-limit` from one build to the next
(rule 1 makes that visible; with `"crashes"` the v1 path hid it).

## The orchestrator's measurement (copied from the T143 contract; the orchestrator's, not this task's)

Business-apps, gate item 379, all 192 mutant modules, 55,484 mutants, local-only Buck2, no cache, Ryzen 9 7950X, 32
threads; action seconds from the Buck2 event logs:

| | action seconds | build wall, 96 app modules | build wall, 72 lib modules |
|---|---|---|---|
| v1 with T141's tool | 19,970 | 310 s | 586 s |
| engine at 6aaa23c | (120 modules only: 7,178 against v1's 10,493) | 420 s | not run |
| engine at 6aaa23c, `WALL_MIN_MS` 5000 instead of 30000 | 15,170 | 253 s | 761 s |

The engine's 15,170 s were `schema_kill` 5,666 (37%), the v1 path (`confirm`) 5,019 (33%), the standalone compiles
about 4,200 (28%), everything else about 300. Of the v1 path, 3,288 s were runs stopped at a limit. Target of T143 on
that footing: about 8,500 action-seconds.

## The orchestrator's acceptance measurement of b5b97ca (the orchestrator's, not this task's)

Product tree, all 192 mutant modules (55,484 mutants), one build each, local-only, no cache, same session. Another
project's builds were running on the 7950X, so both rows are slower than in the table above.

| | 7950X action s | 7950X wall | 2x E5-2690 v4 action s | Xeon wall |
|---|---|---|---|---|
| v1 with T141's final tool (626434a) | 24,978 | 1,070 s | 37,967 | 1,388 s |
| T143 defaults (b5b97ca) | 10,529 | 413 s | 17,010 | 739 s |

* Engine stages on the 7950X (action s): `schema_kill` 7,708, confirm 1,894, `mutant_compile` 346,
  `mutant_compile_o0` 82, `schema_gen` 140, baseline 147, reach 93, link 37.
* Final classes: killed-assert 50,175, killed-limit 978, killed-crash 947, survived 1,114; 4,659 standalone compiles,
  50,825 killed without one.
* Against v1, 5,721 of 55,484 differ: no-standalone-compile 5,430 (v1 duplicate 3,018, v1 unviable 2,412; 5,328 now
  killed-assert, 102 killed-limit), limit-final 228 (all v1 killed-assert), neither 63 (57 kill against kill, and 6
  `v1 survived, schema killed-assert`: `c824175b46c055d8`, `22215dbbda6b6234`, `13fbcf4d98e6665a`,
  `01d7e33b9a62db40`, `482f11d4b0cd75e3`, `f351a73e980e6ff4`, the same layout-dependent ones as at T142). No v1
  survivor became killed-limit.
* On the Xeon: 5,748 differ, limit-final 251, the same six survivors except time.c:157 `30538fb7c762477f` in place of
  codes.c:24.

After b5b97ca (T143 fix round 1) `mutate/` and `rules/` are back to their content at 79caa83, the code measured
above: no action's command changes; `schema.py` and `schema_compare.py`, inputs of `schema_gen`, `schema_report` and
`schema_timing`, change from b5b97ca's content to 79caa83's, with the same outputs for every manifest the rule writes.

## How this was measured, and what that limits

* **Footing: not T142's.** T142 measured on a 4-core cloud VM with an upstream Buck2. These numbers are from the build
  host the orchestrator uses (Ryzen 9 7950X, 32 threads), a scratch copy of the product tree with local-only Buck2 and
  no cache (`/dev/shm/cbench/five.sh`, unchanged): the five modules `lib/ds/fmap`, `lib/fmt/jpull`,
  `apps/lockers/relay/frame`, `apps/lockers/lk/audit`, `lib/io/posix_fs`, their `c_mutants_schema` targets only.
  `five.sh` puts T141's `tool.py` into the tree, so the v1 path (confirm) is T141's v1, and the v1 reports compared
  with are the orchestrator's (`/dev/shm/cbench/out-t141q/`, T141's tool, same machine).
* **Cold** for every action that reads `tool.py` (`five.sh` gives it a new trailing comment): standalone compiles,
  kill actions, confirm actions. Actions that read neither `tool.py` nor a changed engine file were not executed again
  when their inputs were unchanged: `schema_gen` and `schema_link` show 0 s in the b966d0d5 cell (its schema sources
  were built before on this tree) and in the `"all"` cell (same as the new-defaults cell, built just before). T142
  measured the five modules' schema compiles at about 3 s in all, so this hides at most a few seconds.
* **One build per cell**, in this order, with the host's load average (1, 5, 15 min) before each:
  b966d0d5 1.63 3.02 6.94; new defaults 8.37 6.03 7.54; `standalone = "all"` 13.01 7.93 8.11;
  `unviable_search = "bisect"` 9.14 8.11 8.19. The host is shared (other sessions, the RE farm); the load before the
  later cells is mostly the cell before. Treat differences under about 20% between cells as noise.
* **Which code.** b966d0d5: its `mutate/` and `rules/mutate_schema.bzl` exactly (checked out into the clone, synced,
  restored). The other three cells: commit 79caa83 of `task/T143`. The commit after it (edbf414) only changes how
  `collect` reads a T142 manifest and how the diagnostics search treats a compiler that gives no error positions; it
  changes nothing the rule builds.
* **Action seconds** are the sum of the wall time of the executed actions in the build's own Buck2 event log
  (`buck-out/v2/log/*_<build id>_events.pb.zst`), per category. For b966d0d5, `five.sh`'s own summary read 0 actions:
  its first attempt had failed at start (Buck2 could not relativise a leftover temporary file with a non-UTF-8 name
  under `buck-out/v2/tmp`, from an earlier `posix_fs` run) and the event log at `--event-log` held that failure; the
  retry built, and its numbers here are from the build's own event log in `buck-out`. Same reading for all four cells.

## Seconds per stage: b966d0d5's defaults against the new defaults

Action seconds (actions executed). `confirm` is the v1 path, `baseline run` v1's unmutated runs, `compile` the
standalone `-O2` compiles, `-O0` the candidates' second compile.

| Module | Engine | compile | -O0 | schema_gen | link | reach | schema_kill | confirm | baseline run | total | build wall |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `lk/audit` | b966d0d5 | 44.7 (43) | 4.1 (11) | (0) | 0.4 (10) | 0.8 (10) | 19.8 (36) | 7.7 (2) | 1.4 (10) | 79.0 | |
| | new | 1.4 (5) | 0.3 (4) | 0.6 (3) | 0.3 (10) | 0.6 (10) | 18.2 (40) | 6.3 (2) | 0.9 (10) | 28.8 | |
| `relay/frame` | b966d0d5 | 20.3 (20) | 1.7 (4) | (0) | 0.2 (6) | 0.8 (6) | 16.6 (17) | 1.4 (1) | 0.5 (6) | 41.6 | |
| | new | 0.6 (3) | 0.1 (2) | 0.2 (1) | 0.1 (6) | 0.7 (6) | 16.6 (19) | 1.3 (1) | 0.5 (6) | 20.3 | |
| `lib/ds/fmap` | b966d0d5 | 14.4 (17) | 2.6 (5) | (0) | 0.2 (4) | 1.1 (4) | 26.8 (12) | 76.6 (2) | 0.8 (4) | 122.5 | |
| | new | 0.9 (3) | 0.2 (2) | 0.2 (1) | 0.1 (4) | 0.8 (4) | 31.7 (16) | 1.1 (1) | 0.6 (4) | 35.7 | |
| `lib/fmt/jpull` | b966d0d5 | 45.6 (36) | 3.4 (7) | (0) | 0.6 (14) | 1.9 (14) | 67.3 (33) | 17.2 (1) | 1.9 (14) | 137.9 | |
| | new | 0.7 (3) | 0.1 (1) | 0.3 (1) | 0.4 (14) | 1.7 (14) | 60.7 (35) | 5.0 (1) | 1.3 (14) | 70.2 | |
| `lib/io/posix_fs` | b966d0d5 | 95.6 (59) | 14.1 (23) | (0) | 0.7 (13) | 1.4 (13) | 57.0 (46) | 186.9 (4) | 1.7 (13) | 357.4 | |
| | new | 2.7 (7) | 0.7 (5) | 0.7 (3) | 0.4 (13) | 0.9 (13) | 52.4 (56) | 13.3 (2) | 1.1 (13) | 72.3 | |
| **all five** | b966d0d5 | 220.6 (175) | 26.0 (50) | (0) | 2.1 (47) | 6.1 (47) | 187.6 (144) | 289.8 (10) | 6.2 (47) | **738.4** | **90.5 s** |
| | new | 6.4 (21) | 1.4 (14) | 2.0 (9) | 1.3 (47) | 4.8 (47) | 179.6 (166) | 27.0 (7) | 4.5 (47) | **227.3** | **20.0 s** |

(`schema_report` and `schema_timing` are under 0.5 s in every cell.) Commands executed: 523 (b966d0d5), 365 (new).
The kill stage holds 22 more actions than at b966d0d5 because every listed mutant is in the schema (2,006 against
1,780 in a schema at b966d0d5), and costs the same (180 s against 188 s). What went:

* **Standalone compiles**: 247 s to 8 s. 129 of the 2,065 listed mutants were compiled standalone (23, 22, 21, 17,
  46 per module, in the order of the table): those the schema did not settle.
* **The v1 path**: 290 s to 27 s. b966d0d5 sent the 99 mutants with a crash or a limit and no failed check through the
  v1 path; there the runs stopped at a limit are paid again (`posix_fs` 187 s, `fmap` 77 s). With rule 1 the 70
  mutants stopped at a limit stay in the engine (`killed-limit`); 7 confirm actions remain, for survivors, crashes
  without a limit and the mutants outside the schema.

For reference only, not measured here: in the orchestrator's builds of the whole tree with T141's v1 (event-log
summaries `evs-mut96-t141q.json`, `evs-mut72-t141q.json` on the build host, many modules at once on 32 threads) v1
spent 133.9, 58.6, 125.6, 212.6 and 406.6 s on these five modules, 937.3 s in all.

### `standalone = "all"` (same build, every mutant compiled standalone)

| | compile | -O0 | schema_kill | confirm | baseline run | reach | total | build wall |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| all five | 186.3 (175) | 17.9 (50) | 187.8 (166) | 26.8 (7) | 4.5 (47) | 6.3 (47) | 430.0 | 25.4 s |

The difference to the new defaults (430 s against 227 s) is the price of rule 2 on these modules: the standalone
compiles of the 1,936 mutants the schema settled.

## Class transitions (class of the schema runs -> final class), all five modules

| schema runs -> final | b966d0d5 | new defaults |
|---|---:|---:|
| killed-assert -> killed-assert | 1,670 | 1,866 |
| ineligible -> killed-assert (v1 path) | 9 | 9 |
| killed-crash -> killed-assert (v1 path) | 19 | 2 |
| killed-crash -> killed-crash (v1 path) | 81 | 30 |
| killed-crash -> v1-not-run: duplicate | - | 3 |
| killed-crash -> v1-not-run: unviable | - | 15 |
| killed-limit -> killed-limit (rule 1) | - | 70 |
| schema-unviable -> v1-not-run: unviable | - | 50 |
| survived -> survived (v1 path) | 10 | 10 |
| survived -> v1-not-run: equivalent | - | 10 |
| v1-not-run (not in the schema at b966d0d5) -> no class | 276 | - |

At b966d0d5 "killed-crash" in the schema runs includes the runs stopped at a limit (the old classification). With the
new defaults 1,936 mutants are killed without a standalone compile (`killed_without_standalone`: 473 `lk/audit`, 224
`relay/frame`, 175 `fmap`, 431 `jpull`, 633 `posix_fs`), and `killed-limit` holds 70 (23 `fmap`, 11 `jpull`, 36
`posix_fs`).

## Every difference of final class against v1, by mutant id, with the rule that caused it

**b966d0d5:** 1,789 compared, 1,788 agree. One difference, rule *neither*: `e49b7f20b3d6ceaa`, `posix_fs/ops_at.c:36`,
return-value, v1 (T141's tool) `killed-crash`, schema `killed-assert` (T124's fourth flip, a null read that crashes in
the standalone object and fails a check in the schema; kill against kill, not removable without running v1 for every
mutant). T142 did not see it against its own stand-in for T141.

**New defaults:** 2,065 compared (every listed mutant: v1's class, or v1's `unviable` / `equivalent` / `duplicate` /
`unrun`), 1,851 agree, 214 differ: 15 *limit-final*, 198 *no-standalone-compile*, 1 *neither* (the same
`e49b7f20b3d6ceaa`). `--strict` counts only that one as unexplained.

*limit-final* (v1 `killed-assert`, engine `killed-limit`; exactly the 15 limit cases T142 listed, where a later test
fails a check in v1): `73a27f28147fabd5` fmap.c:76, `1b0145d64357c641` fmap.c:102, `149a76fceb3bef43` fmap.c:141,
`733a8af44deb2fbb`, `8fe4b91679cf0a0d`, `c4f5845a8715f02e`, `e1faad199e3f61df`, `3576580da7f3bd10` fmap.c:161,
`64ef03144fbccf5a` jpull.c:45, `893cbe0f8c961be2` jpull.c:112, `2f665b6a33267b47` jpull.c:266, `7147af1b4deb1c83`
jpull.c:283, `05d4ffc7cfd5f3eb` jpull.c:287, `63e8b34773a7305a` jpull.c:361, `f46e394012a6e17d` posix_fs.c:328. None
is a v1 survivor.

*no-standalone-compile* (v1 does not run the mutant; the engine killed it): 132 v1 `duplicate`, 66 v1 `unviable`,
none `equivalent`; 194 `killed-assert`, 4 `killed-limit`. By kind: 90 relational, 21 condition, 13 enum-constant, 6
integer-literal and 2 return-value duplicates of a killed mutant; 26 function-body, 21 statement-deletion, 15 logical,
2 integer-literal and 2 arithmetic mutants that do not compile standalone but compile inside the schema (a deleted
call or body that leaves a variable or a static function unused, `-Wunused` under `-Werror`; an operator that
`-Wparentheses` rejects standalone and that sits inside the parentheses of a wrapper in the schema; a literal that is
a constant only standalone). By id:

* `apps_lockers_lk_audit_audit` (42): `ebbaa0cda5e6b221` audit.c:24 relational duplicate->killed-assert; `c9188f864c7b8ca8` audit.c:48 condition duplicate->killed-assert; `d51b1ac3bb7cb3d7` audit.c:49 relational duplicate->killed-assert; `7d6a089d5d020622` audit.c:50 relational duplicate->killed-assert; `da26347326062221` audit.c:55 relational duplicate->killed-assert; `aca7d77a3233c0f7` audit.c:55 integer-literal duplicate->killed-assert; `399aa60727423121` audit.c:58 relational duplicate->killed-assert; `c190337a01b12f10` encode.c:6 statement-deletion unviable->killed-assert; `1ca4dc99345784db` encode.c:9 statement-deletion unviable->killed-assert; `1916c725c82dac7c` encode.c:10 statement-deletion unviable->killed-assert; `4673b3356f93a943` encode.c:15 statement-deletion unviable->killed-assert; `c9179badcd3a7521` encode.c:16 statement-deletion unviable->killed-assert; `995a7e182013f6c3` encode.c:23 condition duplicate->killed-assert; `5e8029f45feaea59` encode.c:30 relational duplicate->killed-assert; `fa2a966b4a536d83` encode.c:32 logical unviable->killed-assert; `3ac0567cf9c9bb63` encode.c:33 condition duplicate->killed-assert; `5aefa11ffc5e1e1e` encode.c:44 function-body unviable->killed-assert; `bcf5c717394b474d` encode.c:72 statement-deletion unviable->killed-assert; `03a458b9534cb6e4` encode.c:86 function-body unviable->killed-assert; `3429c1036381bddc` encode.c:95 function-body unviable->killed-assert; `6991d3b219b3933a` encode.c:98 statement-deletion unviable->killed-assert; `2ac159096d557690` encode.c:99 statement-deletion unviable->killed-assert; `3c1596d113f14e9a` encode.c:101 statement-deletion unviable->killed-assert; `4826975be42b65aa` parse.c:26 relational duplicate->killed-assert; `fb2a6c69732da7f1` parse.c:42 relational duplicate->killed-assert; `6a98e96081b8be8a` parse.c:42 integer-literal duplicate->killed-assert; `4c0d99a3fd82d84d` parse.c:71 relational duplicate->killed-assert; `d308a552c99845d9` parse.c:73 condition duplicate->killed-assert; `3bd4d19767cb9a1a` parse.c:84 condition duplicate->killed-assert; `aeb928c40f2a7f2f` parse.c:85 condition duplicate->killed-assert; `d6594575d73267e4` parse.c:86 condition duplicate->killed-assert; `97de66363c4bab6e` parse.c:103 condition duplicate->killed-assert; `9a2ce7da1de8d928` parse.c:106 condition duplicate->killed-assert; `da089b12eb18c8d6` parse.c:117 integer-literal unviable->killed-assert; `b90cf6e7e9b5efaf` parse.c:122 function-body unviable->killed-assert; `5c39f2e92b1a937f` parse.c:130 relational duplicate->killed-assert; `8e918370c96e7c4c` parse.c:137 condition duplicate->killed-assert; `b1a87164885407d3` parse.c:137 integer-literal duplicate->killed-assert; `4e357d1d1f3e4894` parse.c:143 function-body unviable->killed-assert; `6c40efd43bcb1c01` parse.c:146 logical unviable->killed-assert; `8bac282504a372ce` parse.c:148 condition duplicate->killed-assert; `76618ffce0d6072c` parse.c:154 statement-deletion unviable->killed-assert
* `apps_lockers_relay_frame_frame` (13): `954c387cbe1c24ac` frame.c:17 relational duplicate->killed-assert; `72ffd8bd372a7092` frame.c:45 logical unviable->killed-assert; `72f1d380f63ae1f4` frame.c:76 arithmetic unviable->killed-assert; `2aee027af8c8c8f1` frame.c:84 relational duplicate->killed-assert; `019a1f5560953cf1` frame.c:88 logical unviable->killed-assert; `bb70a2bc90a0b6cc` frame.c:112 relational duplicate->killed-assert; `69aae6295522394c` frame.c:115 relational duplicate->killed-assert; `f8d7d52dc09ba638` frame.c:126 arithmetic unviable->killed-assert; `94ee9f9f2059500d` frame.c:126 relational duplicate->killed-assert; `dfd6455e3fd6571b` frame.c:126 integer-literal unviable->killed-assert; `1497379241fbc067` frame.c:139 logical unviable->killed-assert; `3228341cf051d0a9` frame.c:144 logical unviable->killed-assert; `6fcb6e799e133810` frame.c:145 relational duplicate->killed-assert
* `lib_ds_fmap_fmap` (12): `4ab6085e16084235` fmap.c:33 statement-deletion unviable->killed-assert; `7802c67c110d170e` fmap.c:35 statement-deletion unviable->killed-assert; `c55b65a01314561e` fmap.c:53 relational duplicate->killed-assert; `623be79e5ac7af15` fmap.c:80 function-body unviable->killed-assert; `5b0e1b3df396244c` fmap.c:83 enum-constant duplicate->killed-assert; `f50584e02875f089` fmap.c:86 condition duplicate->killed-assert; `aa7ce4f34ac13083` fmap.c:92 relational duplicate->killed-assert; `472e37d1ef109a31` fmap.c:134 function-body unviable->killed-assert; `e0d7f6b113178e06` fmap.c:142 relational duplicate->killed-assert; `fe3cb7d27ffb88c0` fmap.c:146 relational duplicate->killed-assert; `eba868b35b9798bb` fmap.c:147 statement-deletion unviable->killed-assert; `c5d7921203cbf13a` fmap.c:169 condition duplicate->killed-assert
* `lib_fmt_jpull_jpull` (43): `5b75bf5b05d4926d` jpull.c:49 enum-constant duplicate->killed-assert; `930194de11dd1626` jpull.c:52 return-value duplicate->killed-assert; `72d3ddce44606a89` jpull.c:53 logical unviable->killed-assert; `f346a8b5db100dcc` jpull.c:57 return-value duplicate->killed-assert; `cfc1f9a7ffb9573b` jpull.c:64 function-body unviable->killed-assert; `838258c0086f54f5` jpull.c:70 function-body unviable->killed-assert; `735371db285f312c` jpull.c:76 statement-deletion unviable->killed-assert; `a4e4cd55087aa9ff` jpull.c:83 function-body unviable->killed-assert; `e2f7b78c93b30b25` jpull.c:85 relational duplicate->killed-assert; `f3b16065b9e05a9b` jpull.c:87 statement-deletion unviable->killed-assert; `a908f328c9de082c` jpull.c:101 condition duplicate->killed-assert; `a1594c290a72fef7` jpull.c:110 condition duplicate->killed-assert; `dc3188d52d8e353d` jpull.c:115 relational duplicate->killed-assert; `1e6378adc43e053a` jpull.c:116 relational duplicate->killed-assert; `016042341d91a369` jpull.c:121 function-body unviable->killed-assert; `adf1f0dca97a0fa2` jpull.c:123 condition duplicate->killed-assert; `959a65fbd00d6c95` jpull.c:128 relational duplicate->killed-assert; `f81be63281a3c73e` jpull.c:134 function-body unviable->killed-limit; `5ec9354652509b19` jpull.c:153 relational duplicate->killed-assert; `b56f2a9b1d79e321` jpull.c:154 relational duplicate->killed-assert; `e40a7698be77b25f` jpull.c:165 function-body unviable->killed-assert; `6b439a82ae28c22e` jpull.c:168 relational duplicate->killed-assert; `b5cc75e9f6ccc110` jpull.c:177 relational duplicate->killed-assert; `2e5376af9af34f67` jpull.c:192 relational duplicate->killed-assert; `24dc1f339d4f9fe7` jpull.c:193 relational duplicate->killed-assert; `2b17a28f4894cda7` jpull.c:217 statement-deletion unviable->killed-assert; `f3360caf21c68820` jpull.c:221 function-body unviable->killed-assert; `01ec80deda2b44a6` jpull.c:223 relational duplicate->killed-assert; `e0626a5b82e94050` jpull.c:224 logical unviable->killed-assert; `50f8ca2f828c7277` jpull.c:232 function-body unviable->killed-assert; `d3550f2d58a2e1ef` jpull.c:249 relational duplicate->killed-assert; `79e4f0e9b610ff23` jpull.c:269 relational duplicate->killed-assert; `4ebb1c08ebf0260d` jpull.c:277 function-body unviable->killed-limit; `7d82b256c5b57cb9` jpull.c:283 relational duplicate->killed-assert; `0a413fd6ca0143d8` jpull.c:296 relational duplicate->killed-assert; `5d17278cd4cfee1f` jpull.c:303 relational duplicate->killed-limit; `3b0fe3c885fe2b04` jpull.c:322 relational duplicate->killed-assert; `77075ea84bc9e7dd` jpull.c:348 function-body unviable->killed-limit; `b204408f817955ce` jpull.c:351 relational duplicate->killed-assert; `94babfcb9aeeb27e` jpull.c:352 relational duplicate->killed-assert; `05a21069e845405d` jpull.c:355 enum-constant duplicate->killed-assert; `a00af1d83de51437` jpull.c:360 statement-deletion unviable->killed-assert; `1eb42edbb3348e3d` jpull.c:371 relational duplicate->killed-assert
* `lib_io_posix_fs_posix_fs` (88): `5e966fda57d7e505` ops_at.c:21 relational duplicate->killed-assert; `ac272858ffeff87f` ops_at.c:24 relational duplicate->killed-assert; `a7cadd44ebb75d12` ops_at.c:35 relational duplicate->killed-assert; `2b65b3afaa726d0f` ops_at.c:42 function-body unviable->killed-assert; `558aca570af7b38c` ops_at.c:48 logical unviable->killed-assert; `2b71655a9046e645` ops_at.c:49 enum-constant duplicate->killed-assert; `eca27132c9beeb44` ops_at.c:52 relational duplicate->killed-assert; `4db95f4a6d11deb3` ops_at.c:55 relational duplicate->killed-assert; `d7f3adbd1c1bf6f0` ops_at.c:59 relational duplicate->killed-assert; `1c125eb96b201853` ops_at.c:65 relational duplicate->killed-assert; `30e944c6b13d7803` ops_at.c:77 relational duplicate->killed-assert; `bd5e5ab1d40548a9` ops_at.c:84 function-body unviable->killed-assert; `1b0cadb290efd7e9` ops_at.c:90 relational duplicate->killed-assert; `f4f8e6bfb9526b33` ops_at.c:91 enum-constant duplicate->killed-assert; `10dedd165098331f` ops_at.c:94 relational duplicate->killed-assert; `bee1053974378407` ops_at.c:97 relational duplicate->killed-assert; `086fec7c7b08535d` ops_at.c:101 relational duplicate->killed-assert; `3ba53287fadffd6b` posix_fs.c:59 relational duplicate->killed-assert; `2fa73c323edcf039` posix_fs.c:64 integer-literal duplicate->killed-assert; `3bba39f3ca509ded` posix_fs.c:72 relational duplicate->killed-assert; `e26d57db329b6acd` posix_fs.c:77 integer-literal duplicate->killed-assert; `81989686d3d858e3` posix_fs.c:85 relational duplicate->killed-assert; `c088d1ff4b562e58` posix_fs.c:88 statement-deletion unviable->killed-assert; `de21eba1436e2055` posix_fs.c:89 integer-literal duplicate->killed-assert; `7e7c3c28dcdee550` posix_fs.c:98 logical unviable->killed-assert; `4c1fe72b98d12801` posix_fs.c:128 logical unviable->killed-assert; `ecbb4c5330c882e1` posix_fs.c:142 condition duplicate->killed-assert; `13446a73c1c9fee6` posix_fs.c:145 condition duplicate->killed-assert; `c43a40f5177a7c15` posix_fs.c:158 relational duplicate->killed-assert; `2b7f6f99118a920d` posix_fs.c:161 relational duplicate->killed-assert; `787de9d0e51ba92c` posix_fs.c:169 function-body unviable->killed-assert; `96475fafab1ad299` posix_fs.c:174 logical unviable->killed-assert; `dc7469ce096f4d6f` posix_fs.c:175 enum-constant duplicate->killed-assert; `cca7067b187820c7` posix_fs.c:178 relational duplicate->killed-assert; `b96abe86c99ed37e` posix_fs.c:182 relational duplicate->killed-assert; `c7bf35c5ed81de43` posix_fs.c:187 relational duplicate->killed-assert; `5478d303f708f9c4` posix_fs.c:189 relational duplicate->killed-assert; `6dad6f04048fd779` posix_fs.c:194 relational duplicate->killed-assert; `202f49f4bdfe3473` posix_fs.c:207 relational duplicate->killed-assert; `38888e125ab98a54` posix_fs.c:209 relational duplicate->killed-assert; `0aee3e6ff59668cb` posix_fs.c:214 relational duplicate->killed-assert; `3544618abb755a56` posix_fs.c:225 function-body unviable->killed-assert; `bbc41e31acd42f16` posix_fs.c:233 logical unviable->killed-assert; `9d3cd5ee5093bfca` posix_fs.c:234 enum-constant duplicate->killed-assert; `f310095becc6c474` posix_fs.c:237 relational duplicate->killed-assert; `7d7368c4bf5e721d` posix_fs.c:241 relational duplicate->killed-assert; `af1bb406a6b1ddad` posix_fs.c:245 relational duplicate->killed-assert; `8bc4fd4bef1b2662` posix_fs.c:262 relational duplicate->killed-assert; `07493ed163a753a0` posix_fs.c:265 relational duplicate->killed-assert; `479552312e0351e4` posix_fs.c:277 condition duplicate->killed-assert; `5ba897be6f859b9a` posix_fs.c:292 function-body unviable->killed-assert; `91df5d6567cb3e25` posix_fs.c:297 relational duplicate->killed-assert; `db2031f85ed358f0` posix_fs.c:302 relational duplicate->killed-assert; `2e4af8bca375288d` posix_fs.c:308 statement-deletion unviable->killed-assert; `f33b37e80970653c` posix_fs.c:316 function-body unviable->killed-assert; `67e09cbab89e04df` posix_fs.c:321 logical unviable->killed-assert; `b3449fce49c79a96` posix_fs.c:322 enum-constant duplicate->killed-assert; `51c5f40c2bbe78f8` posix_fs.c:324 condition duplicate->killed-assert; `29c109a67e66e7c8` posix_fs.c:331 relational duplicate->killed-assert; `cc5adbebc7d6b259` posix_fs.c:337 relational duplicate->killed-assert; `fd9795df13243ab6` posix_fs.c:349 relational duplicate->killed-assert; `9c228b189b4e75d3` posix_fs.c:350 enum-constant duplicate->killed-assert; `f7c8d77de8bdcfff` posix_fs.c:353 relational duplicate->killed-assert; `d7ed3b1a8d719ab2` posix_fs.c:357 relational duplicate->killed-assert; `ebf4ef701f3e60ca` posix_fs.c:370 enum-constant duplicate->killed-assert; `77d854cc0511b9e4` posix_fs.c:372 condition duplicate->killed-assert; `280380c764839cf3` posix_fs.c:376 relational duplicate->killed-assert; `e89d0f29d6b65cc0` posix_fs.c:388 statement-deletion unviable->killed-assert; `595694fa11b0ac28` posix_fs.c:390 relational duplicate->killed-assert; `dfcbe8dfe7f95898` posix_fs.c:403 function-body unviable->killed-assert; `e4669d6f7316a132` posix_fs.c:405 relational duplicate->killed-assert; `f32c72e6f8c1620a` posix_fs.c:406 enum-constant duplicate->killed-assert; `00be9329ee41526d` posix_fs.c:412 enum-constant duplicate->killed-assert; `a717e0ccce5902b4` posix_fs.c:415 relational duplicate->killed-assert; `9ac9c912b160586e` posix_fs.c:419 relational duplicate->killed-assert; `58caff9c93fb30a8` replace.c:15 function-body unviable->killed-assert; `7e8bacd00eaad67e` replace.c:18 relational duplicate->killed-assert; `ff0d854e90779022` replace.c:21 relational duplicate->killed-assert; `95051be0cc7f8caf` replace.c:41 relational duplicate->killed-assert; `821020da1326125a` replace.c:45 relational duplicate->killed-assert; `64e0e5c6becdd201` replace.c:52 function-body unviable->killed-assert; `4f1b1162b5961bd3` replace.c:58 logical unviable->killed-assert; `c2e04afc996f4822` replace.c:59 enum-constant duplicate->killed-assert; `beb6895f779746ef` replace.c:62 relational duplicate->killed-assert; `0ef242e4639f50b1` replace.c:65 statement-deletion unviable->killed-assert; `6fa3e6956c750499` replace.c:67 relational duplicate->killed-assert; `e18d9287507f7724` replace.c:72 relational duplicate->killed-assert; `311bc45ae2330afe` replace.c:76 relational duplicate->killed-assert

(`a->b`: v1's verdict, the engine's class.)

**`standalone = "all"`, the evidence for rule 2.** `equivalent_killed` is empty in all five reports: of the 10 mutants
v1 calls `equivalent`, the schema killed none. Final classes against v1: 2,065 compared, 2,048 agree, 16
*limit-final* and the one *neither*; no *no-standalone-compile* (every mutant was compiled). The 16th *limit-final*
is `9610c80d99a8c73f` (jpull.c:303), below.

## Run to run: three mutants near the CPU limit

The schema class of three `jpull` mutants was not the same in the three builds of the T143 engine (new, `"all"`,
`"bisect"`; same code, same tree, one after the other):

| id | where | new | bisect | all |
|---|---|---|---|---|
| `05d4ffc7cfd5f3eb` | jpull.c:287 | killed-limit | killed-assert | killed-limit |
| `9610c80d99a8c73f` | jpull.c:303 | killed-assert | killed-assert | killed-limit |
| `a00af1d83de51437` | jpull.c:360 (statement-deletion) | killed-assert | killed-assert | killed-limit |

Each runs close to its CPU limit (20 x the baseline's CPU time, at least 0.5 s) in its first test: once it ends with a
failed check, once it is stopped. b966d0d5 had the same runs, but sent every limit through the v1 path, whose class was
then stable (`killed-assert`). With rule 1 the final class follows the schema run: always a kill, but `killed-assert`
or `killed-limit` by the build, and the kill action's output differs between builds (a cache miss downstream on the
farm). Not changed here (the limit rule stays, contract "Not in this task"); the owner may want to know that
"killed-limit" for a mutant near the limit is not reproducible.

## Finding the mutants that break the schema compile: diagnostics against bisection

Both searches found the same `schema-unviable` sets in all five modules (4, 14, 8, 9, 15 mutants). Schema compiles per
source (the first, failing compile included, and the final one):

| Module | source | diagnostics: compiles (mutants blamed per round) | bisection: compiles |
|---|---|---:|---:|
| `lk/audit` | audit.c | 1 | 1 |
| | encode.c | 2 (3) | 27 |
| | parse.c | 2 (1) | 10 |
| `relay/frame` | frame.c | 2 (14) | 117 |
| `lib/ds/fmap` | fmap.c | 2 (8) | 66 |
| `lib/fmt/jpull` | jpull.c | 2 (9) | 75 |
| `lib/io/posix_fs` | ops_at.c | 2 (1) | 10 |
| | posix_fs.c | 2 (13) | 118 |
| | replace.c | 2 (1) | 10 |
| **all** | | **17** | **434** |

`schema_gen` action seconds: 2.0 s with the diagnostics, 22.5 s with bisection (longest action 8.0 s, `posix_fs.c`).
Every offender was found in one round: no error lay outside a wrapper, so no bisection followed. **Chosen: the
diagnostics** (default; `unviable_search = "bisect"` stays as the fallback and for comparison).

## The ten longest actions (item 4)

New defaults, the five modules:

| s | category | action |
|---:|---|---|
| 9.9 | confirm | `posix_fs` `confirm/src/ops_at.c/1aaebcd9b3dcb0e8/g0` |
| 9.6 | schema_kill | `jpull` `src/jpull.c/07af666b4e26b710/g0` |
| 5.0 | schema_kill | `relay/frame` `src/frame.c/12160f5ac47d5971/g0` |
| 5.0 | confirm | `jpull` `confirm/src/jpull.c/241176eea66a6c94/g0` |
| 4.4 | schema_kill | `jpull` `src/jpull.c/02da86c7a31a60d5/g0` |
| 4.1 | schema_kill | `fmap` `src/fmap.c/086bb454c64cd22c/g0` |
| 4.0 | schema_kill | `jpull` `src/jpull.c/16be244ed1f6cd8b/g0` |
| 3.8 | schema_kill | `relay/frame` `src/frame.c/fa3e122da2150fbd/g0` |
| 3.5 | schema_kill | `jpull` `src/jpull.c/01090d98d99f278e/g0` |
| 3.5 | schema_kill | `posix_fs` `src/posix_fs.c/795df09232befbd0/g0` |

None is longer than 60 s, so no proposal is needed on this footing. At b966d0d5 the five longest were all confirm
actions (77.4 s and 56.2 s `posix_fs`, 39.9 s and 36.7 s `fmap`, 39.6 s `posix_fs`): v1 runs of mutants the schema had
stopped at a limit, which rule 1 removes. The orchestrator's 558 s and 457 s confirm actions of `lib/io/tls_stream` are
the same kind (limits paid again in the v1 path); not measured here.

## What the numbers say

1. **Both rules do what they were meant to.** The v1 path no longer pays the limits again (290 s to 27 s) and the
   standalone compiles shrink to the mutants the v1 path needs (247 s to 8 s). What is left is the kill stage (79% of
   the new total), which neither rule touches.
2. **The cost is in the verdict, and it is visible.** 15 `killed-limit` mutants are `killed-assert` in v1 (none a v1
   survivor on these modules; the self-test fixture `lazy_sum` shows that one can be), and 198 mutants v1 does not run
   are `killed-assert`. Every one is listed above by id with its rule; `summary.killed_limit`,
   `killed_without_standalone` and `compare`'s `by_rule` count them in every report.
3. **On the orchestrator's footing** the contract expects about 8,500 of 15,170 action-seconds. These five modules
   are heavier on the v1 path than the average module (39% of b966d0d5's time, against 33% in the orchestrator's
   tree), so their -69% is likely more than the whole tree will show; the 192-module build decides.
