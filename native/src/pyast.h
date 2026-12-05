#ifndef RIGOR_PYAST_H
#define RIGOR_PYAST_H

#include "arena.h"
#include "text.h"

enum py_kind {
    PY_MODULE,
    PY_FUNCTION_DEF,
    PY_ASYNC_FUNCTION_DEF,
    PY_CLASS_DEF,
    PY_RETURN,
    PY_DELETE,
    PY_ASSIGN,
    PY_TYPE_ALIAS,
    PY_AUG_ASSIGN,
    PY_ANN_ASSIGN,
    PY_FOR,
    PY_ASYNC_FOR,
    PY_WHILE,
    PY_IF,
    PY_WITH,
    PY_ASYNC_WITH,
    PY_MATCH,
    PY_RAISE,
    PY_TRY,
    PY_TRY_STAR,
    PY_ASSERT,
    PY_IMPORT,
    PY_IMPORT_FROM,
    PY_GLOBAL,
    PY_NONLOCAL,
    PY_EXPR,
    PY_PASS,
    PY_BREAK,
    PY_CONTINUE,
    PY_BOOL_OP,
    PY_NAMED_EXPR,
    PY_BIN_OP,
    PY_UNARY_OP,
    PY_LAMBDA,
    PY_IF_EXP,
    PY_DICT,
    PY_SET,
    PY_LIST_COMP,
    PY_SET_COMP,
    PY_DICT_COMP,
    PY_GENERATOR_EXP,
    PY_AWAIT,
    PY_YIELD,
    PY_YIELD_FROM,
    PY_COMPARE,
    PY_CALL,
    PY_FORMATTED_VALUE,
    PY_JOINED_STR,
    PY_CONSTANT,
    PY_ATTRIBUTE,
    PY_SUBSCRIPT,
    PY_STARRED,
    PY_NAME,
    PY_LIST,
    PY_TUPLE,
    PY_SLICE,
    PY_COMPREHENSION,
    PY_EXCEPT_HANDLER,
    PY_ARGUMENTS,
    PY_ARG,
    PY_KEYWORD,
    PY_ALIAS,
    PY_WITHITEM,
    PY_MATCH_CASE,
    PY_MATCH_VALUE,
    PY_MATCH_SINGLETON,
    PY_MATCH_SEQUENCE,
    PY_MATCH_MAPPING,
    PY_MATCH_CLASS,
    PY_MATCH_STAR,
    PY_MATCH_AS,
    PY_MATCH_OR,
    PY_TYPE_VAR,
    PY_PARAM_SPEC,
    PY_TYPE_VAR_TUPLE,
    PY_KIND_COUNT
};

enum py_constant { PY_CONSTANT_STR, PY_CONSTANT_BYTES, PY_CONSTANT_INT, PY_CONSTANT_FLOAT, PY_CONSTANT_COMPLEX,
                   PY_CONSTANT_TRUE, PY_CONSTANT_FALSE, PY_CONSTANT_NONE, PY_CONSTANT_ELLIPSIS };

enum py_operator { PY_ADD, PY_SUB, PY_MULT, PY_MAT_MULT, PY_DIV, PY_MOD, PY_POW, PY_LSHIFT, PY_RSHIFT, PY_BIT_OR,
                   PY_BIT_XOR, PY_BIT_AND, PY_FLOOR_DIV };

enum py_parse_result { PY_PARSE_OK, PY_PARSE_ERROR, PY_PARSE_UNDECIDED, PY_PARSE_TOO_DEEP };

enum { PY_NESTING_LIMIT = 64 };

struct py_node {
    enum py_kind kind;
    int detail;
    bool has_text;
    struct text text;
    size_t line;
    size_t first_line;
    size_t height;
    struct py_node **items;
    size_t count;
    size_t capacity;
    size_t split;
};

const char *py_kind_name(enum py_kind kind);
const char *py_constant_name(enum py_constant constant);
const char *py_operator_name(enum py_operator operator_kind);
enum py_parse_result py_parse(struct arena *arena, struct text bytes, struct py_node **module, size_t *deep_line);

#endif
