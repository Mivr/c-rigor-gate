#include "ast_kinds.h"

static const char *const node_spellings[NODE_KIND_COUNT] = {
    [KIND_OTHER] = "",
    [KIND_IF] = "IfStmt",
    [KIND_WHILE] = "WhileStmt",
    [KIND_FOR] = "ForStmt",
    [KIND_DO] = "DoStmt",
    [KIND_SWITCH] = "SwitchStmt",
    [KIND_CASE] = "CaseStmt",
    [KIND_DEFAULT] = "DefaultStmt",
    [KIND_LABEL] = "LabelStmt",
    [KIND_ATTRIBUTED] = "AttributedStmt",
    [KIND_GOTO] = "GotoStmt",
    [KIND_INDIRECT_GOTO] = "IndirectGotoStmt",
    [KIND_COMPOUND] = "CompoundStmt",
    [KIND_CONDITIONAL] = "ConditionalOperator",
    [KIND_BINARY_CONDITIONAL] = "BinaryConditionalOperator",
    [KIND_IMPLICIT_CAST] = "ImplicitCastExpr",
    [KIND_EXPLICIT_CAST] = "CStyleCastExpr",
    [KIND_PARENTHESES] = "ParenExpr",
    [KIND_UNARY] = "UnaryOperator",
    [KIND_BINARY] = "BinaryOperator",
    [KIND_COMPOUND_ASSIGN] = "CompoundAssignOperator",
    [KIND_CALL] = "CallExpr",
    [KIND_SUBSCRIPT] = "ArraySubscriptExpr",
    [KIND_DECLARATION_REFERENCE] = "DeclRefExpr",
    [KIND_STATEMENT_EXPRESSION] = "StmtExpr",
    [KIND_VARIADIC_ARGUMENT] = "VAArgExpr",
    [KIND_INTEGER_LITERAL] = "IntegerLiteral",
    [KIND_CHARACTER_LITERAL] = "CharacterLiteral",
    [KIND_ALIAS_ATTRIBUTE] = "AliasAttr",
    [KIND_CLEANUP_ATTRIBUTE] = "CleanupAttr",
    [KIND_TRANSLATION_UNIT] = "TranslationUnitDecl",
    [KIND_TYPEDEF] = "TypedefDecl",
    [KIND_RECORD] = "RecordDecl",
    [KIND_FIELD] = "FieldDecl",
    [KIND_FUNCTION] = "FunctionDecl",
    [KIND_PARAMETER] = "ParmVarDecl",
    [KIND_VARIABLE] = "VarDecl",
    [KIND_ENUM] = "EnumDecl",
    [KIND_ENUMERATOR] = "EnumConstantDecl",
    [KIND_MEMBER] = "MemberExpr",
    [KIND_COMPOUND_LITERAL] = "CompoundLiteralExpr",
    [KIND_INIT_LIST] = "InitListExpr",
    [KIND_TYPE_TRAIT] = "UnaryExprOrTypeTraitExpr",
    [KIND_OFFSET_OF] = "OffsetOfExpr",
    [KIND_PACKED_ATTRIBUTE] = "PackedAttr",
    [KIND_ALIGNED_ATTRIBUTE] = "AlignedAttr",
    [KIND_PACK_ATTRIBUTE] = "MaxFieldAlignmentAttr",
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
