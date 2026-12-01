#include "grade_policy.h"

#include "buffer.h"
#include "file_io.h"

#include <string.h>

static bool caught(const struct toml_wrap *wrap, const struct failure *inner)
{
    if (!wrap->decode_errors_only) {
        return failure_is_value_error(inner);
    }
    return strcmp(inner->kind, "TOMLDecodeError") == 0 || strcmp(inner->kind, "UnicodeDecodeError") == 0;
}

bool grade_policy_toml(struct judge_context *context, const struct toml_wrap *wrap, struct toml_input input,
                       struct json_value **document)
{
    struct failure inner;
    failure_clear(&inner);
    if (toml_parse_deeper(context->arena, input, document, &inner)) {
        return true;
    }
    if (!caught(wrap, &inner)) {
        return failure_raise(context->failure, inner.kind, inner.message);
    }
    return judge_error_joined(context, wrap->name, wrap->what, inner.message);
}

bool grade_policy_load(struct judge_context *context, struct grade_policy_source source, struct json_value **document)
{
    struct toml_input input = {{"", 0}, source.extra_frames};
    struct toml_wrap wrap = {source.path, " is not valid TOML: ", false};
    if (!file_is_regular(source.path)) {
        return judge_error_joined(context, "missing ", source.path, text_of(""));
    }
    return file_read(context->arena, source.path, &input.bytes, context->failure) &&
           grade_policy_toml(context, &wrap, input, document);
}

bool grade_policy_module_tables(struct judge_context *context, const struct json_value *document, const struct json_value **tables)
{
    const struct json_value *modules = json_get_literal(document, "module");
    bool tabular = modules == NULL || modules->kind == JSON_OBJECT;
    for (size_t i = 0; tabular && modules != NULL && i < modules->count; i++) {
        tabular = modules->members[i].value->kind == JSON_OBJECT;
    }
    if (!tabular) {
        return judge_internal_error(context, text_of("policy: [module] must be a table of tables"));
    }
    *tables = modules != NULL ? modules : json_new(context->arena, JSON_OBJECT);
    return true;
}

bool grade_policy_labels(struct judge_context *context, const struct json_value *document, struct text_set *labels)
{
    const struct json_value *tables = NULL;
    if (!grade_policy_module_tables(context, document, &tables)) {
        return false;
    }
    struct text *names = arena_allocate(context->arena, (tables->count + 1) * sizeof *names);
    for (size_t i = 0; i < tables->count; i++) {
        names[i] = tables->members[i].key;
    }
    text_set_build(context->arena, names, tables->count, labels);
    return true;
}
