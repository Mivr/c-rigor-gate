#include "ast_kinds.h"

#include <stdio.h>
#include <string.h>

struct kind_entry {
    const char *name;
    enum node_kind kind;
    const char *spelling;
};

static const struct kind_entry entries[] = {
    {"KIND_OTHER", KIND_OTHER, ""},
    {"KIND_ALIAS_ATTRIBUTE", KIND_ALIAS_ATTRIBUTE, "AliasAttr"},
    {"KIND_ATTRIBUTED", KIND_ATTRIBUTED, "AttributedStmt"},
    {"KIND_BINARY", KIND_BINARY, "BinaryOperator"},
    {"KIND_BINARY_CONDITIONAL", KIND_BINARY_CONDITIONAL, "BinaryConditionalOperator"},
    {"KIND_CALL", KIND_CALL, "CallExpr"},
    {"KIND_CASE", KIND_CASE, "CaseStmt"},
    {"KIND_CHARACTER_LITERAL", KIND_CHARACTER_LITERAL, "CharacterLiteral"},
    {"KIND_CLEANUP_ATTRIBUTE", KIND_CLEANUP_ATTRIBUTE, "CleanupAttr"},
    {"KIND_COMPOUND", KIND_COMPOUND, "CompoundStmt"},
    {"KIND_COMPOUND_ASSIGN", KIND_COMPOUND_ASSIGN, "CompoundAssignOperator"},
    {"KIND_CONDITIONAL", KIND_CONDITIONAL, "ConditionalOperator"},
    {"KIND_DECLARATION_REFERENCE", KIND_DECLARATION_REFERENCE, "DeclRefExpr"},
    {"KIND_DEFAULT", KIND_DEFAULT, "DefaultStmt"},
    {"KIND_DO", KIND_DO, "DoStmt"},
    {"KIND_ENUM", KIND_ENUM, "EnumDecl"},
    {"KIND_ENUMERATOR", KIND_ENUMERATOR, "EnumConstantDecl"},
    {"KIND_EXPLICIT_CAST", KIND_EXPLICIT_CAST, "CStyleCastExpr"},
    {"KIND_FIELD", KIND_FIELD, "FieldDecl"},
    {"KIND_FOR", KIND_FOR, "ForStmt"},
    {"KIND_FUNCTION", KIND_FUNCTION, "FunctionDecl"},
    {"KIND_GOTO", KIND_GOTO, "GotoStmt"},
    {"KIND_IF", KIND_IF, "IfStmt"},
    {"KIND_IMPLICIT_CAST", KIND_IMPLICIT_CAST, "ImplicitCastExpr"},
    {"KIND_INDIRECT_GOTO", KIND_INDIRECT_GOTO, "IndirectGotoStmt"},
    {"KIND_INTEGER_LITERAL", KIND_INTEGER_LITERAL, "IntegerLiteral"},
    {"KIND_LABEL", KIND_LABEL, "LabelStmt"},
    {"KIND_PARAMETER", KIND_PARAMETER, "ParmVarDecl"},
    {"KIND_PARENTHESES", KIND_PARENTHESES, "ParenExpr"},
    {"KIND_RECORD", KIND_RECORD, "RecordDecl"},
    {"KIND_STATEMENT_EXPRESSION", KIND_STATEMENT_EXPRESSION, "StmtExpr"},
    {"KIND_SUBSCRIPT", KIND_SUBSCRIPT, "ArraySubscriptExpr"},
    {"KIND_SWITCH", KIND_SWITCH, "SwitchStmt"},
    {"KIND_TRANSLATION_UNIT", KIND_TRANSLATION_UNIT, "TranslationUnitDecl"},
    {"KIND_TYPEDEF", KIND_TYPEDEF, "TypedefDecl"},
    {"KIND_UNARY", KIND_UNARY, "UnaryOperator"},
    {"KIND_VARIABLE", KIND_VARIABLE, "VarDecl"},
    {"KIND_VARIADIC_ARGUMENT", KIND_VARIADIC_ARGUMENT, "VAArgExpr"},
    {"KIND_WHILE", KIND_WHILE, "WhileStmt"},
};

static const size_t entry_count = sizeof entries / sizeof entries[0];

static int failed = 0;

static void check(const char *name, const char *subject, bool is_right)
{
    failed += !is_right;
    printf("%s - %s %s\n", is_right ? "ok" : "not ok", name, subject);
}

static void check_order(void)
{
    check("the kind listed first is", "KIND_OTHER", entries[0].kind == KIND_OTHER && strcmp(entries[0].name, "KIND_OTHER") == 0);
    for (size_t i = 0; i < entry_count; i++) {
        check("the enum gives its place in the sorted list to", entries[i].name, (size_t)entries[i].kind == i);
    }
    for (size_t i = 2; i < entry_count; i++) {
        check("the list is sorted by name at", entries[i].name, strcmp(entries[i - 1].name, entries[i].name) < 0);
    }
}

static void check_spellings(void)
{
    for (size_t i = 1; i < entry_count; i++) {
        check("the spelling of the table gives back", entries[i].name, node_kind_of(text_of(entries[i].spelling)) == entries[i].kind);
    }
    check("no spelling is", "KIND_OTHER", node_kind_of(text_of("")) == KIND_OTHER);
    check("an unknown spelling is", "KIND_OTHER", node_kind_of(text_of("NoSuchDecl")) == KIND_OTHER);
}

int main(void)
{
    check("the list has every kind up to", "NODE_KIND_COUNT", entry_count == NODE_KIND_COUNT);
    check_order();
    check_spellings();
    return failed != 0;
}
