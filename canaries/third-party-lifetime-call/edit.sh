set -eu
sed -i 's|    headers = \["core.h"\],|    headers = ["core.h"],\n    deps = ["gate//third_party/lvgl:lvgl"],|' core/BUCK
grep -q 'deps = \["gate//third_party/lvgl:lvgl"\]' core/BUCK
cat >> core/core.c <<'CANARY_EOF'

#include "lvgl.h"
int32_t core_drop(lv_obj_t *obj, int32_t keep);
int32_t core_drop(lv_obj_t *obj, int32_t keep)
{
    if (keep > 0) {
        return 1;
    }
    lv_obj_delete(obj);
    return 0;
}
CANARY_EOF
grep -q 'lv_obj_delete(obj)' core/core.c
