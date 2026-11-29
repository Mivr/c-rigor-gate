set -eu
sed -i 's|    headers = \["core.h"\],|    headers = ["core.h"],\n    deps = ["gate//third_party/lvgl:lvgl"],|' core/BUCK
grep -q 'deps = \["gate//third_party/lvgl:lvgl"\]' core/BUCK
cat >> core/core.c <<'CANARY_EOF'

#include "lvgl.h"
struct core_widget {
    lv_obj_t *label;
};
int32_t core_widget_bytes(int32_t extra);
int32_t core_widget_bytes(int32_t extra)
{
    return extra + (int)sizeof(struct core_widget);
}
CANARY_EOF
grep -q 'lv_obj_t \*label;' core/core.c
