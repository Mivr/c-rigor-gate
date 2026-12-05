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

static const struct json_value *base_of(struct catalog_run *run, const struct catalog_item *item)
{
    struct arena *arena = run->context->arena;
    const struct json_value *found = NULL;
    for (size_t i = 0; i < run->base_locks->count; i++) {
        const struct json_value *lock = run->base_locks->items[i];
        if (!text_equal(json_get_literal(lock, "name")->string, item->name)) {
            continue;
        }
        if (text_equal(json_get_literal(lock, "path")->string, item->lock)) {
            found = lock;
            continue;
        }
        bool approved = approvals_covering(&run->approvals, "catalog-move", item->name) != NULL;
        struct json_value *finding = catalog_judge_finding(run, "lock-moved", approved ? SEVERITY_INFO : SEVERITY_ERROR, item->name);
        json_put_literal(arena, finding, "lock", json_string(arena, item->lock));
        json_put_literal(arena, finding, "base_lock", json_string(arena, json_get_literal(lock, "path")->string));
        found = found == NULL ? lock : found;
    }
    return found;
}

static bool read_base(struct catalog_run *run, struct catalog_sides *sides)
{
    struct judge_context *context = run->context;
    const struct json_value *base = base_of(run, sides->item);
    struct text problem = {"", 0};
    if (base == NULL) {
        return true;
    }
    sides->has_base = catalog_lock_parse(context->arena, json_get_literal(base, "text")->string, &sides->base, &problem);
    return sides->has_base || catalog_refuse(context, "the merge-base lock is not a lock: ", json_get_literal(base, "path")->string);
}

bool catalog_read_locks(struct catalog_run *run, struct catalog_sides *sides)
{
    return read_head(run, sides) && read_base(run, sides);
}
