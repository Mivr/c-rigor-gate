#include "node_kinds.h"

#include "pytext.h"

static const char *const operator_kinds[] = {"BinaryOperator", "CompoundAssignOperator", "ConditionalOperator", NULL};

static const char *const inert_kinds[] = {
    "IntegerLiteral",    "CharacterLiteral",  "FloatingLiteral",  "StringLiteral", "ImplicitCastExpr",
    "CStyleCastExpr",    "ParenExpr",         "DeclRefExpr",      "ConstantExpr",  "UnaryExprOrTypeTraitExpr",
    "PredefinedExpr",    "DeclStmt",          "VarDecl",          "ParmVarDecl",   "TypedefDecl",
    "RecordDecl",        "FieldDecl",         "EnumDecl",         "EnumConstantDecl", "NullStmt",
    "CompoundLiteralExpr", "InitListExpr",    NULL};

static const char *const constant_kinds[] = {
    "IntegerLiteral", "CharacterLiteral", "FloatingLiteral", "StringLiteral",  "ImplicitCastExpr",    "CStyleCastExpr",
    "ParenExpr",      "ConstantExpr",     "BinaryOperator",  "UnaryOperator", "ConditionalOperator", NULL};

static const char *const unmutated_kinds[] = {"ConstantExpr",         "StaticAssertDecl", "EnumConstantDecl", "UnaryExprOrTypeTraitExpr",
                                              "DesignatedInitExpr", "FieldDecl",        NULL};

static const char *const assembler_kinds[] = {"GCCAsmStmt", "MSAsmStmt", "AsmStmt", NULL};

static bool is_one_of(const struct ast_node *node, const char *const *kinds)
{
    for (size_t i = 0; kinds[i] != NULL; i++) {
        if (ast_is(node, kinds[i])) {
            return true;
        }
    }
    return false;
}

bool ast_is_operator(const struct ast_node *node)
{
    return is_one_of(node, operator_kinds);
}

bool ast_is_inert(const struct ast_node *node)
{
    return is_one_of(node, inert_kinds);
}

bool ast_is_attribute(const struct ast_node *node)
{
    return text_ends_with(node->kind, text_of("Attr"));
}

bool ast_is_unmutated(const struct ast_node *node)
{
    return is_one_of(node, unmutated_kinds);
}

bool ast_is_assembler(const struct ast_node *node)
{
    return is_one_of(node, assembler_kinds);
}

static bool is_step(struct work work, const struct ast_node *node)
{
    struct text opcode = ast_is(node, "UnaryOperator") ? ast_text(work, node->json, "opcode") : text_of("");
    return text_is(opcode, "++") || text_is(opcode, "--");
}

static bool compute_constant(struct work work, const struct ast_node *node)
{
    if (ast_is(node, "DeclRefExpr")) {
        return json_is_string(ast_member(ast_object(work, node->json, "referencedDecl"), "kind"), "EnumConstantDecl");
    }
    if (ast_is(node, "UnaryExprOrTypeTraitExpr")) {
        return true;
    }
    if (!is_one_of(node, constant_kinds) || is_step(work, node)) {
        return false;
    }
    for (size_t i = 0; i < node->child_count; i++) {
        if (!ast_is_constant(work, &node->children[i])) {
            return false;
        }
    }
    return true;
}

bool ast_is_constant(struct work work, struct ast_node *node)
{
    if (node->constant == CONSTANT_UNKNOWN) {
        node->constant = compute_constant(work, node) ? CONSTANT_YES : CONSTANT_NO;
    }
    return node->constant == CONSTANT_YES;
}

bool ast_has_condition(const struct ast_node *node)
{
    return ast_is(node, "IfStmt") || ast_is(node, "WhileStmt") || ast_is(node, "DoStmt") || ast_is(node, "ForStmt");
}

const struct ast_node *ast_condition(const struct ast_node *node)
{
    size_t slot = ast_is(node, "ForStmt") ? 2 : ast_is(node, "DoStmt") ? 1 : 0;
    if (!ast_has_condition(node) || node->child_count <= slot) {
        return NULL;
    }
    const struct ast_node *condition = &node->children[slot];
    return ast_member(condition->json, "valueCategory") == NULL ? NULL : condition;
}
