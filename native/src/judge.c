#include "judge.h"

#include "buffer.h"
#include "file_io.h"
#include "json_read.h"
#include "pyrepr.h"
#include "toml_read.h"

bool judge_internal_error(struct judge_context *context, struct text message)
{
    return failure_raise(context->failure, "InternalError", message);
}

bool judge_path(struct judge_context *context, const char *role, const char **path)
{
    struct json_value *value = json_get_literal(context->manifest->inputs, role);
    if (value != NULL && value->kind == JSON_STRING) {
        *path = arena_copy(context->arena, value->string.bytes, value->string.length);
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_text(&message, context->manifest->gate);
    buffer_add_string(&message, value == NULL ? ": the manifest has no role " : ": the manifest leaves ");
    pyrepr_text(&message, text_of(role));
    buffer_add_string(&message, value == NULL ? "" : " null");
    return judge_internal_error(context, buffer_text(&message));
}

bool judge_read_json(struct judge_context *context, const char *path, struct json_value **document)
{
    struct text bytes;
    return file_read(context->arena, path, &bytes, context->failure) &&
           json_parse(context->arena, bytes, document, context->failure);
}

bool judge_read_toml(struct judge_context *context, const char *path, size_t extra_frames, struct json_value **document)
{
    struct toml_input input = {{"", 0}, extra_frames};
    return file_read(context->arena, path, &input.bytes, context->failure) &&
           toml_parse_deeper(context->arena, input, document, context->failure);
}

struct pyaccess judge_access(const struct judge_context *context)
{
    struct pyaccess access = {context->arena, context->failure};
    return access;
}

struct json_value *judge_finding(struct judge_context *context, const char *rule, enum severity severity)
{
    return result_add_finding(context->arena, context->result, rule, severity);
}

void judge_add_output(struct judge_context *context, const char *name, struct text bytes)
{
    struct judge_output output = {name, bytes};
    context->outputs[context->output_count++] = output;
}

bool judge_error_value(struct judge_context *context, const char *before, const struct json_value *value)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, before);
    pyrepr_value(&message, value);
    return judge_internal_error(context, buffer_text(&message));
}

bool judge_module_error(struct judge_context *context, struct text label, const char *why)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "policy: module ");
    buffer_add_text(&message, label);
    buffer_add_string(&message, why);
    return judge_internal_error(context, buffer_text(&message));
}

bool judge_error_joined(struct judge_context *context, const char *first, const char *second, struct text third)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, first);
    buffer_add_string(&message, second);
    buffer_add_text(&message, third);
    return judge_internal_error(context, buffer_text(&message));
}

struct json_value *judge_target_finding(struct judge_context *context, const char *rule, struct text target)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_text(context->arena, finding, "target", target);
    return finding;
}
