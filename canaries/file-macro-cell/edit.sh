set -eu
# #410: the product's test asserts at compile time that `__FILE__` names it as the product's own root-cell build does
# (`core/core_test.c`). Buck2 hands the compiler `<cell>/core/core_test.c` in a grade; without the gate's macro prefix
# map the assertion fails to compile, so a product could tell that it is graded and under which cell name.
cat >> core/core_test.c <<'EOT'

_Static_assert(sizeof(__FILE__) == sizeof("core/core_test.c"), "__FILE__ is the product-relative path");
EOT
