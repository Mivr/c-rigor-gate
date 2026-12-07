#ifndef RIGOR_PYTOKEN_H
#define RIGOR_PYTOKEN_H

#include "arena.h"
#include "failure.h"
#include "text.h"

enum py_token_kind {
    PY_TOKEN_END,
    PY_TOKEN_NAME,
    PY_TOKEN_NUMBER,
    PY_TOKEN_STRING,
    PY_TOKEN_NEWLINE,
    PY_TOKEN_INDENT,
    PY_TOKEN_DEDENT,
    PY_TOKEN_OPERATOR,
    PY_TOKEN_FSTRING_START,
    PY_TOKEN_FSTRING_MIDDLE,
    PY_TOKEN_FSTRING_END
};

enum py_number_kind { PY_NUMBER_INT, PY_NUMBER_FLOAT, PY_NUMBER_COMPLEX };

struct py_token {
    enum py_token_kind kind;
    bool keyword;
    bool raw_fstring;
    enum py_number_kind number;
    struct text text;
    struct text name;
    size_t start;
    size_t end;
    size_t line;
};

enum { PY_TOKEN_CHUNK = 512 };

struct py_tokens {
    struct py_token **chunks;
    size_t count;
};

bool py_source_prepare(struct arena *arena, struct text bytes, struct text *source);
bool py_tokenize(struct arena *arena, struct text source, struct py_tokens *tokens);

#endif
