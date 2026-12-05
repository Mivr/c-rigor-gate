#include "decoupling_run.h"

#include "gitfacts.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "pyvalue.h"

#include <string.h>

enum { BASE_FRAMES = 1 };

struct base_files {
    struct judge_context *context;
    struct gitfacts facts;
    const struct json_value *files;
};

static bool path_texts(struct pyaccess access, struct json_value *const *items, struct text_list *paths)
{
    for (size_t i = 0; i < paths->count; i++) {
        if (items[i]->kind != JSON_STRING) {
            return pyaccess_raise_typed(access, "expected str, bytes or os.PathLike object, not ", items[i], "");
        }
        paths->items[i] = items[i]->string;
    }
    return true;
}

bool decoupling_paths(struct pyaccess access, const struct json_value *value, struct text_list *paths)
{
    const struct json_value *items = NULL;
    if (!pyaccess_items(access, value, &items)) {
        return false;
    }
    struct json_value **sorted = arena_allocate(access.arena, (items->count + 1) * sizeof *sorted);
    if (items->count > 0) {
        memcpy(sorted, items->items, items->count * sizeof *sorted);
    }
    *paths = (struct text_list){arena_allocate(access.arena, (items->count + 1) * sizeof *paths->items), items->count};
    return pyvalue_sort(access, sorted, items->count) && path_texts(access, sorted, paths);
}

static bool read_base(void *state, struct text path, struct text *bytes)
{
    struct base_files *base = state;
    struct pyaccess access = judge_access(base->context);
    struct json_value *blob = NULL;
    bool listed = false;
    if (!pycheck_contains_text(access, base->files, path, &listed)) {
        return false;
    }
    if (!listed) {
        return judge_error_joined(base->context, "the git facts hold no merge-base bytes of ", "", path);
    }
    return pyaccess_key_text(access, base->files, path, &blob) && gitfacts_blob(access, &base->facts, blob, bytes);
}

static bool raise_stored(struct judge_context *context, const struct json_value *frozen)
{
    struct json_value *error = NULL;
    struct buffer message;
    buffer_start(&message, context->arena);
    if (!pyaccess_key(judge_access(context), frozen, "error", &error)) {
        return false;
    }
    pystr_value(&message, error);
    return judge_internal_error(context, buffer_text(&message));
}

static bool frozen_model(struct judge_context *context, struct base_files *base, const struct json_value **frozen)
{
    const char *path = NULL;
    bool failed = false;
    if (!judge_path(context, "gitfacts", &path) || !gitfacts_load(context->arena, path, &base->facts, context->failure)) {
        return false;
    }
    *frozen = json_get_literal(base->facts.document, "frozen");
    if ((*frozen)->kind == JSON_NULL) {
        return judge_internal_error(context, text_of("the git facts hold no merge-base model"));
    }
    if (!pycheck_contains(judge_access(context), *frozen, "error", &failed)) {
        return false;
    }
    return !failed || raise_stored(context, *frozen);
}

bool decoupling_base_model(struct judge_context *context, bool builds_read, struct decoupling_model *model)
{
    struct pyaccess access = judge_access(context);
    struct base_files *base = arena_allocate(context->arena, sizeof *base);
    struct decoupling_tree tree = {{NULL, 0}, read_base, base, context->failure, BASE_FRAMES, builds_read};
    const struct json_value *frozen = NULL;
    struct json_value *files = NULL;
    struct json_value *paths = NULL;
    base->context = context;
    if (!frozen_model(context, base, &frozen) || !pyaccess_key(access, frozen, "files", &files) ||
        !pyaccess_key(access, frozen, "paths", &paths) || !decoupling_paths(access, paths, &tree.paths)) {
        return false;
    }
    base->files = files;
    return decoupling_model_load(context->arena, &tree, model);
}
