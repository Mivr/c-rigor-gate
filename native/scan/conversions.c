#include "conversions.h"

#include "cast_classes.h"
#include "expressions.h"
#include "extension_facts.h"
#include "json_write.h"
#include "pytext.h"
#include "sites.h"
#include "union_types.h"

#include <string.h>

void conversions_open(struct conversions *conversions, struct unit_scan *scan)
{
    struct fact_rows empty = {scan->work.arena, {NULL, 0, 0}};
    conversions->scan = scan;
    conversions->types = empty;
    conversions->pointer_casts = empty;
    conversions->integer_casts = empty;
    conversions->unions = empty;
    conversions->extensions = empty;
}

struct change {
    const struct node *node;
    const char *kind;
};

static struct json_value *type_list(struct unit_scan *scan, const struct type_set *held)
{
    struct arena *arena = scan->work.arena;
    struct json_value *list = json_new(arena, held == NULL ? JSON_NULL : JSON_ARRAY);
    for (size_t i = 0; held != NULL && i < held->count; i++) {
        json_append(arena, list, json_string(arena, names_spelling(scan->types.names, held->items[i])));
    }
    return list;
}

static void note_change(struct conversions *conversions, const struct change *change, const struct type_set *held)
{
    struct unit_scan *scan = conversions->scan;
    struct arena *arena = scan->work.arena;
    struct site site = site_of(scan->files, change->node);
    struct json_value *types = type_list(scan, held);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    struct text written = text_of("");
    json_canonical_bytes(arena, types, &written, scan->work.failure);
    json_put_literal(arena, fact, "kind", json_literal(arena, change->kind));
    json_put_literal(arena, fact, "types", types);
    site_key(&key, arena, &site);
    row_key_text(&key, text_of(change->kind));
    row_key_text(&key, written);
    row_key_order_ends(&key);
    fact_rows_add(&conversions->types, &key, fact);
}

static void note_retyped(struct conversions *conversions, const struct change *change, struct text source, struct text target)
{
    struct c_types *types = &conversions->scan->types;
    struct type_tokens from = c_type_tokens(types, source);
    struct type_tokens into = c_type_tokens(types, target);
    if (from.known && type_tokens_equal(&from, &into)) {
        return;
    }
    struct type_set held[] = {c_type_functions(types, source), c_type_functions(types, target)};
    if (!from.known || !into.known || !held[0].known || !held[1].known) {
        note_change(conversions, change, NULL);
    } else if (held[0].count > 0 || held[1].count > 0) {
        struct type_set both = type_set_join(types, &held[0], &held[1]);
        note_change(conversions, change, &both);
    }
}

static void note_cast(struct fact_rows *facts, struct unit_files *files, const struct change *change, const struct node *source)
{
    struct arena *arena = facts->arena;
    struct row_key key;
    if (change->kind == NULL) {
        return;
    }
    struct site site = site_of(files, change->node);
    struct text from = node_type(source);
    struct text into = node_type(change->node);
    struct json_value *fact = site_json(arena, &site);
    json_put_literal(arena, fact, "kind", json_literal(arena, change->kind));
    json_put_literal(arena, fact, "from", json_string(arena, from));
    json_put_literal(arena, fact, "to", json_string(arena, into));
    site_key(&key, arena, &site);
    row_key_text(&key, text_of(change->kind));
    row_key_text(&key, from);
    row_key_text(&key, into);
    row_key_order_ends(&key);
    fact_rows_add(facts, &key, fact);
}

static bool is_pointer_cast(enum cast_kind cast)
{
    return cast == CAST_BITS || cast == CAST_INTEGER_TO_POINTER || cast == CAST_POINTER_TO_INTEGER;
}

static bool is_integer_cast(enum cast_kind cast)
{
    return cast == CAST_INTEGER || cast == CAST_FLOAT_TO_INTEGER || cast == CAST_INTEGER_TO_BOOLEAN || cast == CAST_FLOAT_TO_BOOLEAN;
}

static void note_explicit_cast(struct conversions *conversions, const struct node *node, const struct node *source)
{
    struct c_types *types = &conversions->scan->types;
    const struct unit_file *origin = node->begin.expansion.file;
    if (is_pointer_cast(node->cast) && !is_null_constant(source)) {
        struct change change = {node, pointer_cast_class(types, node, source)};
        note_cast(&conversions->pointer_casts, conversions->scan->files, &change, source);
    }
    if (is_integer_cast(node->cast) && (origin == NULL || !origin->gate)) {
        struct change change = {node, integer_cast_class(types, node, source)};
        note_cast(&conversions->integer_casts, conversions->scan->files, &change, source);
    }
}

static bool is_safe_cast(enum cast_kind cast)
{
    return cast == CAST_FUNCTION_TO_POINTER || cast == CAST_LVALUE_TO_RVALUE || cast == CAST_ARRAY_TO_POINTER ||
           cast == CAST_NULL_TO_POINTER || cast == CAST_TO_VOID || cast == CAST_BUILTIN_TO_POINTER;
}

static void note_cast_expression(struct conversions *conversions, const struct node *node)
{
    const struct node *source = node_first_child(node);
    if (source == NULL) {
        return;
    }
    if (node->kind == KIND_EXPLICIT_CAST) {
        note_explicit_cast(conversions, node, source);
    }
    if (!is_safe_cast(node->cast) && !is_null_constant(source)) {
        struct change change = {node, "cast"};
        note_retyped(conversions, &change, node_type(source), node_type(node));
    }
}

static struct text without_array(struct text type)
{
    size_t opening = type.length;
    if (type.length == 0 || type.bytes[type.length - 1] != ']') {
        return type;
    }
    size_t start = type.length - 1;
    while (start > 0 && type.bytes[start - 1] != ']') {
        start--;
        opening = type.bytes[start] == '[' ? start : opening;
    }
    return opening == type.length ? type : pytext_strip(text_slice(type, 0, opening));
}

static struct text copied_type(struct node *argument)
{
    struct text type = pytext_strip(node_type(peel_casts(argument)));
    bool pointer = type.length > 0 && type.bytes[type.length - 1] == '*';
    return pointer ? text_slice(type, 0, type.length - 1) : without_array(type);
}

static bool is_copier(const struct node *callee)
{
    static const char *const copiers[] = {
        "memcpy",           "memmove",          "memcpy_s",     "bcopy",         "__builtin_memcpy",
        "__builtin_memmove", "__memcpy_chk",    "__memmove_chk", "__builtin___memcpy_chk", "__builtin___memmove_chk",
    };
    const struct node *function = function_reference(callee);
    for (size_t i = 0; function != NULL && i < sizeof copiers / sizeof copiers[0]; i++) {
        if (text_is(function->name, copiers[i])) {
            return true;
        }
    }
    return false;
}

static void note_copy(struct conversions *conversions, struct node *node)
{
    struct node *operands[3];
    size_t count = 0;
    for (size_t i = 0; i < node->inner_count && count < 3; i++) {
        if (node->inner[i] != NULL) {
            operands[count++] = node->inner[i];
        }
    }
    if (count == 3 && is_copier(peel(operands[0]))) {
        struct change change = {node, "copy"};
        note_retyped(conversions, &change, copied_type(operands[1]), copied_type(operands[2]));
    }
}

static void note_union_types(struct conversions *conversions, const struct node *node)
{
    struct type_set held = {true, NULL, 0};
    struct change change = {node, "union"};
    if (!union_functions(&conversions->scan->types, node, &held)) {
        note_change(conversions, &change, NULL);
    } else if (held.count > 0) {
        note_change(conversions, &change, &held);
    }
}

static void note_union_kind(struct conversions *conversions, const struct node *node)
{
    struct arena *arena = conversions->scan->work.arena;
    struct site site = site_of(conversions->scan->files, node);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "tagged", json_boolean(arena, node_is(node, NODE_TAGGED)));
    site_key(&key, arena, &site);
    row_key_line(&key, node_is(node, NODE_TAGGED) ? 1 : 0);
    row_key_order_ends(&key);
    fact_rows_add(&conversions->unions, &key, fact);
}

static void note_record(struct conversions *conversions, struct node *node)
{
    if (!node_is(node, NODE_COMPLETE)) {
        return;
    }
    if (node_is(node, NODE_UNION)) {
        note_union_kind(conversions, node);
        note_union_types(conversions, node);
    } else if (node_is(node, NODE_STRUCT)) {
        tag_unions(node);
    }
}

void conversions_note(struct conversions *conversions, struct node *node)
{
    extension_note(&conversions->extensions, conversions->scan->files, node);
    if (node->kind == KIND_IMPLICIT_CAST || node->kind == KIND_EXPLICIT_CAST) {
        note_cast_expression(conversions, node);
    } else if (node->kind == KIND_VARIADIC_ARGUMENT) {
        struct change change = {node, "vararg"};
        note_retyped(conversions, &change, text_of("int"), node_type(node));
    } else if (node->kind == KIND_CALL) {
        note_copy(conversions, node);
    } else if (node->kind == KIND_RECORD) {
        note_record(conversions, node);
    }
}

void conversions_put(const struct conversions *conversions, struct json_value *object)
{
    struct arena *arena = conversions->scan->work.arena;
    json_put_literal(arena, object, "conversions", fact_rows_unique_json(&conversions->types));
    json_put_literal(arena, object, "pointer_casts", fact_rows_unique_json(&conversions->pointer_casts));
    json_put_literal(arena, object, "int_casts", fact_rows_unique_json(&conversions->integer_casts));
    json_put_literal(arena, object, "unions", fact_rows_unique_json(&conversions->unions));
    if (conversions->extensions.rows.count > 0) {
        json_put_literal(arena, object, "extensions", fact_rows_unique_json(&conversions->extensions));
    }
}
