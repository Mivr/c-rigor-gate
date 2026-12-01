#include "structure_data.h"

#include "buffer.h"

bool structure_text(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text *text)
{
    if (value->kind != JSON_STRING || value->string.length == 0) {
        return facts_fail_with(reader, what, " must be a non-empty string");
    }
    *text = value->string;
    return true;
}

bool structure_boolean(const struct facts_reader *reader, const struct json_value *value, const char *what, bool *truth)
{
    if (value->kind != JSON_TRUE && value->kind != JSON_FALSE) {
        return facts_fail_with(reader, what, " must be a boolean");
    }
    *truth = value->kind == JSON_TRUE;
    return true;
}

bool structure_list(const struct facts_reader *reader, const struct json_value *value, const char *what)
{
    return value->kind == JSON_ARRAY || facts_fail_with(reader, what, " must be a list");
}

bool structure_exact(const struct facts_reader *reader, const struct json_value *object, struct name_list keys, const char *what)
{
    if (object->kind == JSON_OBJECT && pycheck_exact_keys(object, keys)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, what);
    buffer_add_string(&message, " must be an object with exactly the keys ");
    pycheck_sorted_names(&message, keys);
    return facts_fail_text(reader, buffer_text(&message));
}

static bool keys_fit(const struct json_value *object, const struct key_spec *spec)
{
    for (size_t i = 0; i < spec->required.count; i++) {
        if (json_get_literal(object, spec->required.names[i]) == NULL) {
            return false;
        }
    }
    for (size_t i = 0; i < object->count; i++) {
        struct text key = object->members[i].key;
        if (!pycheck_name_in(key, spec->required) && !pycheck_name_in(key, spec->optional)) {
            return false;
        }
    }
    return true;
}

bool structure_optional(const struct facts_reader *reader, const struct json_value *object, const struct key_spec *spec)
{
    if (object->kind == JSON_OBJECT && keys_fit(object, spec)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, spec->what);
    buffer_add_string(&message, " must be an object with the keys ");
    pycheck_sorted_names(&message, spec->required);
    buffer_add_string(&message, " and maybe ");
    pycheck_sorted_names(&message, spec->optional);
    return facts_fail_text(reader, buffer_text(&message));
}

static bool canonical(struct text value)
{
    bool open = false;
    for (size_t i = 0; i < value.length && !open; i++) {
        open = value.bytes[i] == '(';
    }
    return open && value.bytes[value.length - 1] == ')';
}

bool structure_type(const struct facts_reader *reader, struct json_value *value, const char *what, const struct text **type)
{
    *type = NULL;
    if (value == NULL || value->kind == JSON_NULL) {
        return true;
    }
    if (value->kind != JSON_STRING || !canonical(value->string)) {
        return facts_fail_with(reader, what, " must be a canonical function type `RET ( PARAMS )` or null");
    }
    *type = &value->string;
    return true;
}
