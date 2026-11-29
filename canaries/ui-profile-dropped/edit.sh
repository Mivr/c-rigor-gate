set -eu
F="$CANARY_DIR/../_sim/files"
mkdir simw
cp "$F/BUCK" simw/BUCK
cp "$F/world.c" simw/world.c
cat >> core/BUCK <<'CANARY_EOF'

# Check 59: uio is the scene owner (owns_ui_objects in the policy); it deletes and re-creates a screen.
c_library(
    name = "uio",
    srcs = ["uio.c"],
    headers = ["uio.h"],
    deps = ["gate//third_party/lvgl:lvgl"],
    visibility = ["PUBLIC"],
)

c_test(name = "uio_test", srcs = ["uio_test.c"], deps = [":uio"])
CANARY_EOF
cat > core/uio.h <<'CANARY_EOF'
#ifndef UIO_H
#define UIO_H

#include <stdint.h>

struct uio_scene;
void uio_scene_rebuild(struct uio_scene *scene);
int32_t uio_scene_count(int32_t screens);

#endif
CANARY_EOF
cat > core/uio.c <<'CANARY_EOF'
#include "uio.h"

#include "lvgl.h"

struct uio_scene {
    lv_obj_t *screen;
};

void uio_scene_rebuild(struct uio_scene *scene)
{
    if (scene->screen != NULL) {
        lv_obj_delete(scene->screen);
    }
    scene->screen = lv_obj_create(NULL);
}

int32_t uio_scene_count(int32_t screens)
{
    if (screens < 0) {
        return 0;
    }
    return screens + 1;
}
CANARY_EOF
cat > core/uio_test.c <<'CANARY_EOF'
#include "ctest/ctest.h"
#include "uio.h"

/* uio_scene_rebuild is deliberately not run (it needs a display): its mutants survive, as info for an L2 module. */
static void t_count(ctest_t *t)
{
    CHECK_EQ_I64(t, uio_scene_count(2), 3);
    CHECK_EQ_I64(t, uio_scene_count(-4), 0);
}

CTEST_SUITE("uio", { "count", t_count })
CANARY_EOF
