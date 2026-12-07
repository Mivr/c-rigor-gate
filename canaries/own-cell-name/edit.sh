set -eu
# #418: the product names its own root cell, as Simple's .buckconfig does. The grade gives the product cell that name, so
# __FILE__ of a header that another package includes through Buck2's header tree spells it as the product's own build does.
cat > .buckconfig <<'EOT'
[cells]
  simple = .
  root = gate
  prelude = prelude
  toolchains = gate/toolchains
  none = none

[cell_aliases]
  gate = root
  config = prelude
  ovr_config = prelude
  fbcode = none
  fbsource = none
  fbcode_macros = none
  buck = none

[external_cells]
  prelude = bundled
EOT
cat >> core/core.h <<'EOT'

_Static_assert(sizeof(__FILE__) == sizeof("simple/core/core.h") || sizeof(__FILE__) == sizeof("core/core.h"), "__FILE__ is as in the own build");
EOT
cat >> core/core_test.c <<'EOT'

_Static_assert(sizeof(__FILE__) == sizeof("core/core_test.c"), "__FILE__ is the product-relative path");
EOT
