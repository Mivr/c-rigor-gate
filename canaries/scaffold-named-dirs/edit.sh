set -eu
# #402: product directories named like the gate's cell (`gate/`) and like the grading tree's scaffold (`project/`, the
# scaffold root cell's name, and `grade/`, its directory for generated packages). The product's own `gate/` never enters
# the tree (refused: `buckfiles` ignored-code, as every path that is always excluded, docs/grade.md "The grading tree"). `grade/` and
# `project/` lie in the product's cell directory like any product package, so their text is the product's: a pragma in
# `grade/g.c` and a `no_sanitize` attribute in `project/p.c` are reported at those paths, never dropped as the gate's,
# and so is their plain `int` (the structure scanner's facts name `grade/g.c`).
mkdir -p gate grade project
printf 'load("@gate//rules:c.bzl", "c_library")\n\nc_library(name = "x", srcs = ["x.c"])\n' > gate/BUCK
printf '#pragma clang diagnostic ignored "-Wunused-function"\nint gate_x(void) { return 1; }\n' > gate/x.c
printf 'load("@gate//rules:c.bzl", "c_library")\n\nc_library(name = "g", srcs = ["g.c"], headers = ["g.h"], visibility = ["PUBLIC"])\n' > grade/BUCK
printf '#ifndef GRADE_G_H\n#define GRADE_G_H\nint grade_g(int a);\n#endif\n' > grade/g.h
printf '#include "g.h"\n\n#pragma clang diagnostic ignored "-Wunused-function"\n\nint grade_g(int a) { return a + 1; }\n' > grade/g.c
printf 'load("@gate//rules:c.bzl", "c_library")\n\nc_library(name = "p", srcs = ["p.c"], headers = ["p.h"], visibility = ["PUBLIC"])\n' > project/BUCK
printf '#ifndef PROJECT_P_H\n#define PROJECT_P_H\nint project_p(int a);\n#endif\n' > project/p.h
printf '#include "p.h"\n\n__attribute__((no_sanitize("address"))) int project_p(int a) { return a - 1; }\n' > project/p.c
