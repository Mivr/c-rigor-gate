#include "pyast.h"

static const char *const kind_names[] = {
    "Module", "FunctionDef", "AsyncFunctionDef", "ClassDef", "Return", "Delete", "Assign", "TypeAlias", "AugAssign",
    "AnnAssign", "For", "AsyncFor", "While", "If", "With", "AsyncWith", "Match", "Raise", "Try", "TryStar", "Assert",
    "Import", "ImportFrom", "Global", "Nonlocal", "Expr", "Pass", "Break", "Continue", "BoolOp", "NamedExpr", "BinOp",
    "UnaryOp", "Lambda", "IfExp", "Dict", "Set", "ListComp", "SetComp", "DictComp", "GeneratorExp", "Await", "Yield",
    "YieldFrom", "Compare", "Call", "FormattedValue", "JoinedStr", "Constant", "Attribute", "Subscript", "Starred",
    "Name", "List", "Tuple", "Slice", "comprehension", "ExceptHandler", "arguments", "arg", "keyword", "alias",
    "withitem", "match_case", "MatchValue", "MatchSingleton", "MatchSequence", "MatchMapping", "MatchClass",
    "MatchStar", "MatchAs", "MatchOr", "TypeVar", "ParamSpec", "TypeVarTuple"};

static const char *const constant_names[] = {"str", "bytes", "int", "float", "complex", "bool", "bool", "NoneType",
                                             "ellipsis"};

static const char *const operator_names[] = {"Add", "Sub", "Mult", "MatMult", "Div", "Mod", "Pow", "LShift", "RShift",
                                             "BitOr", "BitXor", "BitAnd", "FloorDiv"};

const char *py_kind_name(enum py_kind kind)
{
    return kind_names[kind];
}

const char *py_constant_name(enum py_constant constant)
{
    return constant_names[constant];
}

const char *py_operator_name(enum py_operator operator_kind)
{
    return operator_names[operator_kind];
}
