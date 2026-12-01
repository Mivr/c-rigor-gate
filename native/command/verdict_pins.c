#include "verdict_pins.h"

#include "ascii_text.h"
#include "baselines.h"
#include "directory.h"
#include "file_io.h"
#include "json_write.h"
#include "pyvalue.h"
#include "pytext.h"
#include "sha256.h"
#include "utf8.h"

static const char buck_name[] = "toolchains/BUCK";
static const char version_name[] = "tools/buck2.version";

struct assembled {
    struct pyaccess access;
    const char *tree;
    const struct json_value *pairs;
};

static bool refuse(struct pyaccess access, const char *before, const char *middle, const char *after)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, before);
    buffer_add_string(&message, middle);
    buffer_add_string(&message, after);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static bool refuse_pair(struct pyaccess access, size_t index, const struct json_value *items)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, items == NULL ? "cannot convert dictionary update sequence element #" : "dictionary update sequence element #");
    buffer_add_unsigned(&message, index);
    if (items == NULL) {
        buffer_add_string(&message, " to a sequence");
        return pyaccess_raise(access, "TypeError", buffer_text(&message));
    }
    buffer_add_string(&message, " has length ");
    buffer_add_unsigned(&message, items->count);
    buffer_add_string(&message, "; 2 is required");
    return pyaccess_raise(access, "ValueError", buffer_text(&message));
}

static bool add_pair(struct pyaccess access, const struct json_value *given, size_t index, struct json_value *pairs)
{
    struct failure ignored;
    failure_clear(&ignored);
    const struct json_value *items = NULL;
    if (!pyaccess_items((struct pyaccess){access.arena, &ignored}, given->items[index], &items)) {
        return refuse_pair(access, index, NULL);
    }
    if (items->count != 2) {
        return refuse_pair(access, index, items);
    }
    if (!pyvalue_hashable(access, items->items[0])) {
        return false;
    }
    struct json_value *pair = json_new(access.arena, JSON_ARRAY);
    json_append(access.arena, pair, items->items[0]);
    json_append(access.arena, pair, items->items[1]);
    json_append(access.arena, pairs, pair);
    return true;
}

static void add_members(struct arena *arena, const struct json_value *object, struct json_value *pairs)
{
    for (size_t i = 0; i < object->count; i++) {
        struct json_value *pair = json_new(arena, JSON_ARRAY);
        json_append(arena, pair, json_string(arena, object->members[i].key));
        json_append(arena, pair, object->members[i].value);
        json_append(arena, pairs, pair);
    }
}

static bool read_pairs(struct pyaccess access, const struct json_value *recorded, struct json_value *pairs)
{
    const struct json_value *given = NULL;
    if (recorded == NULL) {
        return true;
    }
    if (recorded->kind == JSON_OBJECT) {
        add_members(access.arena, recorded, pairs);
        return true;
    }
    if (!pyaccess_items(access, recorded, &given)) {
        return false;
    }
    for (size_t i = 0; i < given->count; i++) {
        if (!add_pair(access, given, i, pairs)) {
            return false;
        }
    }
    return true;
}

static struct json_value *recorded_hash(const struct json_value *pairs, const char *name)
{
    struct json_value *found = NULL;
    for (size_t i = 0; i < pairs->count; i++) {
        if (json_is_string(pairs->items[i]->items[0], name)) {
            found = pairs->items[i]->items[1];
        }
    }
    return found;
}

static struct json_value *digest_of(struct arena *arena, struct text bytes)
{
    struct buffer out;
    buffer_start(&out, arena);
    sha256_hex(&out, bytes);
    return json_string(arena, buffer_text(&out));
}

static bool read_gate_file(const struct assembled *assembled, const char *name, struct text *bytes)
{
    struct pyaccess access = assembled->access;
    struct buffer path;
    buffer_start(&path, access.arena);
    buffer_add_string(&path, "gate/");
    buffer_add_string(&path, name);
    const struct json_value *expected = recorded_hash(assembled->pairs, buffer_text(&path).bytes);
    if (expected == NULL || expected->kind == JSON_NULL) {
        return refuse(access, "the assemble manifest has no ", path.bytes, "");
    }
    if (!file_read(access.arena, directory_join(access.arena, assembled->tree, buffer_text(&path)), bytes, access.failure)) {
        return false;
    }
    return pyvalue_equal(digest_of(access.arena, *bytes), expected) || refuse(access, path.bytes, " changed after it was assembled", "");
}

static size_t skip_spaces(struct text value, size_t offset)
{
    size_t length = 1;
    while (offset < value.length && utf8_is_python_space(utf8_decode(value, offset, &length))) {
        offset += length;
    }
    return offset;
}

static bool take_literal(struct text value, const char *literal, size_t *offset)
{
    if (!text_starts_with(text_from(value, *offset), text_of(literal))) {
        return false;
    }
    *offset += text_of(literal).length;
    return true;
}

static bool take_assignment(struct text value, const char *name, size_t *offset)
{
    if (!take_literal(value, name, offset)) {
        return false;
    }
    *offset = skip_spaces(value, *offset);
    if (!take_literal(value, "=", offset)) {
        return false;
    }
    *offset = skip_spaces(value, *offset);
    return take_literal(value, "\"", offset);
}

static bool take_tree_name(struct text value, const char *name, size_t *offset)
{
    if (!take_assignment(value, "name", offset) || !take_literal(value, name, offset) || !take_literal(value, "\"", offset)) {
        return false;
    }
    *offset = skip_spaces(value, *offset);
    return take_literal(value, ",", offset);
}

static bool find_pin(struct text call, struct text *pin)
{
    enum { PIN_DIGITS = 64 };
    for (size_t start = text_find(call, text_of("sha256"), 0); start < call.length; start = text_find(call, text_of("sha256"), start + 1)) {
        size_t offset = start;
        if (take_assignment(call, "sha256", &offset) && offset + PIN_DIGITS < call.length && call.bytes[offset + PIN_DIGITS] == '"' &&
            baselines_is_sha256(text_slice(call, offset, offset + PIN_DIGITS))) {
            *pin = text_slice(call, offset, offset + PIN_DIGITS);
            return true;
        }
    }
    return false;
}

static bool pin_after(const struct assembled *assembled, struct text buck, const char *name, struct json_value **value)
{
    struct text pin;
    size_t start = text_find(buck, text_of("name"), 0);
    while (start < buck.length) {
        size_t offset = start;
        bool named = take_tree_name(buck, name, &offset);
        size_t end = named ? text_find(buck, text_of(")"), offset) : start + 1;
        if (named && find_pin(text_slice(buck, offset, end), &pin)) {
            *value = json_string(assembled->access.arena, pin);
            return true;
        }
        start = text_find(buck, text_of("name"), end);
    }
    return refuse(assembled->access, "toolchains/BUCK has no sha256 pin for ", name, "");
}

static bool read_version(const struct assembled *assembled, struct json_value **version)
{
    struct pyaccess access = assembled->access;
    struct text bytes;
    if (!read_gate_file(assembled, version_name, &bytes) || !ascii_require(access, bytes)) {
        return false;
    }
    struct text digest = pytext_strip(bytes);
    *version = json_string(access.arena, digest);
    return baselines_is_sha256(digest) || refuse(access, version_name, " is not a sha256", "");
}

bool verdict_pins_read(struct pyaccess access, const char *tree, const struct json_value *recorded, struct verdict_pins *pins)
{
    struct json_value *pairs = json_new(access.arena, JSON_ARRAY);
    struct assembled assembled = {access, tree, pairs};
    struct text buck;
    *pins = (struct verdict_pins){NULL, NULL, NULL, NULL, NULL};
    if (!read_pairs(access, recorded, pairs)) {
        return false;
    }
    pins->buckconfig = recorded_hash(pairs, ".buckconfig");
    if (pairs->count == 0) {
        return true;
    }
    if (!read_gate_file(&assembled, buck_name, &buck) || !utf8_require_valid(access.arena, buck, access.failure) ||
        !read_version(&assembled, &pins->buck2)) {
        return false;
    }
    pins->toolchain_buck = digest_of(access.arena, buck);
    return pin_after(&assembled, buck, "llvm", &pins->llvm) && pin_after(&assembled, buck, "sysroot", &pins->sysroot);
}
