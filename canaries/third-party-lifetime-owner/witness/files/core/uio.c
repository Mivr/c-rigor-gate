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
