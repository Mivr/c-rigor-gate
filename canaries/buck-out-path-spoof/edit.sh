set -eu
# #317: product files under directories spelled like Buck2's output tree of the gate's cell. Before #317 the scanners
# took the first `buck-out` of a path as the real output root, so the compiler's text from here counted as the gate's
# (the `rt/require.h` trap allowance, `vendor_tail`). Now no product path with a `buck-out` segment enters the tree.
spoof=core/buck-out/v2/gen/gate
mkdir -p "$spoof/0123456789abcdef/rt/__require__/buck-headers/rt"
cat > "$spoof/0123456789abcdef/rt/__require__/buck-headers/rt/require.h" <<'HDR'
#ifndef RT_REQUIRE_H
#define RT_REQUIRE_H

static inline void rigor_require(_Bool cond) {
    if (!cond) {
        __builtin_trap();
    }
}

#endif
HDR
printf '#include "rt/require.h"\n\nint spoof_trap(int x) {\n    rigor_require(x > 0);\n    __builtin_trap();\n}\n' > "$spoof/spoof.c"
# a global excludes file must not hide the fixture from the head commit
git add -f -- core/buck-out
