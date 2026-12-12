#include "ast_kinds.h"

static const char *const node_spellings[NODE_KIND_COUNT] = {
    [KIND_OTHER] = "",
    [KIND_ALIAS_ATTRIBUTE] = "AliasAttr",
    [KIND_ATTRIBUTED] = "AttributedStmt",
    [KIND_BINARY] = "BinaryOperator",
    [KIND_BINARY_CONDITIONAL] = "BinaryConditionalOperator",
    [KIND_CALL] = "CallExpr",
    [KIND_CASE] = "CaseStmt",
    [KIND_CHARACTER_LITERAL] = "CharacterLiteral",
    [KIND_CLEANUP_ATTRIBUTE] = "CleanupAttr",
    [KIND_COMPOUND] = "CompoundStmt",
    [KIND_COMPOUND_ASSIGN] = "CompoundAssignOperator",
    [KIND_CONDITIONAL] = "ConditionalOperator",
    [KIND_DECLARATION_REFERENCE] = "DeclRefExpr",
    [KIND_DEFAULT] = "DefaultStmt",
    [KIND_DO] = "DoStmt",
    [KIND_ENUM] = "EnumDecl",
    [KIND_ENUMERATOR] = "EnumConstantDecl",
    [KIND_EXPLICIT_CAST] = "CStyleCastExpr",
    [KIND_FIELD] = "FieldDecl",
    [KIND_FOR] = "ForStmt",
    [KIND_FUNCTION] = "FunctionDecl",
    [KIND_GOTO] = "GotoStmt",
    [KIND_IF] = "IfStmt",
    [KIND_IMPLICIT_CAST] = "ImplicitCastExpr",
    [KIND_INDIRECT_GOTO] = "IndirectGotoStmt",
    [KIND_INTEGER_LITERAL] = "IntegerLiteral",
    [KIND_LABEL] = "LabelStmt",
    [KIND_PARAMETER] = "ParmVarDecl",
    [KIND_PARENTHESES] = "ParenExpr",
    [KIND_RECORD] = "RecordDecl",
    [KIND_STATEMENT_EXPRESSION] = "StmtExpr",
    [KIND_SUBSCRIPT] = "ArraySubscriptExpr",
    [KIND_SWITCH] = "SwitchStmt",
    [KIND_TRANSLATION_UNIT] = "TranslationUnitDecl",
    [KIND_TYPEDEF] = "TypedefDecl",
    [KIND_UNARY] = "UnaryOperator",
    [KIND_VARIABLE] = "VarDecl",
    [KIND_VARIADIC_ARGUMENT] = "VAArgExpr",
    [KIND_WHILE] = "WhileStmt",
};

static const char *const cast_spellings[CAST_KIND_COUNT] = {
    [CAST_OTHER] = "",
    [CAST_FUNCTION_TO_POINTER] = "FunctionToPointerDecay",
    [CAST_LVALUE_TO_RVALUE] = "LValueToRValue",
    [CAST_ARRAY_TO_POINTER] = "ArrayToPointerDecay",
    [CAST_NULL_TO_POINTER] = "NullToPointer",
    [CAST_TO_VOID] = "ToVoid",
    [CAST_BUILTIN_TO_POINTER] = "BuiltinFnToFnPtr",
    [CAST_BITS] = "BitCast",
    [CAST_INTEGER_TO_POINTER] = "IntegralToPointer",
    [CAST_POINTER_TO_INTEGER] = "PointerToIntegral",
    [CAST_INTEGER] = "IntegralCast",
    [CAST_FLOAT_TO_INTEGER] = "FloatingToIntegral",
    [CAST_INTEGER_TO_BOOLEAN] = "IntegralToBoolean",
    [CAST_FLOAT_TO_BOOLEAN] = "FloatingToBoolean",
};

static unsigned place_of(struct text spelling, const char *const *spellings, unsigned count)
{
    for (unsigned i = 1; i < count; i++) {
        if (text_is(spelling, spellings[i])) {
            return i;
        }
    }
    return 0;
}

enum node_kind node_kind_of(struct text spelling)
{
    return (enum node_kind)place_of(spelling, node_spellings, NODE_KIND_COUNT);
}

enum cast_kind cast_kind_of(struct text spelling)
{
    return (enum cast_kind)place_of(spelling, cast_spellings, CAST_KIND_COUNT);
}
