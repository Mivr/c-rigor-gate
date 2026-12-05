#include "layering.h"

#include "buffer.h"
#include "pycheck.h"
#include "toml_file.h"

#include <string.h>

const char layering_module_pattern[] =
    "(//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+|//[A-Za-z0-9_./+-]*:\\*|//[A-Za-z0-9_./+-]*/\\*\\*)";
static const char *const top_keys[] = {"layers", "layer", "testkit", "composition", "edge"};
static const char *const modules_key[] = {"modules"};
static const char *const order_key[] = {"order"};

bool layering_fail(const struct layering_reader *reader, struct text why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "architecture: ");
    buffer_add_text(&message, why);
    return failure_raise(reader->failure, "InternalError", buffer_text(&message));
}

static bool list_fail(const struct layering_reader *reader, struct text where, const char *tail)
{
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_text(&why, where);
    buffer_add_string(&why, tail);
    return layering_fail(reader, buffer_text(&why));
}

static bool only(const struct layering_reader *reader, struct text where, const struct json_value *table, struct name_list keys)
{
    if (table == NULL || table->kind != JSON_OBJECT) {
        return list_fail(reader, where, table == NULL ? " is missing" : " must be a table");
    }
    if (pycheck_only_keys(table, keys)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_text(&why, where);
    buffer_add_string(&why, " may only contain ");
    pycheck_sorted_names(&why, keys);
    return layering_fail(reader, buffer_text(&why));
}

struct list_rule {
    struct text where;
    const struct regex *pattern;
};

static bool names(const struct layering_reader *reader, const struct json_value *value, struct list_rule rule, struct text_list *list)
{
    if (value == NULL) {
        return list_fail(reader, rule.where, " is missing");
    }
    struct text_set unique;
    enum pycheck_names found = pycheck_names(reader->arena, value, rule.pattern, &unique);
    if (found != PYCHECK_NAMES_VALID) {
        return list_fail(reader, rule.where, found == PYCHECK_NAMES_INVALID ? " must be a list of valid names" : " has duplicates");
    }
    list->count = value->count;
    list->items = arena_allocate(reader->arena, (value->count + 1) * sizeof *list->items);
    for (size_t i = 0; i < value->count; i++) {
        list->items[i] = value->items[i]->string;
    }
    return true;
}

static struct text where_of(const struct layering_reader *reader, const char *before, struct text name, const char *after)
{
    struct buffer where;
    buffer_start(&where, reader->arena);
    buffer_add_string(&where, before);
    buffer_add_text(&where, name);
    buffer_add_string(&where, after);
    return buffer_text(&where);
}

static bool tables_match_order(const struct json_value *tables, const struct text_list *order)
{
    if (order->count == 0 || tables->kind != JSON_OBJECT || tables->count != order->count) {
        return false;
    }
    for (size_t i = 0; i < order->count; i++) {
        if (json_get(tables, order->items[i]) == NULL) {
            return false;
        }
    }
    return true;
}

static const struct json_value *value_or_empty(struct arena *arena, const struct json_value *table, const char *key,
                                               enum json_kind kind)
{
    const struct json_value *value = json_get_literal(table, key);
    return value != NULL ? value : json_new(arena, kind);
}

static bool layer_modules(const struct layering_reader *reader, const struct json_value *tables, struct layer *layer)
{
    const struct json_value *table = json_get(tables, layer->name);
    struct name_list keys = {modules_key, 1};
    struct list_rule rule = {where_of(reader, "[layer.", layer->name, "] modules"), &reader->pattern};
    return only(reader, where_of(reader, "[layer.", layer->name, "]"), table, keys) &&
           names(reader, json_get_literal(table, "modules"), rule, &layer->modules);
}

static bool all_layer_modules(const struct layering_reader *reader, const struct json_value *tables, const struct text_list *order)
{
    struct architecture *architecture = reader->architecture;
    architecture->layers = arena_allocate(reader->arena, order->count * sizeof *architecture->layers);
    architecture->layer_count = order->count;
    for (size_t i = 0; i < order->count; i++) {
        architecture->layers[i].name = order->items[i];
        if (!layer_modules(reader, tables, &architecture->layers[i])) {
            return false;
        }
    }
    return true;
}

static bool parse_layers(const struct layering_reader *reader, const struct json_value *document)
{
    const struct json_value *section = json_get_literal(document, "layers");
    struct name_list keys = {order_key, 1};
    struct list_rule rule = {text_of("[layers] order"), &reader->layer_name};
    struct text_list order;
    if (!only(reader, text_of("[layers]"), section, keys) || !names(reader, json_get_literal(section, "order"), rule, &order)) {
        return false;
    }
    const struct json_value *tables = value_or_empty(reader->arena, document, "layer", JSON_OBJECT);
    if (!tables_match_order(tables, &order)) {
        return layering_fail(reader, text_of("[layer.*] tables must be exactly the layers of [layers] order (and there must be one)"));
    }
    return all_layer_modules(reader, tables, &order);
}

static bool modules_of(const struct layering_reader *reader, const struct json_value *document, const char *key,
                       struct text_list *list)
{
    const struct json_value *table = value_or_empty(reader->arena, document, key, JSON_OBJECT);
    struct name_list keys = {modules_key, 1};
    struct list_rule rule = {where_of(reader, "[", text_of(key), "] modules"), &reader->pattern};
    return only(reader, where_of(reader, "[", text_of(key), "]"), table, keys) &&
           names(reader, value_or_empty(reader->arena, table, "modules", JSON_ARRAY), rule, list);
}

static bool parse_document(const struct layering_reader *reader, const struct json_value *document)
{
    struct name_list keys = {top_keys, 5};
    struct architecture *architecture = reader->architecture;
    return only(reader, text_of("top level"), document, keys) && parse_layers(reader, document) &&
           layering_parse_edges(reader, document) && modules_of(reader, document, "testkit", &architecture->testkit) &&
           modules_of(reader, document, "composition", &architecture->composition);
}

static bool compile(struct layering_reader *reader)
{
    return regex_compile(reader->arena, layering_module_pattern, &reader->pattern) &&
           regex_compile(reader->arena, "[A-Za-z0-9_.-]+", &reader->layer_name) &&
           regex_compile(reader->arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &reader->label) &&
           regex_compile(reader->arena, "[A-Za-z0-9_.$@]+", &reader->symbol);
}

bool layering_load(struct arena *arena, struct layering_file file, struct architecture *architecture, struct failure *failure)
{
    struct layering_reader reader;
    struct toml_file source = {file.path, "architecture", file.extra_frames};
    struct json_value *document = NULL;
    memset(&reader, 0, sizeof reader);
    memset(architecture, 0, sizeof *architecture);
    reader.arena = arena;
    reader.failure = failure;
    reader.architecture = architecture;
    return compile(&reader) && toml_file_load(arena, &source, &document, failure) && parse_document(&reader, document);
}
