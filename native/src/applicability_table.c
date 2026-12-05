#include "applicability_table.h"

#include "buffer.h"
#include "file_io.h"
#include "json_read.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "profiles.h"
#include "regex.h"

#include <string.h>

enum row_list { ROW_DECLARED, ROW_PROFILES, ROW_TECHNIQUES, ROW_LIST_COUNT };

static const char *const row_keys[] = {"declared", "facts", "kind", "profiles", "techniques"};
static const char *const row_lists[] = {"declared", "profiles", "techniques"};
static const char *const product_kinds[] = {"c_library", "c_binary", "c_sim"};
static const char label_pattern[] = "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+";

struct table_reader {
    struct judge_context *context;
    const char *path;
    struct regex label;
    struct text_set lists[ROW_LIST_COUNT];
};

static bool fail_row(const struct table_reader *reader, struct text label, const char *before, const char *after)
{
    struct buffer message;
    buffer_start(&message, reader->context->arena);
    buffer_add_string(&message, "applicability table ");
    buffer_add_string(&message, reader->path);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, before);
    buffer_add_text(&message, label);
    buffer_add_string(&message, after);
    return judge_internal_error(reader->context, buffer_text(&message));
}

static bool read_document(struct judge_context *context, const char *path, struct json_value **document)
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
    if (!failure_is_value_error(&inner)) {
        return failure_raise(context->failure, inner.kind, inner.message);
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "applicability table ");
    buffer_add_string(&message, path);
    buffer_add_string(&message, " is not valid JSON: ");
    buffer_add_text(&message, inner.message);
    return judge_internal_error(context, buffer_text(&message));
}

static bool sorted_names(struct arena *arena, const struct json_value *value, struct text_set *set)
{
    if (value->kind != JSON_ARRAY) {
        return false;
    }
    set->items = arena_allocate(arena, (value->count + 1) * sizeof *set->items);
    set->count = value->count;
    for (size_t i = 0; i < value->count; i++) {
        if (value->items[i]->kind != JSON_STRING) {
            return false;
        }
        set->items[i] = value->items[i]->string;
        if (i > 0 && text_compare(set->items[i - 1], set->items[i]) >= 0) {
            return false;
        }
    }
    return true;
}

static bool is_fact(const struct json_value *item)
{
    if (item->kind != JSON_ARRAY || item->count != 3) {
        return false;
    }
    for (size_t i = 0; i < 3; i++) {
        if (item->items[i]->kind != JSON_STRING) {
            return false;
        }
    }
    return true;
}

static bool facts_hold(const struct table_reader *reader, struct text label, const struct json_value *facts)
{
    bool valid = facts->kind == JSON_ARRAY;
    for (size_t i = 0; valid && i < facts->count; i++) {
        valid = is_fact(facts->items[i]);
    }
    if (!valid) {
        return fail_row(reader, label, "row ", ": facts must be a list of [profile, rule, detail]");
    }
    const struct text_set *profiles = &reader->lists[ROW_PROFILES];
    bool forced = facts->count > 0 || text_set_has(profiles, text_of("pure"));
    for (size_t i = 0; forced && i < facts->count; i++) {
        forced = text_set_has(profiles, facts->items[i]->items[0]->string);
    }
    if (!forced || !text_set_is_subset(&reader->lists[ROW_DECLARED], profiles)) {
        return fail_row(reader, label, "row ", ": profiles must hold every forced and every declared profile");
    }
    return true;
}

static bool techniques_follow(const struct table_reader *reader)
{
    const char *techniques[TECHNIQUE_COUNT];
    const struct text_set *profiles = &reader->lists[ROW_PROFILES];
    size_t count = profiles_techniques(profiles->items, profiles->count, techniques);
    const struct text_set *listed = &reader->lists[ROW_TECHNIQUES];
    bool equal = count == listed->count;
    for (size_t i = 0; equal && i < count; i++) {
        equal = text_is(listed->items[i], techniques[i]);
    }
    return equal;
}

static bool bad_label(const struct table_reader *reader, struct text label)
{
    struct buffer message;
    buffer_start(&message, reader->context->arena);
    pyrepr_text(&message, label);
    return fail_row(reader, buffer_text(&message), "bad module label ", "");
}

static bool row_shape(const struct table_reader *reader, struct text label, const struct json_value *entry)
{
    struct name_list keys = {row_keys, sizeof row_keys / sizeof row_keys[0]};
    struct name_list kinds = {product_kinds, sizeof product_kinds / sizeof product_kinds[0]};
    if (!regex_fullmatch(&reader->label, label) || label.length < 2 || memcmp(label.bytes, "//", 2) != 0) {
        return bad_label(reader, label);
    }
    if (entry->kind != JSON_OBJECT || !pycheck_exact_keys(entry, keys) || entry->count != keys.count) {
        return fail_row(reader, label, "row ", " must have exactly the keys ['declared', 'facts', 'kind', 'profiles', 'techniques']");
    }
    const struct json_value *kind = json_get_literal(entry, "kind");
    if (kind->kind != JSON_STRING || !pycheck_name_in(kind->string, kinds)) {
        return fail_row(reader, label, "row ", " has a bad kind");
    }
    return true;
}

static bool check_row(struct table_reader *reader, struct text label, const struct json_value *entry)
{
    if (!row_shape(reader, label, entry)) {
        return false;
    }
    for (size_t i = 0; i < ROW_LIST_COUNT; i++) {
        if (!sorted_names(reader->context->arena, json_get_literal(entry, row_lists[i]), &reader->lists[i])) {
            struct buffer after;
            buffer_start(&after, reader->context->arena);
            buffer_add_string(&after, ": ");
            buffer_add_string(&after, row_lists[i]);
            buffer_add_string(&after, " must be a sorted list of distinct names");
            buffer_add_byte(&after, '\0');
            return fail_row(reader, label, "row ", after.bytes);
        }
    }
    if (!facts_hold(reader, label, json_get_literal(entry, "facts"))) {
        return false;
    }
    return techniques_follow(reader) || fail_row(reader, label, "row ", ": techniques do not follow from the profiles");
}

static bool document_shape(struct table_reader *reader, const struct json_value *document)
{
    static const char *const top[] = {"schema", "modules"};
    struct name_list keys = {top, 2};
    const struct json_value *schema = document->kind == JSON_OBJECT ? json_get_literal(document, "schema") : NULL;
    if (document->kind != JSON_OBJECT || document->count != 2 || !pycheck_exact_keys(document, keys) ||
        !json_is_string(schema, "applicability/1")) {
        return fail_row(reader, text_of(""), "must be {\"schema\": \"applicability/1\", \"modules\": {...}}", "");
    }
    if (json_get_literal(document, "modules")->kind != JSON_OBJECT) {
        return fail_row(reader, text_of(""), "modules must be an object", "");
    }
    return true;
}

bool applicability_table_load(struct judge_context *context, const char *path, const struct json_value **modules)
{
    struct json_value *document = NULL;
    struct table_reader reader = {.context = context, .path = path};
    if (!regex_compile(context->arena, label_pattern, &reader.label) || !read_document(context, path, &document) ||
        !document_shape(&reader, document)) {
        return false;
    }
    *modules = json_get_literal(document, "modules");
    for (size_t i = 0; i < (*modules)->count; i++) {
        if (!check_row(&reader, (*modules)->members[i].key, (*modules)->members[i].value)) {
            return false;
        }
    }
    return true;
}

static bool row_meets(const struct json_value *entry, const char *technique, const struct text_set *names)
{
    const struct json_value *list = json_get_literal(entry, technique != NULL ? "techniques" : "profiles");
    for (size_t i = 0; i < list->count; i++) {
        bool hit = technique != NULL ? text_is(list->items[i]->string, technique) : text_set_has(names, list->items[i]->string);
        if (hit) {
            return true;
        }
    }
    return false;
}

static struct text_set rows_meeting(struct arena *arena, const struct json_value *modules, const char *technique,
                                    const struct text_set *names)
{
    struct text *labels = arena_allocate(arena, (modules->count + 1) * sizeof *labels);
    size_t count = 0;
    for (size_t i = 0; i < modules->count; i++) {
        if (row_meets(modules->members[i].value, technique, names)) {
            labels[count++] = modules->members[i].key;
        }
    }
    struct text_set set;
    text_set_build(arena, labels, count, &set);
    return set;
}

struct text_set applicability_with_technique(struct arena *arena, const struct json_value *modules, const char *technique)
{
    return rows_meeting(arena, modules, technique, NULL);
}

struct text_set applicability_with_profiles(struct arena *arena, const struct json_value *modules, const struct text_set *names)
{
    return rows_meeting(arena, modules, NULL, names);
}
