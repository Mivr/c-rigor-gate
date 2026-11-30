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
    exported_deps = ["gate//third_party/lvgl:lvgl"],
    visibility = ["PUBLIC"],
)

c_test(name = "uio_test", srcs = ["uio_test.c"], deps = [":uio", "gate//third_party/lvgl:lvgl"])
CANARY_EOF
cat > core/uio.h <<'CANARY_EOF'
#ifndef UIO_H
#define UIO_H

#include <stdint.h>

#include "lvgl.h"

struct uio_scene {
    lv_obj_t *screen;
};

void uio_scene_rebuild(struct uio_scene *scene);
int32_t uio_scene_count(int32_t screens);

#endif
CANARY_EOF
cat > core/uio.c <<'CANARY_EOF'
#include "uio.h"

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
#include <stddef.h>
#include <stdint.h>

#include "ctest/ctest.h"
#include "lvgl.h"
#include "lvgl_gate.h"
#include "uio.h"

static uint64_t g_pool[LV_MEM_SIZE / 8];
static uint8_t g_frame[LVGL_GATE_TEST_BUF_BYTES(8, 8)];
static lv_draw_buf_t g_draw_buf;

static uint32_t live_allocations(void)
{
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    return mon.used_cnt;
}

static void t_count(ctest_t *t)
{
    CHECK_EQ_I64(t, uio_scene_count(2), 3);
    CHECK_EQ_I64(t, uio_scene_count(0), 1);
    CHECK_EQ_I64(t, uio_scene_count(-4), 0);
}

static void t_rebuild(ctest_t *t)
{
    struct uio_scene scene = {NULL};
    uint32_t steady;
    lvgl_gate_set_pool(g_pool, sizeof g_pool);
    lv_init();
    CHECK(t, lvgl_gate_test_display_create(8, 8, g_frame, sizeof g_frame, &g_draw_buf) != NULL);
    uio_scene_rebuild(&scene);
    CHECK(t, scene.screen != NULL);
    uio_scene_rebuild(&scene);
    steady = live_allocations();
    uio_scene_rebuild(&scene);
    CHECK(t, scene.screen != NULL);
    CHECK_EQ_U64(t, live_allocations(), steady);
}

CTEST_SUITE("uio", { "count", t_count }, { "rebuild", t_rebuild })
CANARY_EOF
