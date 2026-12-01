set -eu
# #362: the product names a target of the grade's generated packages, in the scaffold cell (`project//grade/<cell>/...`,
# where `structure` writes `gate-structure` and `mutants` writes `gate-mutants`). `buckfiles` refuses every label with a
# cell; a generated target is visible only to the generated packages of its own grade, and none exists while the
# product is built.
sed -i 's|deps = \["//core:core"\],|deps = ["//core:core", "project//grade/product/gate-structure:s_core_core"],|' util/BUCK
grep -q 'project//grade' util/BUCK
