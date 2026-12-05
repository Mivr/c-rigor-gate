#include "ast.h"

#include "ast_range.h"

bool ast_malformed(struct work work)
{
    return work.failure->raised || work_fail_literal(work, "TypeError", "a value of the AST has the wrong type");
}

const struct json_value *ast_member(const struct json_value *object, const char *key)
{
    return json_get_literal(object, key);
}

struct text ast_text(struct work work, const struct json_value *object, const char *key)
{
    const struct json_value *value = ast_member(object, key);
    if (value != NULL && value->kind != JSON_STRING) {
        ast_malformed(work);
        return text_of("");
    }
    return value == NULL ? text_of("") : value->string;
}

const struct json_value *ast_object(struct work work, const struct json_value *object, const char *key)
{
    const struct json_value *value = ast_member(object, key);
    if (value != NULL && value->kind != JSON_OBJECT) {
        ast_malformed(work);
        return NULL;
    }
    return value;
}

bool ast_is(const struct ast_node *node, const char *kind)
{
    return text_is(node->kind, kind);
}

bool ast_is_empty(const struct ast_node *node)
{
    return node->json->count == 0;
}

static void read_children(struct ast_reader *reader, struct ast_node *node)
{
    const struct json_value *inner = ast_member(node->json, "inner");
    if (inner == NULL) {
        return;
    }
    if (inner->kind != JSON_ARRAY) {
        ast_malformed(reader->work);
        return;
    }
    node->children = arena_allocate(reader->work.arena, inner->count * sizeof *node->children);
    node->child_count = inner->count;
    for (size_t i = 0; i < inner->count; i++) {
        ast_node_read(reader, inner->items[i], &node->children[i]);
    }
}

void ast_node_read(struct ast_reader *reader, const struct json_value *json, struct ast_node *node)
{
    *node = (struct ast_node){.json = json};
    if (json->kind != JSON_OBJECT) {
        ast_malformed(reader->work);
        return;
    }
    node->kind = ast_text(reader->work, json, "kind");
    ast_range_read(reader, node);
    read_children(reader, node);
}
