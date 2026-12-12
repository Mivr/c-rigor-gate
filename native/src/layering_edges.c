#include "layering.h"

#include "buffer.h"
#include "pycheck.h"
#include "json_write.h"

#include <string.h>

static const char *const edge_keys[] = {"from", "to", "kind", "symbols"};
static const char *const kinds[] = {"data", "pure", "port", "composition"};

struct edge_parse {
    const struct layering_reader *reader;
    struct text where;
    const struct json_value *table;
    struct layer_edge *edge;
};

static bool fail_where(const struct edge_parse *parse, const char *tail)
{
    struct buffer why;
    buffer_start(&why, parse->reader->arena);
    buffer_add_text(&why, parse->where);
    buffer_add_string(&why, tail);
    return layering_fail(parse->reader, buffer_text(&why));
}

static bool endpoint(const struct edge_parse *parse, const char *key, struct text *value)
{
    const struct json_value *found = json_get_literal(parse->table, key);
    bool text = found != NULL && found->kind == JSON_STRING;
    if (text && (layering_is_layer(parse->reader->architecture, found->string) ||
                 regex_fullmatch(&parse->reader->label, found->string))) {
        *value = found->string;
        return true;
    }
    struct failure ignored;
    struct buffer why;
    failure_clear(&ignored);
    buffer_start(&why, parse->reader->arena);
    buffer_add_text(&why, parse->where);
    buffer_add_byte(&why, ' ');
    buffer_add_string(&why, key);
    buffer_add_string(&why, found == NULL ? " is missing" : " must be a layer name or a module label, got ");
    if (found != NULL) {
        json_write_canonical(&why, found, &ignored);
    }
    return layering_fail(parse->reader, buffer_text(&why));
}

static bool edge_symbols(const struct edge_parse *parse)
{
    const struct json_value *value = json_get_literal(parse->table, "symbols");
    const struct json_value *list = value != NULL ? value : json_new(parse->reader->arena, JSON_ARRAY);
    bool valid = list->kind == JSON_ARRAY;
    struct text *items = arena_allocate(parse->reader->arena, ((valid ? list->count : 0) + 1) * sizeof *items);
    for (size_t i = 0; valid && i < list->count; i++) {
        valid = list->items[i]->kind == JSON_STRING && regex_fullmatch(&parse->reader->symbol, list->items[i]->string);
        items[i] = valid ? list->items[i]->string : text_of("");
    }
    if (!valid) {
        return fail_where(parse, " symbols must be a list of valid names");
    }
    return text_set_build(parse->reader->arena, items, list->count, &parse->edge->symbols) ||
           fail_where(parse, " symbols has duplicates");
}

static bool edge_kind(const struct edge_parse *parse)
{
    const struct json_value *kind = json_get_literal(parse->table, "kind");
    struct name_list names = {kinds, 4};
    if (kind == NULL || kind->kind != JSON_STRING || !pycheck_name_in(kind->string, names)) {
        return fail_where(parse, " kind must be one of data, pure, port, composition");
    }
    parse->edge->kind = kind->string;
    return true;
}

static bool upward(const struct edge_parse *parse)
{
    const struct architecture *architecture = parse->reader->architecture;
    const struct layer_edge *edge = parse->edge;
    if (!layering_is_layer(architecture, edge->source) || !layering_is_layer(architecture, edge->target) ||
        layering_rank(architecture, edge->source) >= layering_rank(architecture, edge->target)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, parse->reader->arena);
    buffer_add_text(&why, parse->where);
    buffer_add_string(&why, ": ");
    buffer_add_text(&why, edge->source);
    buffer_add_string(&why, " -> ");
    buffer_add_text(&why, edge->target);
    buffer_add_string(&why, " points upward (a contract defect)");
    return layering_fail(parse->reader, buffer_text(&why));
}

static bool parse_edge(const struct edge_parse *parse)
{
    struct name_list keys = {edge_keys, 4};
    if (parse->table->kind != JSON_OBJECT) {
        return fail_where(parse, " must be a table");
    }
    if (!pycheck_only_keys(parse->table, keys)) {
        struct buffer tail;
        buffer_start(&tail, parse->reader->arena);
        buffer_add_string(&tail, " may only contain ");
        pycheck_sorted_names(&tail, keys);
        buffer_add(&tail, "", 0);
        return fail_where(parse, tail.bytes);
    }
    if (!endpoint(parse, "from", &parse->edge->source) || !endpoint(parse, "to", &parse->edge->target) ||
        !edge_kind(parse) || !edge_symbols(parse)) {
        return false;
    }
    if (text_is(parse->edge->kind, "port") != (parse->edge->symbols.count > 0)) {
        return fail_where(parse, ": a port edge needs a non-empty `symbols`; no other kind may have one");
    }
    return upward(parse);
}

static bool same_edge(const struct layer_edge *left, const struct layer_edge *right)
{
    return text_equal(left->source, right->source) && text_equal(left->target, right->target) && text_equal(left->kind, right->kind);
}

static bool unique_edges(const struct layering_reader *reader)
{
    const struct architecture *architecture = reader->architecture;
    for (size_t i = 0; i < architecture->edge_count; i++) {
        for (size_t j = 0; j < i; j++) {
            if (same_edge(&architecture->edges[i], &architecture->edges[j])) {
                return layering_fail(reader, text_of("duplicate edge"));
            }
        }
    }
    return true;
}

bool layering_parse_edges(const struct layering_reader *reader, const struct json_value *document)
{
    struct architecture *architecture = reader->architecture;
    const struct json_value *raw = json_get_literal(document, "edge");
    raw = raw != NULL ? raw : json_new(reader->arena, JSON_ARRAY);
    if (raw->kind != JSON_ARRAY) {
        return layering_fail(reader, text_of("[[edge]] must be an array of tables"));
    }
    architecture->edges = arena_allocate(reader->arena, (raw->count + 1) * sizeof *architecture->edges);
    architecture->edge_count = raw->count;
    for (size_t i = 0; i < raw->count; i++) {
        struct buffer where;
        buffer_start(&where, reader->arena);
        buffer_add_string(&where, "edge #");
        buffer_add_unsigned(&where, i + 1);
        struct edge_parse parse = {reader, buffer_text(&where), raw->items[i], &architecture->edges[i]};
        if (!parse_edge(&parse)) {
            return false;
        }
    }
    return unique_edges(reader);
}

bool layering_is_layer(const struct architecture *architecture, struct text name)
{
    return layering_rank(architecture, name) < architecture->layer_count;
}

size_t layering_rank(const struct architecture *architecture, struct text layer)
{
    size_t rank = 0;
    while (rank < architecture->layer_count && !text_equal(architecture->layers[rank].name, layer)) {
        rank++;
    }
    return rank;
}

static struct text package_of(struct text label)
{
    size_t end = label.length;
    while (end > 0 && label.bytes[end - 1] != ':') {
        end--;
    }
    struct text package = {label.bytes, end > 0 ? end - 1 : 0};
    return package;
}

bool layering_matches(struct text pattern, struct text label)
{
    struct text package = package_of(label);
    if (text_ends_with(pattern, text_of(":*"))) {
        struct text stem = {pattern.bytes, pattern.length - 2};
        return text_equal(package, stem);
    }
    if (!text_ends_with(pattern, text_of("/**"))) {
        return text_equal(pattern, label);
    }
    struct text root = {pattern.bytes, pattern.length - 3};
    bool below = package.length > root.length && memcmp(package.bytes, root.bytes, root.length) == 0 &&
                 package.bytes[root.length] == '/';
    return text_equal(package, root) || below;
}

bool layering_any(const struct text_list *patterns, struct text label)
{
    for (size_t i = 0; i < patterns->count; i++) {
        if (layering_matches(patterns->items[i], label)) {
            return true;
        }
    }
    return false;
}
