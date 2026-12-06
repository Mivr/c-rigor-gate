#include "extension_facts.h"

#include "sites.h"

static const char scratch_space[] = "<scratch space>";

static bool product_file(const struct unit_file *file)
{
    return file != NULL && !file->system && !file->gate;
}

static bool product_spelled(const struct spot *spot)
{
    const struct unit_file *spelled = spot->spelling.file;
    if (!spot->present || spelled == NULL) {
        return false;
    }
    bool pasted = spelled->compiler && text_is(spelled->path, scratch_space);
    return product_file(spelled) || (pasted && product_file(spot->expansion.file));
}

static bool zero_length(struct text type)
{
    struct text mark = text_of("[0]");
    bool found = false;
    for (size_t start = 0; !found && start + mark.length <= type.length; start++) {
        found = text_equal((struct text){type.bytes + start, mark.length}, mark);
    }
    return found;
}

static const char *declaration_kind(const struct node *node)
{
    if (node->kind != KIND_FIELD && node->kind != KIND_VARIABLE) {
        return NULL;
    }
    if (zero_length(node->type)) {
        return "zero-length-array";
    }
    return node->kind == KIND_FIELD && text_ends_with(node->type, text_of("[]")) ? "flexible-array" : NULL;
}

static const char *extension_kind(const struct node *node)
{
    switch (node->kind) {
    case KIND_STATEMENT_EXPRESSION:
        return "statement-expression";
    case KIND_ADDRESS_LABEL:
        return "label-address";
    case KIND_INDIRECT_GOTO:
        return "computed-goto";
    case KIND_UNARY:
        return text_is(node->operator, "__extension__") ? "extension-operator" : NULL;
    default:
        return declaration_kind(node);
    }
}

void extension_note(struct fact_rows *rows, struct unit_files *files, const struct node *node)
{
    const char *kind = extension_kind(node);
    const struct spot *spot = node->kind == KIND_FIELD || node->kind == KIND_VARIABLE ? &node->location : &node->begin;
    if (kind == NULL || !product_spelled(spot)) {
        return;
    }
    struct arena *arena = rows->arena;
    struct site site = site_of_point(files, spot->expansion.file != NULL && !spot->expansion.file->system ? &spot->expansion : &spot->spelling);
    struct json_value *fact = site_json(arena, &site);
    json_put_literal(arena, fact, "kind", json_string(arena, text_of(kind)));
    struct row_key key;
    site_key(&key, arena, &site);
    row_key_text(&key, text_of(kind));
    row_key_order_ends(&key);
    fact_rows_add(rows, &key, fact);
}
