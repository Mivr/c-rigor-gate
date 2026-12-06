#include "catalog_run.h"

#include "directory.h"
#include "file_io.h"

static bool read_head(struct catalog_run *run, struct catalog_sides *sides)
{
    struct arena *arena = run->context->arena;
    const char *path = directory_join(arena, run->tree, sides->item->lock);
    sides->head_problem = text_of("no lock");
    if (!path_lexists(path) || path_is_link(path)) {
        return true;
    }
    if (!file_read(arena, path, &sides->head_bytes, run->context->failure)) {
        return false;
    }
    sides->has_head = catalog_lock_parse(arena, sides->head_bytes, &sides->head, &sides->head_problem);
    if (!sides->has_head) {
        sides->head_bytes = (struct text){NULL, 0};
    }
    return true;
}

static bool read_base(struct catalog_run *run, struct catalog_sides *sides)
{
    struct judge_context *context = run->context;
    const struct json_value *base = json_get(run->base_locks, sides->item->lock);
    struct text problem = {"", 0};
    if (base == NULL) {
        return catalog_refuse(context, "the merge-base locks have no entry for ", sides->item->lock);
    }
    if (base->kind == JSON_NULL) {
        return true;
    }
    if (base->kind != JSON_STRING) {
        return catalog_refuse(context, "a merge-base lock is not a text or null: ", sides->item->lock);
    }
    sides->has_base = catalog_lock_parse(context->arena, base->string, &sides->base, &problem);
    return sides->has_base || catalog_refuse(context, "the merge-base lock is not a lock: ", sides->item->lock);
}

bool catalog_read_locks(struct catalog_run *run, struct catalog_sides *sides)
{
    return read_head(run, sides) && read_base(run, sides);
}
