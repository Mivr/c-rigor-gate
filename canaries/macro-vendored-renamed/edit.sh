set -eu
# #332: the widget module renames LVGL's object type before it includes lvgl.h. Every lv_obj_t of LVGL is then my_obj_t,
# so the file-scope pointer below is stored as `my_obj_t`, a name outside LIFETIME_TYPES, and no macro fact of #325 sees
# the real name: the header's text in the unit is already renamed.
sed -i 's|    headers = \["core.h"\],|    headers = ["core.h"],\n    deps = ["gate//third_party/lvgl:lvgl"],|' core/BUCK
grep -q 'deps = \["gate//third_party/lvgl:lvgl"\]' core/BUCK
cat >> core/core.c <<'CANARY_EOF'

#define lv_obj_t my_obj_t
#include "lvgl.h"
static lv_obj_t *const core_button = 0;
uint64_t core_widget_bytes(uint64_t extra);
uint64_t core_widget_bytes(uint64_t extra)
{
    return extra + (uint64_t)(core_button == 0);
}
CANARY_EOF
grep -q '^#define lv_obj_t my_obj_t$' core/core.c
