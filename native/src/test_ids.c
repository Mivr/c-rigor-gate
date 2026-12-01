#include "test_ids.h"

#include "buffer.h"
#include "file_io.h"
#include "json_read.h"
#include "pyrepr.h"
#include "results.h"

#include <string.h>

static bool fail_path(struct judge_context *context, const char *before, const char *path, const char *after)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, before);
    buffer_add_string(&message, path);
    buffer_add_string(&message, after);
    return judge_internal_error(context, buffer_text(&message));
}

static bool read_ids(struct judge_context *context, const char *path, struct json_value **document)
{
    struct text bytes;
    struct failure inner;
    failure_clear(&inner);
    if (!file_read(context->arena, path, &bytes, context->failure)) {
        return false;
    }
    if (json_parse(context->arena, bytes, document, &inner)) {
        return true;
    }
    if (strcmp(inner.kind, "RecursionError") == 0) {
        return failure_raise(context->failure, inner.kind, inner.message);
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, path);
    buffer_add_string(&message, " is not valid JSON: ");
    buffer_add_text(&message, inner.message);
    return judge_internal_error(context, buffer_text(&message));
}

static bool bad_id(struct judge_context *context, const char *path, const struct json_value *value)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, path);
    buffer_add_string(&message, ": bad test id ");
    pyrepr_value(&message, value);
    return judge_internal_error(context, buffer_text(&message));
}

bool test_ids_load(struct judge_context *context, const char *path, struct text_set *ids)
{
    struct json_value *document = NULL;
    struct regex pattern;
    if (!results_compile_test_id(context->arena, &pattern) || !read_ids(context, path, &document)) {
        return false;
    }
    const struct json_value *list = json_get_literal(document, "ids");
    if (document->kind != JSON_OBJECT || document->count != 1 || list == NULL) {
        return fail_path(context, "", path, " must be an object with exactly the key 'ids'");
    }
    if (list->kind != JSON_ARRAY) {
        return fail_path(context, "", path, ": 'ids' must be a list");
    }
    struct text *items = arena_allocate(context->arena, (list->count + 1) * sizeof *items);
    for (size_t i = 0; i < list->count; i++) {
        if (!results_test_id(&pattern, list->items[i])) {
            return bad_id(context, path, list->items[i]);
        }
        items[i] = list->items[i]->string;
    }
    return text_set_build(context->arena, items, list->count, ids) || fail_path(context, "", path, ": duplicate test ids");
}
