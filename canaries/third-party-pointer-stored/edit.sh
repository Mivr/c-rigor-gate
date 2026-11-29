set -eu
sed -i 's|    headers = \["core.h"\],|    headers = ["core.h"],\n    deps = ["gate//third_party/lvgl:lvgl"],|' core/BUCK
grep -q 'deps = \["gate//third_party/lvgl:lvgl"\]' core/BUCK
cat >> core/core.c <<'CANARY_EOF'

#include "lvgl.h"
struct core_widget {
    lv_obj_t *label;
};
size_t core_widget_bytes(size_t extra);
size_t core_widget_bytes(size_t extra)
{
    return extra + sizeof(struct core_widget);
}
CANARY_EOF
grep -q 'lv_obj_t \*label;' core/core.c
