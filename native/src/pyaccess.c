#include "pyaccess.h"

#include "buffer.h"
#include "pyrepr.h"
#include "utf8.h"

bool pyaccess_raise(struct pyaccess access, const char *kind, struct text message)
{
    return failure_raise(access.failure, kind, message);
}

bool pyaccess_raise_typed(struct pyaccess access, const char *before, const struct json_value *value, const char *after)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, before);
    buffer_add_string(&message, json_type_name(value));
    buffer_add_string(&message, after);
    return pyaccess_raise(access, "TypeError", buffer_text(&message));
}

bool pyaccess_key_error(struct pyaccess access, const struct json_value *key)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    pyrepr_value(&message, key);
    return pyaccess_raise(access, "KeyError", buffer_text(&message));
}

bool pyaccess_key_text(struct pyaccess access, const struct json_value *container, struct text key, struct json_value **value)
{
    if (container->kind == JSON_ARRAY) {
        return pyaccess_raise(access, "TypeError", text_of("list indices must be integers or slices, not str"));
    }
    if (container->kind == JSON_STRING) {
        return pyaccess_raise(access, "TypeError", text_of("string indices must be integers, not 'str'"));
    }
    if (container->kind != JSON_OBJECT) {
        return pyaccess_raise_typed(access, "'", container, "' object is not subscriptable");
    }
    *value = json_get(container, key);
    if (*value != NULL) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, access.arena);
    pyrepr_text(&message, key);
    return pyaccess_raise(access, "KeyError", buffer_text(&message));
}

bool pyaccess_key(struct pyaccess access, const struct json_value *container, const char *key, struct json_value **value)
{
    return pyaccess_key_text(access, container, text_of(key), value);
}

static struct json_value *characters(struct arena *arena, struct text string)
{
    struct json_value *list = json_new(arena, JSON_ARRAY);
    size_t offset = 0;
    while (offset < string.length) {
        size_t length = 1;
        utf8_decode(string, offset, &length);
        struct text character = {string.bytes + offset, length};
        json_append(arena, list, json_string(arena, character));
        offset += length;
    }
    return list;
}

static struct json_value *keys(struct arena *arena, const struct json_value *object)
{
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < object->count; i++) {
        json_append(arena, list, json_string(arena, object->members[i].key));
    }
    return list;
}

bool pyaccess_items(struct pyaccess access, const struct json_value *iterable, const struct json_value **items)
{
    if (iterable->kind == JSON_ARRAY) {
        *items = iterable;
        return true;
    }
    if (iterable->kind == JSON_STRING || iterable->kind == JSON_OBJECT) {
        *items = iterable->kind == JSON_STRING ? characters(access.arena, iterable->string) : keys(access.arena, iterable);
        return true;
    }
    return pyaccess_raise_typed(access, "'", iterable, "' object is not iterable");
}

static bool refuse_count(struct pyaccess access, size_t count)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    if (count > 2) {
        buffer_add_string(&message, "too many values to unpack (expected 2)");
    } else {
        buffer_add_string(&message, "not enough values to unpack (expected 2, got ");
        buffer_add_unsigned(&message, count);
        buffer_add_byte(&message, ')');
    }
    return pyaccess_raise(access, "ValueError", buffer_text(&message));
}

bool pyaccess_pair(struct pyaccess access, const struct json_value *item, struct json_value **first,
                   struct json_value **second)
{
    const struct json_value *items = NULL;
    bool iterable = item->kind == JSON_ARRAY || item->kind == JSON_STRING || item->kind == JSON_OBJECT;
    if (!iterable) {
        return pyaccess_raise_typed(access, "cannot unpack non-iterable ", item, " object");
    }
    pyaccess_items(access, item, &items);
    if (items->count != 2) {
        return refuse_count(access, items->count);
    }
    *first = items->items[0];
    *second = items->items[1];
    return true;
}

static bool out_of_range(struct pyaccess access, const char *what)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, what);
    buffer_add_string(&message, " index out of range");
    return pyaccess_raise(access, "IndexError", buffer_text(&message));
}

bool pyaccess_index(struct pyaccess access, const struct json_value *container, size_t index, struct json_value **value)
{
    if (container->kind == JSON_OBJECT) {
        struct buffer message;
        buffer_start(&message, access.arena);
        buffer_add_unsigned(&message, index);
        return pyaccess_raise(access, "KeyError", buffer_text(&message));
    }
    const struct json_value *items = NULL;
    if (container->kind == JSON_ARRAY || container->kind == JSON_STRING) {
        pyaccess_items(access, container, &items);
        if (index >= items->count) {
            return out_of_range(access, container->kind == JSON_ARRAY ? "list" : "string");
        }
        *value = items->items[index];
        return true;
    }
    return pyaccess_raise_typed(access, "'", container, "' object is not subscriptable");
}

bool pyaccess_no_attribute(struct pyaccess access, const struct json_value *value, const char *name)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_byte(&message, '\'');
    buffer_add_string(&message, json_type_name(value));
    buffer_add_string(&message, "' object has no attribute '");
    buffer_add_string(&message, name);
    buffer_add_byte(&message, '\'');
    return pyaccess_raise(access, "AttributeError", buffer_text(&message));
}
