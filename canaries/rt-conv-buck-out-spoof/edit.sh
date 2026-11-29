set -eu
# T069, round 2 finding 1 of #313: a product source and a copy of the checked-conversions header under directories
# spelled like Buck2's output tree of the gate's cell. Before #317 the structure scanner took the first `buck-out` of a
# path as the real output root, so the casts written here counted as the gate's (the drop that keeps `rt/conv.h`'s own
# casts out of `unchecked-narrowing-cast`). Now no product path with a `buck-out` segment enters the tree.
spoof=core/buck-out/v2/gen/gate
mkdir -p "$spoof/0123456789abcdef/rt/__conv__/buck-headers/rt"
cat > "$spoof/0123456789abcdef/rt/__conv__/buck-headers/rt/conv.h" <<'HDR'
#ifndef RT_CONV_H
#define RT_CONV_H

#include <stddef.h>
#include <stdint.h>

static inline uint16_t spoof_to_u16(size_t value) {
    return (uint16_t)value;
}

#endif
HDR
printf '#include <stddef.h>\n#include <stdint.h>\n\n#include "rt/conv.h"\n\nuint16_t spoof_len16(size_t len);\nuint16_t spoof_len16(size_t len) {\n    return (uint16_t)(spoof_to_u16(len) + (uint16_t)len);\n}\n' > "$spoof/spoof.c"
# a global excludes file must not hide the fixture from the head commit
git add -f -- core/buck-out
