#include "declared.h"

#include "name_table.h"
#include "pytext.h"

static struct text member_text(const struct json_value *object, const char *key)
{
    const struct json_value *value = ast_member(object, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static bool is_see_through(const struct ast_node *node)
{
    bool negated = ast_is(node, "UnaryOperator") && text_is(member_text(node->json, "opcode"), "-");
    return negated || ast_is(node, "ConstantExpr") || ast_is(node, "ImplicitCastExpr") || ast_is(node, "ParenExpr");
}

static const struct ast_node *literal_inside(const struct ast_node *node)
{
    while (node != NULL && !ast_is(node, "IntegerLiteral")) {
        node = is_see_through(node) && node->child_count == 1 ? &node->children[0] : NULL;
    }
    return node;
}

static struct json_value *place_of(struct work work, struct span span)
{
    struct json_value *place = json_new(work.arena, JSON_ARRAY);
    json_append(work.arena, place, json_integer(work.arena, (long long)span.begin));
    json_append(work.arena, place, json_integer(work.arena, (long long)span.end));
    return place;
}

static struct json_value *header_place(struct work work, const struct ast_node *node, const struct ast_place *outside)
{
    struct span span = {true, outside->offset, outside->offset + outside->length};
    struct json_value *place = place_of(work, span);
    json_append(work.arena, place, json_string(work.arena, outside->file));
    json_append(work.arena, place, json_string(work.arena, member_text(node->json, "name")));
    return place;
}

static void note_constant(struct work work, const struct ast_node *node, const struct declared *declared)
{
    const struct ast_node *literal = node->child_count == 0 ? NULL : literal_inside(&node->children[node->child_count - 1]);
    struct text declaration = member_text(node->json, "id");
    if (literal == NULL || declaration.length == 0) {
        return;
    }
    if (literal->span.known) {
        json_put(work.arena, declared->constants, declaration, place_of(work, literal->span));
    } else if (literal->outside != NULL) {
        json_put(work.arena, declared->header_constants, declaration, header_place(work, node, literal->outside));
    }
}

static bool is_const_object(const struct ast_node *node)
{
    struct text type = member_text(ast_member(node->json, "type"), "qualType");
    return ast_is(node, "VarDecl") && (text_starts_with(type, text_of("const ")) || text_ends_with(type, text_of(" const")));
}

static void note_enumerators(struct work work, const struct ast_node *node, const struct declared *declared)
{
    const struct ast_node *first = NULL;
    const struct ast_node *last = NULL;
    for (size_t i = 0; i < node->child_count; i++) {
        const struct ast_node *member = &node->children[i];
        if (!ast_is(member, "EnumConstantDecl")) {
            continue;
        }
        note_constant(work, member, declared);
        first = first == NULL ? member : first;
        if (last != NULL) {
            name_table_set(work.arena, declared->successors, ast_text(work, last->json, "id"), ast_text(work, member->json, "name"));
        }
        last = member;
    }
    if (last != first) {
        name_table_set(work.arena, declared->successors, ast_text(work, last->json, "id"), ast_text(work, first->json, "name"));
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
        note_enumerators(work, node, declared);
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
    declared->constants = json_new(work.arena, JSON_OBJECT);
    declared->header_constants = json_new(work.arena, JSON_OBJECT);
    walk(work, root, declared);
    for (size_t i = 0; i < root->child_count; i++) {
        if (is_const_object(&root->children[i])) {
            note_constant(work, &root->children[i], declared);
        }
    }
}
