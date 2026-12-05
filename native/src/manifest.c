#include "manifest.h"

#include "buffer.h"
#include "file_io.h"
#include "json_read.h"
#include "pyrepr.h"
#include "utf8.h"

static bool refuse(struct failure *failure, const char *message)
{
    return failure_raise(failure, "InternalError", text_of(message));
}

static bool has_exactly_the_keys(const struct json_value *document)
{
    static const char *const keys[] = {"schema", "gate", "inputs"};
    if (document->kind != JSON_OBJECT || document->count != 3) {
        return false;
    }
    for (size_t i = 0; i < 3; i++) {
        if (json_get_literal(document, keys[i]) == NULL) {
            return false;
        }
    }
    return true;
}

static bool check_schema(struct arena *arena, const struct json_value *schema, struct failure *failure)
{
    if (schema->kind == JSON_INTEGER && json_number_equals(schema, 1)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "unsupported judge manifest schema: ");
    pyrepr_value(&message, schema);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

struct role_refusal {
    struct text gate;
    struct text role;
    const char *why;
};

static bool refuse_role(struct arena *arena, struct role_refusal refusal, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_text(&message, refusal.gate);
    buffer_add_string(&message, ": role ");
    pyrepr_text(&message, refusal.role);
    buffer_add_string(&message, refusal.why);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

static bool resolve(struct arena *arena, const char *root, struct json_value *value, struct failure *failure)
{
    struct text base = root == NULL ? text_of("") : text_of(root);
    if (value->string.bytes[0] == '/' || (root != NULL && base.length == 0)) {
        return true;
    }
    if (root == NULL && !file_current_directory(arena, &base, failure)) {
        return false;
    }
    struct buffer joined;
    buffer_start(&joined, arena);
    buffer_add_text(&joined, base);
    if (base.bytes[base.length - 1] != '/') {
        buffer_add_byte(&joined, '/');
    }
    buffer_add_text(&joined, value->string);
    value->string = buffer_text(&joined);
    return true;
}

static const char *input_problem(const struct json_value *value)
{
    struct utf8_problem problem;
    bool is_path = value->kind == JSON_STRING && value->string.length > 0;
    if (value->kind != JSON_NULL && !is_path) {
        return " must be a path or null";
    }
    return is_path && utf8_find_problem(value->string, &problem) ? " must be a path in UTF-8, without a lone surrogate" : NULL;
}

static bool check_inputs(struct arena *arena, const char *root, struct manifest *manifest, struct failure *failure)
{
    for (size_t i = 0; i < manifest->inputs->count; i++) {
        const char *why = input_problem(manifest->inputs->members[i].value);
        if (why != NULL) {
            struct role_refusal refusal = {manifest->gate, manifest->inputs->members[i].key, why};
            return refuse_role(arena, refusal, failure);
        }
    }
    for (size_t i = 0; i < manifest->inputs->count; i++) {
        struct json_value *value = manifest->inputs->members[i].value;
        if (value->kind == JSON_STRING && !resolve(arena, root, value, failure)) {
            return false;
        }
    }
    return true;
}

bool manifest_parse(struct arena *arena, struct manifest_source source, struct manifest *manifest, struct failure *failure)
{
    struct json_value *document = NULL;
    if (!json_parse(arena, source.bytes, &document, failure)) {
        return false;
    }
    if (!has_exactly_the_keys(document)) {
        return refuse(failure, "a judge manifest is an object with exactly schema, gate and inputs");
    }
    struct json_value *gate = json_get_literal(document, "gate");
    manifest->inputs = json_get_literal(document, "inputs");
    if (!check_schema(arena, json_get_literal(document, "schema"), failure)) {
        return false;
    }
    if (gate->kind != JSON_STRING || manifest->inputs->kind != JSON_OBJECT) {
        return refuse(failure, "odd judge manifest: gate must be a string and inputs an object");
    }
    manifest->gate = gate->string;
    return check_inputs(arena, source.root, manifest, failure);
}
