#include "declared.h"

#include "name_table.h"

static void note_enumerators(struct work work, const struct ast_node *node, struct json_value *successors)
{
    const struct ast_node *first = NULL;
    const struct ast_node *last = NULL;
    for (size_t i = 0; i < node->child_count; i++) {
        const struct ast_node *member = &node->children[i];
        if (!ast_is(member, "EnumConstantDecl")) {
            continue;
        }
        first = first == NULL ? member : first;
        if (last != NULL) {
            name_table_set(work.arena, successors, ast_text(work, last->json, "id"), ast_text(work, member->json, "name"));
        }
        last = member;
    }
    if (last != first) {
        name_table_set(work.arena, successors, ast_text(work, last->json, "id"), ast_text(work, first->json, "name"));
    }
}

static bool is_transparent(const struct ast_node *node)
{
    return ast_is(node, "ElaboratedType") || ast_is(node, "ParenType") || ast_is(node, "AttributedType");
}

static struct text underlying(struct work work, const struct ast_node *declaration)
{
    const struct ast_node *node = declaration;
    do {
        if (node->child_count == 0) {
            return text_of("other");
        }
        node = &node->children[0];
    } while (is_transparent(node));
    if (ast_is(node, "RecordType") || ast_is(node, "ComplexType")) {
        return text_of(ast_is(node, "RecordType") ? "record" : "complex");
    }
    if (!ast_is(node, "TypedefType")) {
        return text_of("other");
    }
    struct text name = ast_text(work, ast_object(work, node->json, "decl"), "name");
    return name.length > 0 ? name : text_of("other");
}

static void walk(struct work work, const struct ast_node *node, const struct declared *declared)
{
    if (ast_is(node, "EnumDecl")) {
        note_enumerators(work, node, declared->successors);
    }
    if (ast_is(node, "TypedefDecl")) {
        struct text name = ast_text(work, node->json, "name");
        if (name.length > 0) {
            name_table_set(work.arena, declared->typedefs, name, underlying(work, node));
        }
    }
    for (size_t i = 0; i < node->child_count; i++) {
        walk(work, &node->children[i], declared);
    }
}

void declared_read(struct work work, const struct ast_node *root, struct declared *declared)
{
    declared->successors = json_new(work.arena, JSON_OBJECT);
    declared->typedefs = json_new(work.arena, JSON_OBJECT);
    walk(work, root, declared);
}
